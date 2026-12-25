#!/usr/bin/env bun

import {
  G2Session,
  buildCreateStartUpPageContainer,
  buildImageContainers,
  buildImageRawData,
  buildEvenHubBmp,
  planImageFragments,
  framePb,
  sendFrames,
  waitForAck,
  FLAG_REQUEST,
  SID,
  type ImageContainerSpec,
} from "g2-kit/ble";
import { startHeartbeat } from "g2-kit/ui";
import { deflateSync, createDeflate, constants as zconst } from "node:zlib";
import { GifReader } from "omggif";
import { lz4CompressBlock } from "./lz4";

const ACK_MS = 12_000;
const MODE = (process.env.G2_MODE ?? "delta").toLowerCase();
if (!["delta", "raw4", "lz4"].includes(MODE)) {
  console.error(`G2_MODE must be one of delta|raw4|lz4 (got "${MODE}")`);
  process.exit(1);
}
const LZ4 = MODE === "lz4";
const W = Math.max(16, Math.min(LZ4 ? 576 : 640, Number(process.env.G2_IMG_W ?? (LZ4 ? "288" : "640"))));
const H = Math.max(16, Math.min(LZ4 ? 288 : 480, Number(process.env.G2_IMG_H ?? (LZ4 ? "144" : "480"))));
if (!LZ4 && (W !== 640 || H !== 480)) {
  console.error("CFW raw4/delta modes use a fixed 640x480 full-panel screen");
  process.exit(1);
}
const THRESHOLD = Math.max(-1, Math.min(255, Number(process.env.G2_IMG_THRESHOLD ?? "-1")));
const MAX_FRAMES = Math.max(0, Number(process.env.G2_MAX_FRAMES ?? "0"));
const STRIDE = Math.max(1, Number(process.env.G2_FRAME_STRIDE ?? "1"));
const KEYFRAME_INTERVAL = Math.max(0, Number(process.env.G2_KEYFRAME_INTERVAL ?? "0"));
const RAW4 = MODE === "raw4";
const DELTA = MODE === "delta";
const LZ4_DECODE_CAP = W * H;
const COMPRESS_MODE = LZ4 ? 2 : 0;
const DRY_RUN = process.env.G2_DRY_RUN === "1";
const MEASURE_PERSIST = process.env.G2_MEASURE_PERSIST === "1";
const WINDOW = Math.max(1, Number(process.env.G2_WINDOW ?? "2"));
const FRAME_SLEEP = Math.max(0, Number(process.env.G2_FRAME_SLEEP ?? "0"));
const IMAGE_SEND_ARM = (process.env.G2_IMAGE_ARM ?? "R").toUpperCase();
if (IMAGE_SEND_ARM !== "L" && IMAGE_SEND_ARM !== "R") {
  console.error(`G2_IMAGE_ARM must be L or R (got "${process.env.G2_IMAGE_ARM}")`);
  process.exit(1);
}

let magic = 100;
const nextMagic = () => (magic = magic >= 255 ? 100 : magic + 1);

const videoPath = process.argv[2] ?? process.env.G2_VIDEO;
if (!videoPath) {
  console.error("usage: bun video-bench.ts <video.gif>  (see header for ffmpeg one-liner)");
  process.exit(1);
}

const gifBuf = new Uint8Array(await Bun.file(videoPath).arrayBuffer());
const gif = new GifReader(gifBuf);
const W0 = gif.width, H0 = gif.height;
const total = gif.numFrames();
console.log(`[decode] ${videoPath}: ${W0}x${H0}, ${total} frames -> target ${W}x${H}`);

