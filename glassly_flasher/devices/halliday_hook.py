"""The startup ROMFS embedded in the Halliday G2 build 2279 AP image, and the Glassly hook in its rcS."""

import hashlib
import struct

from .base import FlashError

STOCK_AP_SIZE = 6126500
# The OTA ships the image with ffffffff where the BES boot magic goes; the installer stamps the magic last, so an
# installed AP is the stock image with these first four bytes.
BOOT_MAGIC = bytes.fromhex("1cec57be")
STOCK_AP_SHA256 = "653dd00d029a7a619c6f74d9898efe4daf7e3057a9d99046e89e7a502556a18d"
ROMFS_OFFSET = 0x2803F8
SECTOR_SIZE = 0x2000
MARKER = "/data/glassly.boot"
DISABLE = "/data/glassly.off"
MODULE = "/data/glassly.o"
STOCK_RCS = (
    b"set +e\nuname -a > /dev/log\nif [ $wifi.rftest.mode != 1 ]\nthen\n"
    b'if [ "$agingtest" == "true" ]\nthen\n echo "we are in aging test mode. call your app."\nfi\n'
    b'echo "testmode: " $TESTMODE\nbluetoothd &\necho "ADBDMODE: " $ADBDMODE\n'
    b'if [ "$ADBDMODE" == "true" ]\nthen\necho "Start adbd and conn with background"\nadbd &\nsleep 1\nconn &\nfi\nfi\n'
)
HOOKED_BODY = (
    b"set +e\nuname -a > /dev/log\nif [ $wifi.rftest.mode != 1 ]\nthen\nbluetoothd &\n"
    b'if [ "$ADBDMODE" == "true" ]\nthen\necho "Start adbd and conn with background"\nadbd &\nsleep 1\nconn &\nfi\n'
    b"uname -a > " + MARKER.encode() + b"\nif [ ! -f " + DISABLE.encode() + b" ]\nthen\n"
    b"insmod " + MODULE.encode() + b" glassly\nfi\nfi\n"
)


def hooked_rcs():
    padding = len(STOCK_RCS) - len(HOOKED_BODY) - 2
    if padding < 0:
        raise AssertionError("The hooked rcS is longer than the stock file.")
    return HOOKED_BODY + b"#" + b" " * padding + b"\n"


def _entry(image, offset):
    following, spec, size, _checksum = struct.unpack_from(">IIII", image, offset)
    end = image.index(b"\0", offset + 16)
    name = image[offset + 16:end].decode("ascii")
    return following & ~15, following & 7, spec, size, name, offset + ((end - offset + 16) & ~15)


def find_file(image, path):
    base = ROMFS_OFFSET
    if image[base:base + 8] != b"-rom1fs-":
        raise FlashError("The AP image has no startup ROMFS where build 2279 keeps it.")
    offset = 16 + ((image.index(b"\0", base + 16) - base - 16 + 16) & ~15)
    parts = path.strip("/").split("/")
    for depth, part in enumerate(parts):
        while offset:
            following, kind, spec, size, name, data = _entry(image, base + offset)
            if name == part:
                break
            offset = following
        else:
            raise FlashError(f"The AP startup ROMFS has no {path}.")
        if depth == len(parts) - 1:
            if kind != 2:
                raise FlashError(f"{path} in the AP startup ROMFS is not a regular file.")
            return data, size
        if kind != 1:
            raise FlashError(f"{path} in the AP startup ROMFS is not a directory.")
        offset = spec


def stock_image(ap):
    image = ap[:STOCK_AP_SIZE]
    if hashlib.sha256(image).hexdigest() != STOCK_AP_SHA256:
        raise FlashError("The AP partition does not hold the stock build 2279 image. Glassly only hooks unmodified "
                         "build 2279; reinstall that update in the Halliday app.")
    return image


def hook_sector(ap):
    """Return the sector offset, the stock sector and the hooked sector for an AP partition read."""
    stock_image(ap)
    start, size = find_file(ap, "init.d/rcS")
    if ap[start:start + size] != STOCK_RCS:
        raise FlashError("The startup script in the AP partition differs from stock build 2279.")
    sector = start & ~(SECTOR_SIZE - 1)
    if start + size > sector + SECTOR_SIZE:
        raise FlashError("The startup script crosses a flash sector; refusing to hook it.")
    before = bytes(ap[sector:sector + SECTOR_SIZE])
    after = bytearray(before)
    after[start - sector:start - sector + size] = hooked_rcs()
    return sector, before, bytes(after)


def hooked(ap):
    start, size = find_file(ap, "init.d/rcS")
    return ap[start:start + size] == hooked_rcs()
