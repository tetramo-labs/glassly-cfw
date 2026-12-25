#!/usr/bin/env bun

import {
  G2Session,
  buildCreateStartUpPageContainer,
  buildImageContainers,
  buildImageRawData,
  type ImageContainerSpec,
} from "g2-kit/ble";
import { startHeartbeat } from "g2-kit/ui";

const ACK_MS = 12_000;
let magic = 100;
const nextMagic = () => (magic = magic >= 255 ? 100 : magic + 1);
const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, ms));
const ARM = (process.env.G2_ARM === "L" ? "L" : "R") as "L" | "R";

const soundPreset = (type: number) => Uint8Array.from([0x05, 0x00, type & 0xff]);
const soundNote = (note: number, oct: number, beat: number) =>
  Uint8Array.from([0x05, 0x01, note & 0xff, oct & 0xff, beat & 0xff]);
const soundStop = () => Uint8Array.from([0x05, 0x02]);
const soundTone = (freq: number, duty: number, ms: number) =>
  Uint8Array.from([0x05, 0x03, freq & 0xff, (freq >> 8) & 0xff, duty & 0xff, ms & 0xff, (ms >> 8) & 0xff]);

let soundSession = 200;

async function playSound(
  session: G2Session,
  container: ImageContainerSpec,
  payload: Uint8Array,
  label: string,
): Promise<number> {
  const sid = soundSession++;
  const raw = buildImageRawData({
    containerId: container.containerId,
    containerName: container.name,
    mapSessionId: sid,
    mapTotalSize: payload.length,
    mapFragmentIndex: 0,
    mapRawData: payload,
    magic: nextMagic(),
  });
  const t0 = performance.now();
  const ack = await session.sendPb(0xe0, raw.pb, raw.magic, { ackTimeoutMs: ACK_MS, arm: ARM });
  const dt = performance.now() - t0;
  if (!ack) {
    console.log(`  ${label.padEnd(28)} NO_ACK after ${dt.toFixed(1)}ms`);
    return -1;
  }
  console.log(`  ${label.padEnd(28)} ack in ${dt.toFixed(1)}ms`);
  return dt;
}

const session = await G2Session.open();
const hb = startHeartbeat({ session, nextMagic });
const suffix = String(Date.now() % 10_000).padStart(4, "0");
const BOOT = `b${suffix}`;
const IMG = `c${suffix}`;