function rescaleGray(rgba: Uint8Array): Uint8Array {
  const out = new Uint8Array(W * H);
  if (THRESHOLD >= 0) {
    for (let y = 0; y < H; y++) {
      const sy = Math.min(H0 - 1, ((y * H0) / H) | 0);
      for (let x = 0; x < W; x++) {
        const sx = Math.min(W0 - 1, ((x * W0) / W) | 0);
        const i = (sy * W0 + sx) * 4;
        out[y * W + x] = (rgba[i]! > THRESHOLD ? 255 : 0);
      }
    }
    return out;
  } else {
    for (let y = 0; y < H; y++) {
      const sy = Math.min(H0 - 1, ((y * H0) / H) | 0);
      for (let x = 0; x < W; x++) {
        const sx = Math.min(W0 - 1, ((x * W0) / W) | 0);
        const i = (sy * W0 + sx) * 4;
        out[y * W + x] = (rgba[i]! * 0.299 + rgba[i + 1]! * 0.587 + rgba[i + 2]! * 0.114) | 0;
      }
    }
    return out;
  }
}

type FrameStat = { bytes: number; key: boolean; persist: number };
const payloads: Uint8Array[] = [];
const stats: FrameStat[] = [];
const rgba = new Uint8Array(W0 * H0 * 4);
let dispose: { x: number; y: number; w: number; h: number } | null = null;
let prev: Uint8Array | null = null;
let used = 0;
let boxAreaSum = 0;

let persistPush: ((raw: Uint8Array) => Promise<number>) | null = null;
if (MEASURE_PERSIST) {
  const def = createDeflate();
  let chunks: Buffer[] = [];
  def.on("data", (c: Buffer) => chunks.push(c));
  persistPush = (raw) =>
    new Promise<number>((resolve, reject) => {
      chunks = [];
      def.write(raw, (e) => { if (e) reject(e); });
      def.flush(zconst.Z_SYNC_FLUSH, () => resolve(chunks.reduce((a, c) => a + c.length, 0)));
    });
}

const t0 = performance.now();
for (let i = 0; i < total; i++) {
  if (dispose) {
    for (let yy = dispose.y; yy < dispose.y + dispose.h; yy++)
      rgba.fill(0, (yy * W0 + dispose.x) * 4, (yy * W0 + dispose.x + dispose.w) * 4);
  }
  const fi = gif.frameInfo(i);
  gif.decodeAndBlitFrameRGBA(i, rgba);
  dispose = fi.disposal === 2 ? { x: fi.x, y: fi.y, w: fi.width, h: fi.height } : null;

  if (i % STRIDE !== 0) continue;
  const gray = rescaleGray(rgba);
  const isKey = !DELTA || prev === null ||
    (KEYFRAME_INTERVAL > 0 && used % KEYFRAME_INTERVAL === 0);
  let payload: Uint8Array, persistRaw: Uint8Array, prefixLen: number;
  if (LZ4) {
    persistRaw = buildEvenHubBmp(W, H, (x, y) => gray[y * W + x]! >> 4);
    if (persistRaw.length > LZ4_DECODE_CAP) {
      console.error(
        `G2_MODE=lz4: a ${W}x${H} BMP is ${persistRaw.length} B but stock firmware only ` +
        `allocates W*H = ${LZ4_DECODE_CAP} B to decompress into, so the lens would reject ` +
        `it. Use a smaller frame.`);
      process.exit(1);
    }
    payload = lz4CompressBlock(persistRaw); prefixLen = 0;
  } else if (RAW4) {
    persistRaw = rleEncode(pack4bpp(gray));
    payload = pack(6, persistRaw); prefixLen = 1;
  } else if (isKey) {
    persistRaw = rleEncode(pack4bpp(gray));
    payload = pack(6, persistRaw); prefixLen = 1;
  } else {
    const box = computeBox(gray, prev!);
    boxAreaSum += box.w * box.h;
    persistRaw = rleEncode(box.pixels);
    payload = packBox(box, persistRaw, used & 0xffff); prefixLen = 7;

  }
  payloads.push(payload);
  const persist = persistPush ? prefixLen + (await persistPush(persistRaw)) : 0;
  stats.push({ bytes: payload.length, key: isKey, persist });
  prev = gray;
  used++;
  if (MAX_FRAMES && used >= MAX_FRAMES) break;
  if (used % 200 === 0) console.log(`[decode] ${used} frames prepared...`);
}
const prepMs = performance.now() - t0;

