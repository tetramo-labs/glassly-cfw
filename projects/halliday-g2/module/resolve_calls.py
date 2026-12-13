"""Resolves the calls between functions of a relocatable ARM object, so only absolute-address relocations are left.

    python3 resolve_calls.py OBJECT

The glasses' loader has only been seen applying R_ARM_ABS32, the one kind the single-file module needed. A module of
several source files also carries R_ARM_THM_CALL and R_ARM_THM_JUMP24 between functions of its own .text; their
distance is fixed once the object is linked, so they are applied here and taken out of the relocation table. Any
other kind left over is an error.
"""
import struct
import sys

R_ARM_ABS32, R_ARM_THM_CALL, R_ARM_THM_JUMP24 = 2, 10, 30
SHT_REL = 9


def branch_offset(first, second):
    """The signed byte offset a Thumb-2 BL or B.W holds."""
    s, j1, j2 = first >> 10 & 1, second >> 13 & 1, second >> 11 & 1
    value = (s << 24) | ((1 - (j1 ^ s)) << 23) | ((1 - (j2 ^ s)) << 22) | ((first & 0x3FF) << 12) | ((second & 0x7FF) << 1)
    return value - (1 << 25) if s else value


def with_offset(first, second, offset):
    if offset % 2 or not -(1 << 24) <= offset < 1 << 24:
        raise SystemExit(f"A call of {offset} bytes does not fit a Thumb-2 branch.")
    value = offset & 0x1FFFFFF
    s, i1, i2 = value >> 24 & 1, value >> 23 & 1, value >> 22 & 1
    j1, j2 = 1 - (i1 ^ s), 1 - (i2 ^ s)
    return (first & 0xF800) | (s << 10) | (value >> 12 & 0x3FF), (second & 0xD000) | (j1 << 13) | (j2 << 11) | (value >> 1 & 0x7FF)


def resolve(data):
    """(object bytes with its own calls applied, how many were applied)."""
    data = bytearray(data)
    if data[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<HH", data, 16) != (1, 40):
        raise SystemExit("Not a relocatable 32-bit little-endian ARM object.")
    shoff, = struct.unpack_from("<I", data, 32)
    shentsize, shnum = struct.unpack_from("<HH", data, 46)
    sections = [list(struct.unpack_from("<10I", data, shoff + i * shentsize)) for i in range(shnum)]
    applied = 0
    for index, (_, kind, _, _, offset, size, link, info, _, entsize) in enumerate(sections):
        if kind != SHT_REL:
            continue
        target_offset = sections[info][4]
        symbols = sections[link][4]
        kept = bytearray()
        for at in range(offset, offset + size, entsize):
            where, r_info = struct.unpack_from("<II", data, at)
            reloc, symbol = r_info & 0xFF, r_info >> 8
            if reloc == R_ARM_ABS32:
                kept += data[at:at + entsize]
                continue
            if reloc not in (R_ARM_THM_CALL, R_ARM_THM_JUMP24):
                raise SystemExit(f"Relocation type {reloc} at .text+{where:#x} is not one the glasses' loader is known to apply.")
            value, _, sym_info, _, shndx = struct.unpack_from("<IIBBH", data, symbols + symbol * 16 + 4)
            if shndx != info or not value & 1:
                raise SystemExit(f"The branch at +{where:#x} leaves its section or reaches code that is not Thumb.")
            place = target_offset + where
            first, second = struct.unpack_from("<HH", data, place)
            destination = (value & ~1) + branch_offset(first, second) + 4
            first, second = with_offset(first, second, destination - where - 4)
            struct.pack_into("<HH", data, place, first, second)
            if where + 4 + branch_offset(first, second) != destination:
                raise SystemExit(f"The branch at +{where:#x} did not take its offset.")
            applied += 1
        data[offset:offset + size] = kept + bytes(size - len(kept))
        struct.pack_into("<I", data, shoff + index * shentsize + 20, len(kept))
    return bytes(data), applied


if __name__ == "__main__":
    resolved, count = resolve(open(sys.argv[1], "rb").read())
    open(sys.argv[1], "wb").write(resolved)
    print(f"calls resolved: {count}")
