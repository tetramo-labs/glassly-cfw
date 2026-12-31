"""Fail closed if a stock dependency or patch footprint escapes the 2.3.0 audit.

The JSON is reviewed evidence, not an automatically discovered offset map.
Generation intentionally never updates it. Run after editing C sources to catch
new or stale absolute dependencies before compiling a flashable manifest.
"""
from collections import Counter
import hashlib
import json
from pathlib import Path
import re

PATCHES = Path(__file__).resolve().parent
AUDIT = PATCHES / 'stock_abi_230.json'


def source_literals(directory=PATCHES):
    result = {}
    for path in sorted(directory.iterdir()):
        if path.suffix not in ('.c', '.h'):
            continue
        text = re.sub(r'/\*.*?\*/|//[^\n]*', '', path.read_text(), flags=re.S)
        values = Counter(int(s, 16) for s in re.findall(r'\b0x[0-9a-fA-F]+\b',
            re.sub(r'(0x[0-9a-fA-F]+)[uUlL]+\b', r'\1', text)))
        values = {f'0x{a:08x}': n for a, n in sorted(values.items())
                  if 0x00438000 <= a < 0x00800000 or 0x20000000 <= a < 0x20400000}
        if values:
            result[path.name] = values
    return result


def validate_stock(img):
    audit = json.loads(AUDIT.read_text())
    if hashlib.sha256(img).hexdigest() != audit['base_sha256']:
        raise ValueError('stock ABI audit requires the exact G2 2.3.0.24 donor')
    if source_literals() != audit['source_literals']:
        raise ValueError('firmware address inventory changed: review stock_abi_230.json before building')
    delta = int(audit['file_delta'], 16)
    for guard in audit['guards']:
        off = int(guard['address'], 16) - delta
        expected = bytes.fromhex(guard['bytes'])
        if off < 0 or img[off:off + len(expected)] != expected:
            raise ValueError(f"stock ABI guard mismatch: {guard['label']}")
    return audit


def _signed(value, bits):
    return value - (1 << bits) if value >> (bits - 1) else value


def _thumb_reference(address, first, second):
    """Target of a PC-relative Thumb load, address or branch that starts at `address`, or None."""
    pc = (address + 4) & ~3
    up = 1 if first & 0x80 else -1
    if first >> 11 in (9, 20):
        return pc + (first & 0xFF) * 4
    if first & 0xFF7F in (0xF81F, 0xF83F, 0xF85F, 0xF91F, 0xF93F):
        return pc + up * (second & 0xFFF)
    if first & 0xFF3F == 0xED1F and second >> 9 & 7 == 5 or first & 0xFE5F in (0xE85F, 0xE95F):
        return pc + up * (second & 0xFF) * 4
    if first & 0xFBFF in (0xF20F, 0xF2AF) and not second & 0x8000:
        offset = (first >> 10 & 1) << 11 | (second >> 12 & 7) << 8 | second & 0xFF
        return pc + (-offset if first & 0xF0 else offset)
    if first >> 12 == 13 and first >> 8 & 15 < 14:
        return address + 4 + _signed(first & 0xFF, 8) * 2
    if first >> 11 == 28:
        return address + 4 + _signed(first & 0x7FF, 11) * 2
    if first >> 11 == 30 and second & 0x8000:
        sign, j1, j2, low = first >> 10 & 1, second >> 13 & 1, second >> 11 & 1, second & 0x7FF
        if second & 0x5000:
            return address + 4 + _signed(sign << 23 | (j1 ^ sign ^ 1) << 22 | (j2 ^ sign ^ 1) << 21 | (first & 0x3FF) << 11 | low, 24) * 2
        if first >> 6 & 15 < 14:
            return address + 4 + _signed(sign << 19 | j2 << 18 | j1 << 17 | (first & 0x3F) << 11 | low, 20) * 2
    return None


def references_into(code, base, start, end, retired):
    """Addresses outside `retired` whose bytes read, branch to or point into start..end.

    `code` is loaded at `base`. Every halfword is taken for an instruction, so data can give false hits.
    """
    halves = memoryview(code[:len(code) & ~1]).cast('H')
    hits = []
    for index in range(len(halves) - 1):
        address = base + index * 2
        if retired[0] <= address < retired[1]:
            continue
        first, second = halves[index], halves[index + 1]
        target = _thumb_reference(address, first, second)
        pointer = first & ~1 | second << 16
        if target is not None and start <= target < end or start <= pointer < end:
            hits.append(address)
    return hits


def validate_footprint(img, in_place, audit):
    """Each live write is reviewed, bounded, disjoint, and has pinned stock bytes."""
    actual = []
    spans = []
    for offset, old, new, description in in_place:
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        if offset < 0 or not new or len(old) < len(new) or offset + len(old) > len(img):
            raise ValueError(f'invalid in-place patch: {description}')
        if img[offset:offset + len(old)] != old:
            raise ValueError(f'stock bytes differ: {description}')
        spans.append((offset, offset + len(new)))
        site = {'address': f'0x{offset + int(audit["file_delta"], 16):08x}', 'write_size': len(new)}
        if len(old) > 256:
            site['old_sha256'] = hashlib.sha256(old).hexdigest()
        else:
            site['old'] = old.hex()
        actual.append(site)
    spans.sort()
    if any(a[1] > b[0] for a, b in zip(spans, spans[1:])):
        raise ValueError('overlapping live firmware patches')
    if actual != audit['patch_sites']:
        raise ValueError('live patch footprint changed: review stock_abi_230.json before building')
