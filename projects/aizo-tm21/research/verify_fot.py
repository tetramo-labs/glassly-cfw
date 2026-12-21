"""Offline integrity checks for the two-region Bluetrum POT layout seen on TM21."""

import argparse
from binascii import crc_hqx, crc32
from hashlib import sha256
from pathlib import Path
from struct import unpack_from


STOCK = Path(__file__).resolve().parent / "stock" / "H25_017_4.17.06.fot"
STOCK_SHA256 = "d16b0985e3b3c58e2c8ed7398d94fa47aece80c50d940479ff6bb598babaa8ec"


def check_crc(label, calculated, stored):
    if stored != calculated:
        raise ValueError(f"{label} mismatch: calculated {calculated:#x}, stored {stored:#x}")


def verify(image):
    if len(image) < 512 or image[:4] != b"POT\0":
        raise ValueError("expected a 512-byte POT header")
    if unpack_from("<I", image, 4)[0] + 8 != len(image):
        raise ValueError("file size differs from POT length")
    config_crc, header_crc = unpack_from("<HH", image, 0xFC)
    check_crc("header CRC16", crc_hqx(image[:0xFE], 0xFFFF), header_crc)
    check_crc("configuration CRC16", crc_hqx(image[0x100:0x200], 0xFFFF), config_crc)

    # The tags spell INFO, DEV and DATA with the high bit set on each letter.
    pos = 8
    for expected in (b"INFO", b"DEV\0", b"DATA"):
        if pos + 8 > 0xFC:
            raise ValueError("missing header record")
        tag, size = unpack_from("<4sI", image, pos)
        pos += 8
        if tag != bytes(c | 0x80 if c else 0 for c in expected) or pos + size > 0xFC:
            raise ValueError(f"unsupported record at {pos - 8:#x}")
        if expected == b"INFO" and (size < 4 or image[pos:pos+4] != b"XBOX"):
            raise ValueError("missing XBOX marker")
        if expected == b"DATA":
            if size < 56:
                raise ValueError("short DATA record")
            fields = unpack_from("<14I", image, pos)
        pos += size

    # DATA field roles follow ota_pack_verify in the AB202x SDK.
    regions = [
        ("packed payload", fields[0], fields[1], fields[11]),
        ("update helper", fields[6], fields[7], fields[8]),
    ]
    cursor = 512
    for name, offset, length, stored in regions:
        end = offset + length
        if offset != cursor or not length or length % 512 or end > len(image):
            raise ValueError(f"unsupported {name} extent")
        # The SDK keeps the running state without the conventional final XOR.
        check_crc(name + " CRC32", crc32(image[offset:end]) ^ 0xFFFFFFFF, stored)
        cursor = end
    if cursor != len(image):
        raise ValueError("unexpected trailing bytes")
    return header_crc, config_crc, regions


def check_tm21_layout(image, stock):
    """Compare a vendor export against the device and staging fields of the stock POT."""
    if sha256(stock).hexdigest() != STOCK_SHA256:
        raise ValueError("unexpected reference package")
    _, _, regions = verify(image)
    _, _, reference = verify(stock)
    if image[0x10:0x18] != stock[0x10:0x18] or image[0x40:0x60] != stock[0x40:0x60]:
        raise ValueError("different target, flash geometry or header layout")
    if image[0x20:0x38] != stock[0x20:0x38]:
        raise ValueError("different INFO parameters")
    start, capacity = unpack_from("<II", image, 0x64)
    if (start, capacity) != (0x7C000, 0x4D000) or len(image) >= capacity:
        raise ValueError("unexpected or undersized staging area")
    installed = unpack_from("<I", image, 0x90)[0]
    if not 0x2000 < installed < start or installed % 4096:
        raise ValueError("unexpected installed length or overlap with staging")
    if image[regions[1][1]:] != stock[reference[1][1]:]:
        raise ValueError("different update helper")
    return installed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", nargs="?", type=Path, default=STOCK)
    parser.add_argument("--compare-stock", action="store_true",
                        help="also check TM21 geometry and unpacker against the pinned stock file")
    args = parser.parse_args()
    try:
        data = args.file.read_bytes()
        header, config, regions = verify(data)
        if args.compare_stock:
            installed = check_tm21_layout(data, STOCK.read_bytes())
            print(f"Stock TM21 layout and helper match. Installed extent {installed:#x}.")
    except (OSError, ValueError) as error:
        parser.exit(1, f"{args.file}: {error}\n")
    digest = sha256(data).hexdigest()
    print(f"{args.file.name} ({len(data):,} bytes) SHA-256 {digest}")
    print(f"Header CRC16 {header:#06x} and configuration CRC16 {config:#06x} OK")
    for name, start, size, checksum in regions:
        print(f"{name} [{start:#07x}, {start + size:#07x}) {size:,} bytes CRC32 {checksum:#010x} OK")
    if digest == STOCK_SHA256:
        print("Exact match for the archived TM21 4.17.06 download.")
    else:
        print("Differs from the archived TM21 4.17.06 download.")
        if args.file.resolve() == STOCK:
            parser.exit(1)
