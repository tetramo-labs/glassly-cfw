"""Back up a Halliday G2 over filesystem FTP, and install or remove the Glassly startup hook."""

import asyncio
from datetime import datetime, timezone
import ftplib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile

from .. import paths
from .base import FlashError
from . import halliday_ftp as ftp
from . import halliday_hook as hook
from . import halliday_wifi as wifi
from .halliday_link import Link, require_build
from .halliday_protocol import BOND_KEY_PATTERN

PACKAGE = "com.halliday.oasis"
MMKV = f"/data/data/{PACKAGE}/app_flutter/mmkv/mmkv.default"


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
        raise FlashError("No saved bond key. Run `--cli halliday-g2 bond-key --from-phone` first.")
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
        hook.stock_image(ap)
        return "stock-2279"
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


def check(filesystem, info):
    sizes = filesystem.devices()
    state = _ap_state(filesystem.read("/dev/ap", sizes["ap"]))
    result = {"ap": state, "module_present": filesystem.exists("/data", "glassly.o"),
              "disabled": filesystem.exists("/data", "glassly.off"), "boot_marker": None}
    if filesystem.exists("/data", "glassly.boot"):
        result["boot_marker"] = filesystem.read(hook.MARKER, 4096).decode("utf-8", "replace").strip()
    return result