{
  let prev = -1, bad = 0, n3 = 0;
  for (const p of payloads) {
    if (p[0] !== 3) continue;
    n3++;
    const fid = p[5]! | (p[6]! << 8);
    if (fid <= prev) { if (bad++ < 5) console.error(`[check] delta fid ${fid} not > prev ${prev} (out-of-order/dup in build)`); }
    prev = fid;
  }
  console.log(bad
    ? `[check] FAIL: ${bad}/${n3} delta fids out of order or duplicated in the build`
    : `[check] ok: ${n3} delta fids strictly increasing & unique (send side is clean)`);
}

const keyBytes = stats.filter((s) => s.key).reduce((a, s) => a + s.bytes, 0);
const keyN = stats.filter((s) => s.key).length;
const deltaBytes = stats.filter((s) => !s.key).reduce((a, s) => a + s.bytes, 0);
const deltaN = stats.length - keyN;
const totalBytes = keyBytes + deltaBytes;
const boxCov = DELTA && deltaN ? ` | avg box ${(100 * boxAreaSum / (deltaN * W * H)).toFixed(1)}% of frame` : "";
console.log(
  `[prepared] mode=${MODE} ${W}x${H} ${payloads.length} frames in ${(prepMs / 1000).toFixed(1)}s | ` +
    `${(totalBytes / 1024).toFixed(0)} KiB total, avg ${(totalBytes / payloads.length).toFixed(0)} B/frame ` +
    `(keyframes ${keyN}@${keyN ? (keyBytes / keyN).toFixed(0) : 0}B, deltas ${deltaN}@${deltaN ? (deltaBytes / deltaN).toFixed(0) : 0}B)${boxCov}`,
);

if (MEASURE_PERSIST) {
  const pKeyBytes = stats.filter((s) => s.key).reduce((a, s) => a + s.persist, 0);
  const pDeltaBytes = stats.filter((s) => !s.key).reduce((a, s) => a + s.persist, 0);
  const pTotal = pKeyBytes + pDeltaBytes;
  const deltaPct = totalBytes ? 100 * (1 - pTotal / totalBytes) : 0;
  console.log(
    `[persist]  if zlib state persisted across frames: ${(pTotal / 1024).toFixed(0)} KiB total, ` +
      `avg ${(pTotal / payloads.length).toFixed(0)} B/frame ` +
      `(keyframes ${keyN}@${keyN ? (pKeyBytes / keyN).toFixed(0) : 0}B, deltas ${deltaN}@${deltaN ? (pDeltaBytes / deltaN).toFixed(0) : 0}B) ` +
      `-> ${deltaPct >= 0 ? "saves" : "costs"} ${Math.abs(deltaPct).toFixed(1)}% vs per-frame deflate`,
  );
}

function pack(mode: number, raw: Uint8Array): Uint8Array {
  const z = deflateSync(raw);
  const out = new Uint8Array(z.length + 1);
  out[0] = mode;
  out.set(z, 1);
  return out;
}

function rleEncode(pix: Uint8Array): Uint8Array {
  const n = pix.length * 2;
  const out = new Uint8Array(n);
  let o = 0;
  const nib = (i: number) => (i & 1 ? pix[i >> 1]! & 0x0f : pix[i >> 1]! >> 4);
  let i = 0;
  while (i < n) {
    const v = nib(i);
    let j = i + 1;
    while (j < n && nib(j) === v) j++;
    let run = j - i;
    while (run > 0) {
      const c = Math.min(run, 0xffff);
      if (c <= 15) {
        out[o++] = (c << 4) | v;
      } else if (c <= 255) {
        out[o++] = v;
        out[o++] = c;
      } else {
        out[o++] = v;
        out[o++] = 0;
        out[o++] = c & 0xff;
        out[o++] = c >> 8;
      }
      run -= c;
    }
    i = j;
  }
  return out.subarray(0, o);
}

