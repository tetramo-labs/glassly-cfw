"""Back up a Halliday G2 over filesystem FTP, and install or remove the Glassly startup hook."""

import asyncio
from datetime import datetime, timezone
import ftplib
import hashlib
import json
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tarfile
import time

from .. import paths
from .base import FlashError
from . import halliday_ftp as ftp
from . import halliday_hook as hook
from . import halliday_protocol as protocol
from . import halliday_wifi as wifi
from .halliday_link import Link, require_build
from .halliday_protocol import BOND_KEY_PATTERN

PACKAGE = "com.halliday.oasis"
MMKV = f"/data/data/{PACKAGE}/app_flutter/mmkv/mmkv.default"
DEVELOPER = "GLASSLY_FLASHER_DEVELOPER"
MIN_BATTERY = 50
# The startup hook runs this in the background. While /data/glassly.dev exists it runs each NuttShell script that
# arrives as /tmp/glassly.cmd, which is how a computer gets a shell on glasses that have no USB data line. A NuttShell
# script stops at the first failing command unless it starts with `set +e`, and each command script runs as a
# background task so one that hangs leaves the loop running.
DEVELOPMENT = "/data/glassly.dev"
# A testing aid, on only after the `watchdog on` command: while this script exists the glasses restart themselves
# every WATCH_SECONDS in which no command arrived, so a session that lost them gets them back without anyone pressing
# the power button. The startup script that `hook` and the phone app store never starts it; `watchdog on` stores
# WATCH_AGENT in its place and `watchdog off` puts AGENT back.
WATCHDOG, KEEPALIVE, WATCH_SECONDS = "/data/glassly.watch", "/tmp/glassly.keep", 300
WATCH = (f"set +e\nwhile [ -f {WATCHDOG} ]\ndo\nsleep {WATCH_SECONDS}\nif [ -f {KEEPALIVE} ]\nthen\nrm {KEEPALIVE}\n"
         f"else\nif [ -f {WATCHDOG} ]\nthen\nreboot\nfi\nfi\ndone\n").encode()
# The native module draws frames that arrive as /data2/upload/g.fr. It loads LOAD_DELAY seconds after startup so
# that a module that takes the glasses down still leaves time to delete it over Bluetooth and FTP: nothing run from
# a startup shell task can keep a marker, because writing /data from one takes the glasses down too.
MODULE, LOADER, LOAD_DELAY = "/data/glassly.o", "/data/glassly.load", 45
MODULE_FILE = Path(__file__).resolve().parents[2] / "projects" / "halliday-g2" / "module" / "glassly.o"
MODULE_REVISION = "3"
BUNDLED_MODULE = f"halliday/glassly-halliday-g2-module-{MODULE_REVISION}.o"
LOAD = f"set +e\nsleep {LOAD_DELAY}\ninsmod {MODULE} glassly\n".encode()
COMMAND, RUNNING, OUTPUT, FINISHED = "/tmp/glassly.cmd", "/tmp/glassly.run", "/tmp/glassly.out", "/tmp/glassly.done"
_LOOP = (f"sh {LOADER} &\nwhile [ -f {DEVELOPMENT} ]\ndo\nif [ -f {COMMAND} ]\nthen\nmv {COMMAND} {RUNNING}\nsh {RUNNING} &\n"
         f"fi\nsleep 1\ndone\n")
AGENT = f"set +e\n{_LOOP}".encode()
WATCH_AGENT = f"set +e\nsh {WATCHDOG} &\n{_LOOP}".encode()


def folder():
    path = paths.backups_dir() / "halliday-g2"
    path.mkdir(mode=0o700, parents=True, exist_ok=True)
    return path


def _private(path, data):
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(descriptor, "wb") as output:
        output.write(data)
        output.flush()
        os.fsync(output.fileno())


def _varint(data, offset):
    value = shift = 0
    while offset < len(data):
        byte = data[offset]
        offset += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, offset
        shift += 7
    raise ValueError("truncated varint")


