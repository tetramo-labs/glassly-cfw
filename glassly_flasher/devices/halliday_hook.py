"""The Glassly changes to the Halliday G2 build 2279 AP image: the hook in its startup rcS and the UI strings."""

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
SCRIPT = "/data/glassly.sh"
# UI strings as (AP offset, stock text, Glassly text). The table packs strings back to back, so every replacement
# keeps the stock byte length. The first entry is the device name on the About screen.
STRINGS = (
    (0x184D24, b"Halliday Glasses", b"Glassly G2 (CFW)"),
    (0x17B0CC, b"Waiting for Halliday AI's response...", b"Awaiting the Glassly AI's response..."),
    (0x17B292, b"Halliday AI is listening...", b"Glassly is listening now..."),
    (0x17EF20, b"Press and hold the Action Button to activate Halliday AI.",
     b"Press and hold the Action Button to wake your Glassly AI."),
    (0x17EFC8, b"Halliday Al is listening...", b"Glassly is listening now..."),
    (0x1818AE, b"Weather isn\xe2\x80\x99t available.\nTry again later or select a \nlocation in the Halliday app.",
     b"Weather isn\xe2\x80\x99t available.\nTry again later or select a \nlocation in your Glassly app."),
)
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
    b"sh " + SCRIPT.encode() + b" &\nfi\nfi\n"
)
# The first hook, written to development glasses on 2026-12-06, loaded a module that was never installed.
FIRST_HOOKED_BODY = HOOKED_BODY.replace(b"sh " + SCRIPT.encode() + b" &", b"insmod /data/glassly.o glassly")


def hooked_rcs(body=HOOKED_BODY):
    padding = len(STOCK_RCS) - len(body) - 2
    if padding < 0:
        raise AssertionError("The hooked rcS is longer than the stock file.")
    return body + b"#" + b" " * padding + b"\n"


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


def cfw_image(ap, body=HOOKED_BODY):
    """A stock AP partition read with the Glassly startup hook and UI strings applied."""
    stock_image(ap)
    start, size = find_file(ap, "init.d/rcS")
    if ap[start:start + size] != STOCK_RCS:
        raise FlashError("The startup script in the AP partition differs from stock build 2279.")
    if start // SECTOR_SIZE != (start + size - 1) // SECTOR_SIZE:
        raise FlashError("The startup script crosses a flash sector; refusing to hook it.")
    image = bytearray(ap)
    image[start:start + size] = hooked_rcs(body)
    for offset, stock, text in STRINGS:
        if len(text) != len(stock) or ap[offset - 1:offset + len(stock) + 1] != b"\0" + stock + b"\0":
            raise FlashError(f"The text {stock.decode()!r} is not where stock build 2279 keeps it.")
        image[offset:offset + len(text)] = text
    return bytes(image)


def earlier_images(ap):
    """Glassly images that glasses may still hold, each replaceable by the current one."""
    return [cfw_image(ap, FIRST_HOOKED_BODY)]


def changed_sectors(before, after):
    return [offset for offset in range(0, len(before), SECTOR_SIZE)
            if before[offset:offset + SECTOR_SIZE] != after[offset:offset + SECTOR_SIZE]]


def hooked(ap):
    start, size = find_file(ap, "init.d/rcS")
    return ap[start:start + size] in (hooked_rcs(), hooked_rcs(FIRST_HOOKED_BODY))


def current(ap):
    start, size = find_file(ap, "init.d/rcS")
    return ap[start:start + size] == hooked_rcs()


def about_label(ap):
    offset, stock, _text = STRINGS[0]
    return ap[offset:offset + len(stock)].decode("ascii", "replace")
