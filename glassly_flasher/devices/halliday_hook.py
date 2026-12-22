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
START = b"sh " + SCRIPT.encode() + b" &"
# The first hook, written to development glasses on 2026-12-06, loaded a module that was never installed.
FIRST_START = b"insmod /data/glassly.o glassly"


def hook_lines(start=START):
    return [b"uname -a > " + MARKER.encode(), b"if [ ! -f " + DISABLE.encode() + b" ]", b"then", start, b"fi"]


def _is_log(line):
    words = line.split()
    return bool(words) and words[0] == b"echo" and not any(mark in line for mark in (b">", b"&", b";", b"|", b"`"))


def _depths(lines):
    """How many if blocks each line is in, its own if or fi line counting as inside and outside in turn."""
    depth, depths = 0, []
    for line in lines:
        word = line.split()[:1]
        depth += (word == [b"if"]) - (word == [b"fi"])
        depths.append(depth)
    return depths


def _without_logs(lines, level, nested):
    """lines less what they echo to the console at this depth and the if blocks that only echo; every one if nested."""
    lines, at = list(lines), 0
    while at < len(lines):
        first, last = at, at
        if _is_log(lines[at]):
            before = lines[at - 1].strip() if at else b""
            after = lines[at + 1].strip() if at + 1 < len(lines) else b""
            alone = before in (b"then", b"else") and after in (b"fi", b"else")
            if alone and before == b"then" and after == b"fi" and at > 1 and lines[at - 2].split()[:1] == [b"if"]:
                first, last = at - 2, at + 1
            if first < at or (not alone and (nested or _depths(lines)[at] == level)):
                del lines[first:last + 1]
                at = first
                continue
        at += 1
    return lines


def hooked_rcs(script=STOCK_RCS, start=START):
    """The startup script of any build with the hook added, at the script's own length.

    The hook goes at the end of the block that starts bluetoothd, so Bluetooth is up before it. Only lines that print
    to the console make room for it.
    """
    unknown = FlashError("The startup script is not one the Glassly hook knows how to extend.")
    lines = script.split(b"\n")
    if lines.pop() != b"" or lines[:1] != [b"set +e"] or lines.count(b"bluetoothd &") != 1:
        raise unknown
    if b"glassly" in script or any(byte != 10 and not 32 <= byte < 127 for byte in script):
        raise unknown
    if any(line.split()[:1] in ([b"while"], [b"until"], [b"for"], [b"exit"]) for line in lines):
        raise unknown
    depths, at = _depths(lines), lines.index(b"bluetoothd &")
    level = depths[at]
    if depths[-1] or min(depths) < 0 or level > 1 or (level and (lines[-1] != b"fi" or 0 in depths[at:-1])):
        raise unknown
    tail = lines[len(lines) - level:]
    lines = lines[:len(lines) - level]
    for nested in (False, True):
        lines = _without_logs(lines, level, nested)
        body = b"\n".join(lines + hook_lines(start) + tail) + b"\n"
        padding = len(script) - len(body) - 2
        if padding >= 0:
            return body + b"#" + b" " * padding + b"\n"
    raise FlashError("The startup script has no room for the Glassly hook.")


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


def cfw_image(ap, start_line=START):
    """A stock AP partition read with the Glassly startup hook and UI strings applied."""
    stock_build(ap)
    return glassly_image(ap, start_line)


def glassly_image(ap, start_line=START):
    """An unmodified AP partition read of any build with the Glassly changes applied; the caller vouches for it."""
    start, size = find_file(ap, "init.d/rcS")
    if start // SECTOR_SIZE != (start + size - 1) // SECTOR_SIZE:
        raise FlashError("The startup script crosses a flash sector; refusing to hook it.")
    image = bytearray(ap)
    image[start:start + size] = hooked_rcs(ap[start:start + size], start_line)
    for stock, text in STRINGS:
        assert len(text) == len(stock)
        offset = _string_at(ap, stock)
        if offset is not None:
            image[offset:offset + len(text)] = text
    return bytes(image)


def earlier_images(ap):
    """Glassly images that glasses may still hold, each replaceable by the current one."""
    return [cfw_image(ap, FIRST_START)]


def changed_sectors(before, after):
    return [offset for offset in range(0, len(before), SECTOR_SIZE)
            if before[offset:offset + SECTOR_SIZE] != after[offset:offset + SECTOR_SIZE]]


def hooked(ap):
    start, size = find_file(ap, "init.d/rcS")
    return ap[start:start + size] in (hooked_rcs(), hooked_rcs(start=FIRST_START))


def current(ap):
    start, size = find_file(ap, "init.d/rcS")
    return ap[start:start + size] == hooked_rcs()


def about_label(ap):
    for text in STRINGS[0]:
        if _string_at(ap, text) is not None:
            return text.decode("ascii")
    return None