def bond_keys(mmkv):
    """The newest device_bond_keys record in an MMKV log. MMKV appends, so the last parseable copy wins."""
    name = b"device_bond_keys"
    found = None
    start = mmkv.find(name)
    while start >= 0:
        try:
            _outer, offset = _varint(mmkv, start + len(name))
            size, offset = _varint(mmkv, offset)
            record = json.loads(mmkv[offset:offset + size])
            if isinstance(record, dict) and record and all(
                    isinstance(v, str) and BOND_KEY_PATTERN.fullmatch(v) for v in record.values()):
                found = record
        except (ValueError, UnicodeDecodeError):
            pass
        start = mmkv.find(name, start + 1)
    if found is None:
        raise FlashError("No Halliday bond key in that app data. Pair the glasses in the Halliday app first.")
    return found


def read_mmkv(serial=None, mmkv=None, archive=None):
    if mmkv:
        return Path(mmkv).read_bytes()
    if archive:
        with tarfile.open(archive) as bundle:
            for member in bundle.getmembers():
                if member.isfile() and member.name.endswith("app_flutter/mmkv/mmkv.default"):
                    return bundle.extractfile(member).read()
        raise FlashError("That archive holds no Halliday app MMKV store.")
    from .rokid.adb import find
    adb = [find(), "-s", serial] if serial else [find(), "-d"]
    result = subprocess.run([*adb, "exec-out", "su", "-c", "cat " + MMKV], capture_output=True, timeout=20)
    if result.returncode or not result.stdout:
        raise FlashError("Could not read the Halliday app data. Connect the rooted phone over USB and allow root "
                         "for the shell.")
    return result.stdout


def save_bond_keys(keys):
    path = folder() / "bond-keys.json"
    _private(path, json.dumps(keys, indent=2).encode())
    return path


def bond_key():
    path = folder() / "bond-keys.json"
    if not path.exists():
        return protocol.GLASSLY_BOND_KEY
    keys = set(json.loads(path.read_text()).values())
    if len(keys) != 1:
        raise FlashError(f"{path} holds {len(keys)} different bond keys; keep only the pair you are connecting to.")
    return keys.pop()


async def _session(name, interface, work):
    key = bond_key()
    link = await Link.open(name)
    try:
        info = await link.handshake(key)
        require_build(info)
        print(f"Connected to {name}: build {info['build_no']}, battery {info.get('battery')}%.", file=sys.stderr)
        ssid, wifi_password = await link.access_point()
        password = await link.filesystem_ftp()
        beat = asyncio.create_task(_keep_alive(link))
        try:
            print(f"Joining the glasses Wi-Fi {ssid} on {interface}.", file=sys.stderr)
            await asyncio.to_thread(wifi.join, interface, ssid, wifi_password)
            return await asyncio.to_thread(_with_filesystem, password, work, info)
        finally:
            beat.cancel()
            await asyncio.gather(beat, return_exceptions=True)
            await link.stop_services()
            await asyncio.to_thread(wifi.leave, interface, ssid)
    finally:
        await link.close()


async def _keep_alive(link):
    try:
        await link.heartbeat()
    except FlashError:
        print("The glasses stopped answering heartbeats.", file=sys.stderr)


def _with_filesystem(password, work, info):
    filesystem = ftp.FileSystem(password)
    try:
        return work(filesystem, info)
    finally:
        filesystem.close()


def run(name, interface, work):
    if sys.platform != "darwin":
        raise FlashError("Halliday G2 filesystem access runs on macOS for now.")
    from bleak.exc import BleakError
    try:
        return asyncio.run(_session(name, interface, work))
    except (BleakError, asyncio.TimeoutError, ftplib.Error, EOFError) as error:
        raise FlashError(f"The glasses connection failed ({type(error).__name__}: {error}). Restart the glasses and "
                         "try again.") from error


def _ap_state(ap):
    try:
        return f"stock-{hook.stock_build(ap).number}"
    except FlashError:
        pass
    try:
        return "hooked" if hook.hooked(ap) else "unknown"
    except (FlashError, ValueError):
        return "unknown"