function pack4bpp(gray: Uint8Array): Uint8Array {
  const stride = (W + 1) >> 1;
  const out = new Uint8Array(stride * H);
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x += 2) {
      const hi = gray[y * W + x]! >> 4;
      const lo = x + 1 < W ? gray[y * W + x + 1]! >> 4 : 0;
      out[y * stride + (x >> 1)] = (hi << 4) | lo;
    }
  }
  return out;
}

type Box = { left: number; top: number; w: number; h: number; pixels: Uint8Array };
function computeBox(cur: Uint8Array, prev: Uint8Array): Box {
  let minx = W, miny = H, maxx = -1, maxy = -1;
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const i = y * W + x;
      if (cur[i]! >> 4 !== prev[i]! >> 4) {
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
      }
    }
  }
  if (maxx < 0) { minx = 0; maxx = 3; miny = 0; maxy = 1; }
  const left = minx & ~3;
  const right = Math.min(W, (maxx + 4) & ~3);
  const top = miny & ~1;
  const bottom = Math.min(H, (maxy + 2) & ~1);
  const w = right - left, h = bottom - top;
  const stride = w >> 1;
  const pixels = new Uint8Array(stride * h);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x += 2) {
      const hi = cur[(top + y) * W + left + x]! >> 4;
      const lo = cur[(top + y) * W + left + x + 1]! >> 4;
      pixels[y * stride + (x >> 1)] = (hi << 4) | lo;
    }
  }
  return { left, top, w, h, pixels };
}

function packBox(box: Box, rle: Uint8Array, fid: number): Uint8Array {
  const z = deflateSync(rle);
  const out = new Uint8Array(7 + z.length);
  out[0] = 3;
  out[1] = box.left >> 2;
  out[2] = box.top >> 1;
  out[3] = box.w >> 2;
  out[4] = box.h >> 1;
  out[5] = fid & 0xff;
  out[6] = (fid >> 8) & 0xff;
  out.set(z, 7);
  return out;
}

if (DRY_RUN) {
  console.log("[dry-run] not sending. (re-run without G2_DRY_RUN=1 to stream to the device)");
  process.exit(0);
}

const session = await G2Session.open();
const hb = startHeartbeat({ session, nextMagic });
const suffix = String(Date.now() % 10_000).padStart(4, "0");