try {
  const create = buildCreateStartUpPageContainer({
    name: BOOT, items: ["."], containerId: 1, captureEvents: false, magic: nextMagic(), extraContainerNames: [IMG],
  });
  if (!(await session.sendPb(0xe0, create.pb, create.magic, { ackTimeoutMs: ACK_MS, arm: ARM }))) throw new Error("CREATE did not ack");

  const container: ImageContainerSpec = { name: IMG, containerId: 2, x: 0, y: 0, width: 64, height: 64 };
  const rebuild = buildImageContainers({ containers: [container], magic: nextMagic() });
  if (!(await session.sendPb(0xe0, rebuild.pb, rebuild.magic, { ackTimeoutMs: ACK_MS, arm: ARM }))) throw new Error("REBUILD did not ack");

  await playSound(session, container, soundTone(100, 50, 40), `  100hz tick`);
  await sleep(40);
  await playSound(session, container, soundNote(0, 0, 1), `note oct beat`);

  await sleep(500);
  await playSound(session, container, soundTone(150, 50, 40), `  150hz tick`);
  await sleep(40);
  await playSound(session, container, soundStop(), `  stop`);

  await sleep(500);
  await playSound(session, container, soundTone(200, 50, 40), `  200hz tick`);
  await sleep(40);
  await playSound(session, container, soundStop(), `  stop`);
  await sleep(500);

  console.log(`\n=== buzzer mode-5 sound test (arm ${ARM}) ===`);

  console.log("\n[1] single beep (preset 0) — baseline message latency:");
  const base = await playSound(session, container, soundPreset(0), "preset0 (single beep)");
  await sleep(800);

  async function play_preset_and_sleep(preset: number) {
    await playSound(session, container, soundPreset(preset), `preset${preset}`);
    await sleep(2000);
  }
  await play_preset_and_sleep(0);
  await play_preset_and_sleep(1);
  await play_preset_and_sleep(2);
  await play_preset_and_sleep(3);
  await play_preset_and_sleep(4);
  await play_preset_and_sleep(5);
  await play_preset_and_sleep(6);
  await play_preset_and_sleep(7);
  await play_preset_and_sleep(8);

  console.log("\n[2] parametric notes (kind 1) — ascending run plus various others:");
  for (const [note, oct, beat] of [
    [1, 2, 1],
    [1, 2, 2],
    [1, 2, 3],
    [1, 2, 4],
    [1, 2, 5],
    [2, 2, 1],
    [3, 2, 1],
    [4, 2, 1],
    [5, 2, 1],
    [6, 2, 1],
    [7, 2, 1],
    [8, 2, 1],
    [9, 2, 1],
    [10, 2, 1],
    [11, 2, 1],
    [12, 2, 1],
    [13, 2, 1],
    [2, 2, 2],
    [3, 2, 2],
    [4, 2, 2],
    [5, 2, 2],
    [6, 2, 2],
    [7, 2, 2],
    [1, 3, 2],
    [1, 0, 2],
    [2, 0, 2],
    [3, 0, 2],
    [4, 0, 2],
    [5, 0, 2],
    [3, 0, 2]
  ] as const) {
    await playSound(session, container, soundNote(note, oct, beat), `note ${note} oct ${oct} beat ${beat}`);
    await sleep(600);
  }
  await sleep(600);

  if (process.env.G2_SOUND_ALARM !== "0") {
    console.log("\n[3] BLOCKING TEST — long alarm (preset 1, multi-second audio):");
    const alarm = await playSound(session, container, soundPreset(1), "preset1 (long alarm)");

    console.log("    firing 3 rapid follow-up messages right after the alarm ack:");
    for (let i = 0; i < 3; i++) {
      await playSound(session, container, soundNote(4, 2, 1), `  rapid follow-up #${i + 1}`);
    }

    if (base >= 0 && alarm >= 0) {
      const ratio = alarm / Math.max(1, base);
      console.log(
        `\n    baseline beep ack = ${base.toFixed(1)}ms; long-alarm ack = ${alarm.toFixed(1)}ms (${ratio.toFixed(1)}x).`,
      );
      console.log(
        ratio < 3
          ? "    => ack returned as fast as a normal message: buzzer is ASYNC / NON-BLOCKING."
          : "    => ack was delayed ~by the sound length: playback appears to BLOCK the handler.",
      );
    }
    await sleep(500);
    await playSound(session, container, soundStop(), "stop");
  }

  if (process.env.G2_SOUND_RAW !== "0") {
    console.log("\n[4] RAW TONES (kind 3) — arbitrary Hz / duty / ms:");

    console.log("  (a) equal-tempered scale, 440->880 Hz, 180ms each @ 50% duty:");
    for (let semitone = 0; semitone <= 12; semitone++) {
      const freq = Math.round(440 * 2 ** (semitone / 12));
      await playSound(session, container, soundTone(freq, 50, 180), `  ${freq} Hz`);
      await sleep(220);
    }
    await sleep(400);

    console.log("  (b) rising chirp 300->3000 Hz in 40ms steps:");
    for (let f = 300; f <= 3000; f += 180) {
      await playSound(session, container, soundTone(f, 50, 45), `  ${f} Hz`);
      await sleep(45);
    }
    await sleep(400);

    console.log("  (c) duty sweep at 1000 Hz, 200ms each (10%..90%):");
    for (const duty of [10, 25, 50, 75, 90]) {
      await playSound(session, container, soundTone(1000, duty, 200), `  duty ${duty}%`);
      await sleep(260);
    }
    await playSound(session, container, soundStop(), "stop");
  }

  console.log("\ndone.");
} finally {
  hb.stop();
  await session.close();
}

process.exit(0);