def backup(filesystem, info):
    sizes = filesystem.devices()
    if "ap" not in sizes:
        raise FlashError("The glasses did not list /dev/ap. Nothing was saved.")
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    target = folder() / f"{ftp.safe_name(info['sn'])}-{stamp}"
    target.mkdir(mode=0o700)
    manifest = {"device": {key: info.get(key) for key in ("model", "sn", "bt_name", "build_no", "firmware")},
                "created_utc": stamp, "complete": False, "partitions": {}}
    _private(target / "dev-listing.json", json.dumps(sizes, indent=2).encode())
    for name in (name for name in ftp.PARTITIONS if name in sizes):
        print(f"Reading /dev/{name} twice ({sizes[name]:,} bytes).", file=sys.stderr)
        if name in ftp.LIVE:
            first, second = filesystem.read_pair("/dev/" + name, sizes[name])
        else:
            first = second = filesystem.read_twice("/dev/" + name, sizes[name])
        entry = {"bytes": len(first), "sha256": ftp.sha256(first), "stable": first == second}
        _private(target / f"{name}.bin", first)
        if first != second:
            _private(target / f"{name}.second.bin", second)
            entry["second_sha256"] = ftp.sha256(second)
        manifest["partitions"][name] = entry
        _private(target / "manifest.json", json.dumps(manifest, indent=2).encode())
    ap = (target / "ap.bin").read_bytes()
    manifest["ap"] = _ap_state(ap)
    if "bes_flash" in manifest["partitions"]:
        flash = (target / "bes_flash.bin").read_bytes()
        manifest["ap_in_flash_at"] = hex(flash.find(ap[:65536])) if ap[:65536] in flash else None
    manifest["complete"] = True
    _private(target / "manifest.json", json.dumps(manifest, indent=2).encode())
    return {"backup": str(target), "ap": manifest["ap"],
            "partitions": {name: entry["sha256"] for name, entry in manifest["partitions"].items()}}


def load_backup(path, serial):
    path = Path(path)
    manifest = json.loads((path / "manifest.json").read_text())
    if not manifest.get("complete") or manifest["device"].get("sn") != serial:
        raise FlashError(f"{path} is not a complete backup of these glasses. Run `--cli halliday-g2 backup` first.")
    if manifest.get("ap") not in {f"stock-{build.number}" for build in hook.BUILDS}:
        raise FlashError(f"{path} does not hold a stock AP of a supported build. Take a backup of unhooked stock "
                         "glasses.")
    ap = (path / "ap.bin").read_bytes()
    if hashlib.sha256(ap).hexdigest() != manifest["partitions"]["ap"]["sha256"]:
        raise FlashError(f"{path / 'ap.bin'} no longer matches its manifest. Take a new backup.")
    return ap


def module_bytes():
    return paths.firmware(BUNDLED_MODULE)


def stock_backup(serial):
    """The newest complete backup of these glasses that holds a stock AP of a supported build."""
    stock = {f"stock-{build.number}" for build in hook.BUILDS}
    found = []
    for manifest in folder().glob("*/manifest.json"):
        try:
            record = json.loads(manifest.read_text())
        except (OSError, ValueError):
            continue
        if record.get("complete") and record.get("ap") in stock and record.get("device", {}).get("sn") == serial:
            found.append((record.get("created_utc", ""), manifest.parent))
    if not found:
        raise FlashError(f"No backup of these glasses (serial {serial}) holds their stock startup partition, so there "
                         f"is no way back to write from. Back up glasses that run the official firmware first.")
    return max(found)[1]


def developer_only():
    if os.environ.get(DEVELOPER) != "1":
        raise FlashError("This command also turns on the developer command loop and is limited to developer glasses. "
                         "Use Install in the Glassly Flash Tool app instead.")


def _write_sector(filesystem, ap, sector, data, expected):
    try:
        filesystem.write_at("/dev/ap", sector, data)
    except FlashError as error:
        print(f"{error} Reading /dev/ap back.", file=sys.stderr)
    return filesystem.read_twice("/dev/ap", len(ap)) == expected


def _mixed(current, saved, target):
    """True when some sector of current matches neither the backup nor the Glassly image."""
    size = hook.SECTOR_SIZE
    known = [target, *hook.earlier_images(saved)]
    return len(current) != len(saved) or any(
        all(current[sector:sector + size] != image[sector:sector + size] for image in known)
        for sector in hook.changed_sectors(current, saved))