try {
  const create = buildCreateStartUpPageContainer({
    name: `b${suffix}`, items: ["."], containerId: 1, captureEvents: false, magic: nextMagic(), extraContainerNames: [`c${suffix}`],
  });
  if (!(await session.sendPb(0xe0, create.pb, create.magic, { ackTimeoutMs: ACK_MS }))) throw new Error("CREATE did not ack");
  const container: ImageContainerSpec = LZ4
    ? {
        name: `c${suffix}`, containerId: 2,
        x: Math.max(0, (576 - W) >> 1), y: Math.max(0, (288 - H) >> 1),
        width: W, height: H,
      }
    : { name: `c${suffix}`, containerId: 2, x: 0, y: 0, width: 576, height: 288 };
  const rebuild = buildImageContainers({ containers: [container], magic: nextMagic() });
  if (!(await session.sendPb(0xe0, rebuild.pb, rebuild.magic, { ackTimeoutMs: ACK_MS }))) throw new Error("REBUILD did not ack");
  await new Promise((r) => setTimeout(r, 300));

  console.log(`[stream] sending ${payloads.length} frames, mode=${MODE}, window=${WINDOW}, arm=${IMAGE_SEND_ARM}...`);
  let sid = 1, sent = 0, sentBytes = 0, aborted = false;
  let latSum = 0, latN = 0, latWorst = 0;
  const lats: number[] = [];

  const inflight: Array<{ ack: Promise<unknown>; t: number }> = [];
  const awaitOldest = async (): Promise<boolean> => {
    const it = inflight.shift()!;
    const ack = await it.ack;
    const lat = performance.now() - it.t;
    latSum += lat; latN++; if (lat > latWorst) latWorst = lat;
    lats.push(lat);
    return ack !== null;
  };
  let leftSeq = 0x40;
  const sendPipelined = async (pb: Uint8Array, mg: number): Promise<{ ack: Promise<unknown> }> => {
    if (IMAGE_SEND_ARM === "R") {
      return session.sendPbPipelined(0xe0, pb, mg, { ackTimeoutMs: ACK_MS, arm: "R" });
    }
    const frames = framePb(pb, { seq: leftSeq, sid: SID.EVENHUB, flag: FLAG_REQUEST });
    leftSeq = (leftSeq + 1) & 0xff;
    const ack = waitForAck(session.right, SID.EVENHUB, mg, ACK_MS);
    await sendFrames(session.left, frames);
    return { ack };
  };

  const sendMsg = async (pb: Uint8Array, mg: number): Promise<boolean> => {
    while (inflight.length >= WINDOW) {
      if (!(await awaitOldest())) return false;
    }
    if (FRAME_SLEEP > 0) {
      await new Promise((r) => setTimeout(r, FRAME_SLEEP));
    }
    const r = await sendPipelined(pb, mg);
    inflight.push({ ack: r.ack, t: performance.now() });
    return true;
  };

  const tStart = performance.now();
  for (let i = 0; i < payloads.length; i++) {
    for (const frag of planImageFragments(payloads[i]!, 4000)) {
      const raw = buildImageRawData({
        containerId: container.containerId, containerName: container.name, mapSessionId: sid,
        mapTotalSize: payloads[i]!.length, mapFragmentIndex: frag.index,
        mapRawData: frag.data, magic: nextMagic(),
        compressMode: COMPRESS_MODE,
      });
      if (!(await sendMsg(raw.pb, raw.magic))) { aborted = true; break; }
    }
    sid++;
    if (aborted) { console.log(`[stream] frame ${i} NO_ACK — aborting`); break; }
    sent++;
    sentBytes += payloads[i]!.length;
    if (sent % 100 === 0) {
      const fps = sent / ((performance.now() - tStart) / 1000);
      console.log(`[stream] ${sent}/${payloads.length}  ${fps.toFixed(1)} fps  ${(sentBytes / 1024).toFixed(0)} KiB`);
    }
  }
  while (!aborted && inflight.length) {
    if (!(await awaitOldest())) aborted = true;
  }

  const elapsed = (performance.now() - tStart) / 1000;
  const fps = sent / elapsed;
  const sortedLats = [...lats].sort((a, b) => a - b);
  const pct = (p: number) =>
    sortedLats.length ? sortedLats[Math.min(sortedLats.length - 1, Math.ceil(p * sortedLats.length) - 1)]! : 0;
  const p90 = pct(0.9), p99 = pct(0.99);
  const secondWorst = sortedLats.length >= 2 ? sortedLats[sortedLats.length - 2]! : 0;
  const showSecond = latWorst > 1000 && sortedLats.length >= 2;
  console.log(
    `\n=== RESULT (mode=${MODE}, ${W}x${H}, window=${WINDOW}, arm=${IMAGE_SEND_ARM}) ===\n` +
      `frames sent : ${sent}${aborted ? " (aborted early)" : ""}\n` +
      `elapsed     : ${elapsed.toFixed(1)} s\n` +
      `framerate   : ${fps.toFixed(2)} fps  (${(1000 / fps).toFixed(0)} ms/frame)\n` +
      `ack latency : avg ${latN ? (latSum / latN).toFixed(0) : 0} ms, p90 ${p90.toFixed(0)} ms, p99 ${p99.toFixed(0)} ms, worst ${latWorst.toFixed(0)} ms` +
      `${showSecond ? ` (2nd-worst ${secondWorst.toFixed(0)} ms)` : ""}  (round trip pipelining hides)\n` +
      `wire image  : ${(sentBytes / 1024).toFixed(0)} KiB  (avg ${sent ? (sentBytes / sent).toFixed(0) : 0} B/frame, ${((sentBytes * 8) / elapsed / 1000).toFixed(0)} kbit/s)\n` +
      `(image bytes only; protobuf+aa21 envelope add per-fragment overhead)`,
  );
} finally {
  hb.stop();
  await session.close();
}
process.exit(0);
