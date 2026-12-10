"""The Glassly changes to a stock Halliday G2 AP image: the hook in its startup rcS and the UI strings."""

from collections import namedtuple
import hashlib
import struct

from .base import FlashError

Build = namedtuple("Build", "number firmware size sha256")
# Stock AP images the hook accepts. size is the image length inside the larger partition, and sha256 is taken over
# the installed image: the OTA ships ffffffff where the BES boot magic goes and the installer stamps the magic last.
# An entry is added only after the hook and a glassly.o traced for that build have been written to developer glasses
# and seen booting (AGENTS.md: a new kind is accepted in its own commit, citing that evidence).
BUILDS = (
    Build(2279, "1.2.0.202610232100", 6126500, "653dd00d029a7a619c6f74d9898efe4daf7e3057a9d99046e89e7a502556a18d"),
)
BOOT_MAGIC = bytes.fromhex("1cec57be")
ROMFS_MAGIC = b"-rom1fs-"
SECTOR_SIZE = 0x2000
MARKER = "/data/glassly.boot"
DISABLE = "/data/glassly.off"
SCRIPT = "/data/glassly.sh"
# UI strings as (stock text, Glassly text), each found as a whole NUL-terminated entry of the packed string table, so
# every replacement keeps the stock byte length. A string a build does not hold exactly once is left alone. The first
# entry is the device name on the About screen.
STRINGS = (
    (b"Halliday Glasses", b"Glassly G2 (CFW)"),
    (b"Waiting for Halliday AI's response...", b"Awaiting the Glassly AI's response..."),
    (b"Halliday AI is listening...", b"Glassly is listening now..."),
    (b"Press and hold the Action Button to activate Halliday AI.",
     b"Press and hold the Action Button to wake your Glassly AI."),
    (b"Halliday Al is listening...", b"Glassly is listening now..."),
    (b"Weather isn\xe2\x80\x99t available.\nTry again later or select a \nlocation in the Halliday app.",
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


def _find_in_romfs(image, base, path):
    offset = 16 + ((image.index(b"\0", base + 16) - base - 16 + 16) & ~15)
    parts = path.strip("/").split("/")
    seen = set()
    for depth, part in enumerate(parts):
        while offset:
            if offset in seen:
                raise FlashError("The AP startup ROMFS links back to an entry it already visited.")
            seen.add(offset)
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


def find_file(image, path):
    """The data offset and size of path in the one ROMFS of the image that holds it."""
    found, base = [], image.find(ROMFS_MAGIC)
    while base >= 0:
        try:
            found.append(_find_in_romfs(image, base, path))
        except (FlashError, ValueError, UnicodeDecodeError, struct.error):
            pass
        base = image.find(ROMFS_MAGIC, base + 1)
    if len(found) != 1:
        raise FlashError(f"The AP image has {len(found)} startup ROMFS volumes holding /{path}; expected one.")
    return found[0]


def stock_build(ap):
    """The entry of BUILDS whose stock image the AP partition holds."""
    for build in BUILDS:
        if hashlib.sha256(ap[:build.size]).hexdigest() == build.sha256:
            return build
    known = ", ".join(str(build.number) for build in BUILDS)
    raise FlashError(f"The AP partition does not hold a stock image of a supported build ({known}). Glassly only hooks "
                     "unmodified firmware; reinstall a supported update in the Halliday app.")


def _string_at(image, text):
    entry = b"\0" + text + b"\0"
    at = image.find(entry)
    if at < 0 or image.find(entry, at + 1) >= 0:
        return None
    return at + 1


def cfw_image(ap, body=HOOKED_BODY):
    """A stock AP partition read with the Glassly startup hook and UI strings applied."""
    build = stock_build(ap)
    start, size = find_file(ap, "init.d/rcS")
    if ap[start:start + size] != STOCK_RCS:
        raise FlashError(f"The startup script of build {build.number} differs from the one the hook replaces; update "
                         "STOCK_RCS and the hooked script for it.")
    if start // SECTOR_SIZE != (start + size - 1) // SECTOR_SIZE:
        raise FlashError("The startup script crosses a flash sector; refusing to hook it.")
    image = bytearray(ap)
    image[start:start + size] = hooked_rcs(body)
    for stock, text in STRINGS:
        assert len(text) == len(stock)
        offset = _string_at(ap, stock)
        if offset is not None:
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
    for text in STRINGS[0]:
        if _string_at(ap, text) is not None:
            return text.decode("ascii")
    return None