def _move(filesystem, current, target):
    """Write the sectors where current differs from target, one at a time, each checked by a full readback."""
    size = hook.SECTOR_SIZE
    written = []
    for sector in hook.changed_sectors(current, target):
        step = current[:sector] + target[sector:sector + size] + current[sector + size:]
        print(f"Writing the sector at AP 0x{sector:x}. Keep the glasses close and powered.", file=sys.stderr)
        if not _write_sector(filesystem, current, sector, target[sector:sector + size], step):
            if filesystem.read_twice("/dev/ap", len(current)) == current:
                raise FlashError(f"The glasses did not take the sector at AP 0x{sector:x}; it still reads back as "
                                 "before. Run the command again.")
            restored = _write_sector(filesystem, current, sector, current[sector:sector + size], current)
            raise FlashError(f"The sector at AP 0x{sector:x} did not read back correctly. " + (
                "Its previous contents were written back and verified." if restored else
                "Writing its previous contents back did not verify either. Do not restart the glasses; run "
                "`--cli halliday-g2 unhook` with the same backup."))
        current = step
        written.append(f"0x{sector:x}")
    return written


def install_hook(backup_path, development=True):
    def work(filesystem, info):
        saved = load_backup(backup_path, info["sn"])
        if not isinstance(info.get("battery"), int) or info["battery"] < MIN_BATTERY:
            raise FlashError(f"Charge the glasses to at least {MIN_BATTERY}% first.")
        target = hook.cfw_image(saved)
        current = filesystem.read_twice("/dev/ap", len(saved))
        if _mixed(current, saved, target):
            raise FlashError("The AP partition changed since that backup. Take a new backup; nothing was written.")
        files = [(hook.SCRIPT, AGENT), (LOADER, LOAD), (MODULE, module_bytes())]
        if development:
            files.append((DEVELOPMENT, b"1\n"))
        for path, data in files:
            filesystem.write_file(path, data)
        if current == target:
            return {"hooked": True, "sectors": []}
        filesystem.delete(hook.MARKER)
        return {"hooked": True, "sectors": _move(filesystem, current, target),
                "next": "Restart the glasses, then run `--cli halliday-g2 check`."}
    return work


def remove_hook(backup_path):
    def work(filesystem, info):
        saved = load_backup(backup_path, info["sn"])
        current = filesystem.read_twice("/dev/ap", len(saved))
        if current == saved:
            return {"hooked": False, "changed": False}
        if _mixed(current, saved, hook.cfw_image(saved)):
            raise FlashError("The AP partition differs from both the backup and the Glassly image. Nothing was "
                             "written.")
        _move(filesystem, current, saved)
        return {"hooked": False, "changed": True, "next": "Restart the glasses to run the stock startup script."}
    return work


def check(filesystem, info):
    sizes = filesystem.devices()
    ap = filesystem.read("/dev/ap", sizes["ap"])
    state = _ap_state(ap)
    result = {"ap": state, "about_label": hook.about_label(ap), "current_hook": state == "hooked" and hook.current(ap),
              "script_present": filesystem.exists("/data", "glassly.sh"),
              "disabled": filesystem.exists("/data", "glassly.off"), "boot_marker": None}
    if filesystem.exists("/data", "glassly.boot"):
        result["boot_marker"] = filesystem.read(hook.MARKER, 4096).decode("utf-8", "replace").strip()
    return result


def shell(script, timeout=30):
    """Run NuttShell lines through the startup script's command loop and return what they wrote to OUTPUT."""
    def work(filesystem, info):
        return run_shell(filesystem, script, timeout)
    return work


