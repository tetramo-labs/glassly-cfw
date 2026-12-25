const MINMATCH = 4;
const MFLIMIT = 12;
const LASTLITERALS = 5;
const HASH_LOG = 16;
const MAX_DISTANCE = 65535;

export function lz4CompressBlock(src: Uint8Array): Uint8Array {
  const n = src.length;
  const out = new Uint8Array(lz4CompressBound(n));
  let op = 0;

  const emitLen = (len: number) => {
    while (len >= 255) { out[op++] = 255; len -= 255; }
    out[op++] = len;
  };
  const emitSeq = (anchor: number, litLen: number, offset: number, matchLen: number) => {
    out[op++] = (litLen >= 15 ? 15 << 4 : litLen << 4) | (matchLen >= 15 ? 15 : matchLen);
    if (litLen >= 15) emitLen(litLen - 15);
    out.set(src.subarray(anchor, anchor + litLen), op); op += litLen;
    if (offset > 0) {
      out[op++] = offset & 0xff;
      out[op++] = (offset >>> 8) & 0xff;
      if (matchLen >= 15) emitLen(matchLen - 15);
    }
  };

  if (n < MFLIMIT + 1) {
    emitSeq(0, n, 0, 0);
    return out.subarray(0, op);
  }

  const hashTable = new Int32Array(1 << HASH_LOG).fill(-1);
  const read32 = (i: number) =>
    (src[i]! | (src[i + 1]! << 8) | (src[i + 2]! << 16) | (src[i + 3]! << 24)) >>> 0;
  const hash = (v: number) => (Math.imul(v, 2654435761) >>> (32 - HASH_LOG));

  const mflimit = n - MFLIMIT;
  const matchLimit = n - LASTLITERALS;
  let anchor = 0;
  let ip = 0;

  hashTable[hash(read32(ip))] = ip;
  ip++;

  while (ip < mflimit) {
    const h = hash(read32(ip));
    const ref = hashTable[h]!;
    hashTable[h] = ip;

    if (ref < 0 || ip - ref > MAX_DISTANCE || read32(ref) !== read32(ip)) { ip++; continue; }

    let s = ip, r = ref;
    while (s > anchor && r > 0 && src[s - 1] === src[r - 1]) { s--; r--; }

    let m = ip + MINMATCH, q = ref + MINMATCH;
    while (m < matchLimit && src[m] === src[q]) { m++; q++; }

    emitSeq(anchor, s - anchor, s - r, m - s - MINMATCH);
    ip = m;
    anchor = ip;
  }

  emitSeq(anchor, n - anchor, 0, 0);
  return out.subarray(0, op);
}

export function lz4CompressBound(n: number): number {
  return n + Math.ceil(n / 255) + 16;
}

export function lz4DecompressBlock(src: Uint8Array, maxOut: number): Uint8Array {
  const out = new Uint8Array(maxOut);
  let ip = 0, op = 0;
  while (ip < src.length) {
    const token = src[ip++]!;
    let litLen = token >>> 4;
    if (litLen === 15) {
      let b = 255;
      while (b === 255 && ip < src.length) { b = src[ip++]!; litLen += b; }
    }
    out.set(src.subarray(ip, ip + litLen), op);
    ip += litLen; op += litLen;
    if (ip >= src.length) break;
    const offset = src[ip]! | (src[ip + 1]! << 8);
    ip += 2;
    let matchLen = token & 0x0f;
    if (matchLen === 15) {
      let b = 255;
      while (b === 255 && ip < src.length) { b = src[ip++]!; matchLen += b; }
    }
    matchLen += MINMATCH;
    if (offset === 0 || offset > op) throw new Error(`lz4: bad offset ${offset} at op=${op}`);
    let ref = op - offset;
    for (let i = 0; i < matchLen; i++) out[op++] = out[ref++]!;
  }
  return out.subarray(0, op);
}