def run_shell(filesystem, script, timeout=30):
    present = filesystem.names("/tmp")
    for path in (FINISHED, OUTPUT):
        if path.rsplit("/", 1)[1] in present:
            filesystem.delete(path)
    filesystem.write_file(KEEPALIVE, b"1\n")
    filesystem.write_file(COMMAND + ".new", f"set +e\n{script}\necho done > {FINISHED}\n".encode())
    filesystem.rename(COMMAND + ".new", COMMAND)
    deadline = time.monotonic() + timeout
    while FINISHED.rsplit("/", 1)[1] not in (present := filesystem.names("/tmp")):
        if time.monotonic() > deadline:
            raise FlashError("The glasses did not run the command. Check that they were restarted after `hook` "
                             f"and that {DEVELOPMENT} exists.")
        time.sleep(0.5)
    output = filesystem.read(OUTPUT, 1 << 20) if OUTPUT.rsplit("/", 1)[1] in present else b""
    return {"output": output.decode("utf-8", "replace")}


def watchdog(enabled):
    """Turn the idle restart on or off. Turning it on also starts it, so no restart is needed. Only the startup
    script stored here starts it again after a restart, so glasses that were never given this command never run it."""
    def work(filesystem, info):
        if not enabled:
            filesystem.write_file(hook.SCRIPT, AGENT)
            filesystem.delete(WATCHDOG)
            return {"watchdog": False}
        filesystem.write_file(WATCHDOG, WATCH)
        filesystem.write_file(hook.SCRIPT, WATCH_AGENT)
        run_shell(filesystem, f"sh {WATCHDOG} &")
        return {"watchdog": True, "restarts_after_idle_seconds": WATCH_SECONDS}
    return work


SCREEN_WIDTH, SCREEN_HEIGHT = 688, 660


def screenshot(path):
    """Save the frame in /dev/fb0, the last one the glasses drew, as a PNG."""
    def work(filesystem, info):
        import zlib
        frame = filesystem.read("/dev/fb0", 4 << 20)[:SCREEN_WIDTH * SCREEN_HEIGHT * 3]
        if len(frame) != SCREEN_WIDTH * SCREEN_HEIGHT * 3:
            raise FlashError("The glasses returned a shorter frame than their display. Wake them and try again.")
        rows = b"".join(b"\0" + frame[row * SCREEN_WIDTH * 3:(row + 1) * SCREEN_WIDTH * 3]
                        for row in range(SCREEN_HEIGHT))

        def chunk(kind, body):
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
        header = struct.pack(">IIBBBBB", SCREEN_WIDTH, SCREEN_HEIGHT, 8, 2, 0, 0, 0)
        Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows))
                               + chunk(b"IEND", b""))
        return {"saved": str(path), "lit_pixels": sum(1 for index in range(0, len(frame), 3) if frame[index + 1])}
    return work


STATUS, FRAME_FILE = "/tmp/glassly.mod", "/data2/upload/g.fr"
CANVAS_X, CANVAS_Y = 24, 90
TEST_BOX = (220, 190, 200, 100)
EMPTY_BOX = (220, 330, 200, 100)


def scene_file(messages, sequence, wake=6, flags=4):
    """A revision 3 scene file (projects/halliday-g2/module/scene.py): the frame header with magic GLS1, then each
    scene message after its u16 length."""
    body = b"".join(struct.pack("<H", len(m)) + m for m in messages)
    return b"GLS1" + struct.pack("<IIBBBB", sequence, 16 + len(body), wake, flags, len(messages), 0) + body


def test_scene(epoch):
    """RESET, then SHOW one filled rectangle of full level over TEST_BOX."""
    rectangle = struct.pack("<BBBB8h", 3, 1, 15, 0, *TEST_BOX, 0, 0, 0, 0)
    show = (struct.pack("<BHHBBB", 38, epoch, 2, 1, 0, 1) + struct.pack("<BII", 1, 1, 1) + rectangle
            + struct.pack("<HII", 1, 1, 1))
    return [struct.pack("<BHHB", 41, epoch, 1, 0), show]


def _lit(frame, box):
    """Pixels of a canvas box that the module drew at full level, on the brighter of the framebuffer's two pages."""
    x, y, w, h = box
    page = SCREEN_WIDTH * SCREEN_HEIGHT * 3
    best = 0
    for start in range(0, len(frame) - page + 1, page):
        count = 0
        for row in range(y, y + h):
            at = start + ((CANVAS_Y + row) * SCREEN_WIDTH + CANVAS_X + x) * 3 + 1
            count += sum(1 for value in frame[at:at + w * 3:3] if value >= 0xF0)
        best = max(best, count)
    return best


def _status(filesystem):
    present = filesystem.names("/tmp")
    if STATUS.rsplit("/", 1)[1] not in present:
        return None
    return filesystem.read(STATUS, 4096).decode("utf-8", "replace").strip()


def _drop(filesystem, data, sequence, timeout=10):
    """Hand the module a frame or scene file and wait for its status line for that sequence."""
    filesystem.write_file(FRAME_FILE, data)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        line = _status(filesystem) or ""
        fields = dict(part.split("=", 1) for part in line.split() if "=" in part)
        if fields.get("seq") == str(sequence):
            return fields
        time.sleep(0.3)
    return None


def self_test(sequence=None):
    """Check every part of the installed CFW and have the running module draw on the panel."""
    def work(filesystem, info):
        checks = []

        def record(name, passed, detail):
            checks.append({"check": name, "passed": bool(passed), "detail": detail})
            print(f"{'PASS' if passed else 'FAIL'}  {name}: {detail}", file=sys.stderr)
            return passed

        record("Glasses build", True, f"build {info.get('build_no')} ({info.get('firmware')}), "
                                      f"battery {info.get('battery')}%")
        sizes = filesystem.devices()
        ap = filesystem.read("/dev/ap", sizes["ap"])
        state = _ap_state(ap)
        record("Startup hook", state == "hooked" and hook.current(ap),
               "current Glassly hook" if state == "hooked" and hook.current(ap) else
               f"startup partition is {state}{' with an older hook' if state == 'hooked' else ''}")
        label = hook.about_label(ap)
        record("Glassly strings", label == "Glassly G2 (CFW)", f"About screen reads {label!r}")
        data = filesystem.names("/data")
        record("Boot marker", "glassly.boot" in data,
               "the hook ran on this boot" if "glassly.boot" in data else "no marker; restart the glasses")
        record("Module enabled", "glassly.off" not in data,
               "not switched off" if "glassly.off" not in data else "/data/glassly.off switches the module off")
        expected = module_bytes()
        installed = filesystem.read(MODULE, len(expected) + 1) if "glassly.o" in data else b""
        record("Module file", installed == expected,
               f"revision {MODULE_REVISION}" if installed == expected else
               "missing" if not installed else f"a different object ({ftp.sha256(installed)[:12]})")
        scripts_ok = ("glassly.sh" in data and "glassly.load" in data and filesystem.read(hook.SCRIPT, 4096) in (AGENT, WATCH_AGENT)
                      and filesystem.read(LOADER, 4096) == LOAD)
        record("Startup scripts", scripts_ok, "startup and loader scripts match" if scripts_ok else
               "missing or different; install again")
        status = _status(filesystem)
        running = record("Module running", status is not None,
                         f"status {status!r}" if status is not None else
                         f"no status file; the module loads {LOAD_DELAY} s after the glasses start")
        if running:
            first = sequence if sequence is not None else random.randrange(1 << 20, 1 << 30)
            answer = _drop(filesystem, scene_file(test_scene(first & 0xFFFF), first), first)
            drew = answer is not None and answer.get("pan") == "0"
            record("Scene runs", drew, f"answered {answer}" if answer else "the module did not answer within 10 s")
            if drew:
                frame = filesystem.read("/dev/fb0", 4 << 20)
                lit, stray = _lit(frame, TEST_BOX), _lit(frame, EMPTY_BOX)
                area = TEST_BOX[2] * TEST_BOX[3]
                record("Panel shows the scene", lit >= area * 9 // 10 and stray < area // 10,
                       f"{lit} of {area} pixels lit in the test box, {stray} next to it")
            released = _drop(filesystem, scene_file([], first + 1, wake=0, flags=1), first + 1)
            record("Display handed back", released is not None,
                   "the stock interface has the display again" if released else "no answer to the release")
        failed = [c["check"] for c in checks if not c["passed"]]
        return {"passed": not failed, "checks": checks, "failed": failed}
    return work
