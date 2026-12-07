"""Back up a Halliday G2 over filesystem FTP, and install or remove the Glassly startup hook."""

import asyncio
from datetime import datetime, timezone
import ftplib
import hashlib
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
DEVELOPER = "GLASSLY_FLASHER_DEVELOPER"
MIN_BATTERY = 50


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


def load_backup(path, serial):
    path = Path(path)
    manifest = json.loads((path / "manifest.json").read_text())
    if not manifest.get("complete") or manifest["device"].get("sn") != serial:
        raise FlashError(f"{path} is not a complete backup of these glasses. Run `--cli halliday-g2 backup` first.")
    if manifest.get("ap") != "stock-2279":
        raise FlashError(f"{path} does not hold the stock build 2279 AP. Take a backup of unhooked stock glasses.")
    ap = (path / "ap.bin").read_bytes()
    if hashlib.sha256(ap).hexdigest() != manifest["partitions"]["ap"]["sha256"]:
        raise FlashError(f"{path / 'ap.bin'} no longer matches its manifest. Take a new backup.")
    return ap


def developer_only():
    if os.environ.get(DEVELOPER) != "1":
        raise FlashError("Writing the Halliday G2 startup hook is limited to developer glasses until it has been "
                         "verified on hardware.")


def _write_sector(filesystem, ap, sector, data, expected):
    try:
        filesystem.write_at("/dev/ap", sector, data)
    except FlashError as error:
        print(f"{error} Reading /dev/ap back.", file=sys.stderr)
    return filesystem.read_twice("/dev/ap", len(ap)) == expected


def _mixed(current, saved, target):
    """True when some sector of current matches neither the backup nor the Glassly image."""
    size = hook.SECTOR_SIZE
    return len(current) != len(saved) or any(
        current[sector:sector + size] != target[sector:sector + size] for sector in hook.changed_sectors(current, saved))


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


def install_hook(backup_path):
    def work(filesystem, info):
        saved = load_backup(backup_path, info["sn"])
        if not isinstance(info.get("battery"), int) or info["battery"] < MIN_BATTERY:
            raise FlashError(f"Charge the glasses to at least {MIN_BATTERY}% first.")
        target = hook.cfw_image(saved)
        current = filesystem.read_twice("/dev/ap", len(saved))
        if _mixed(current, saved, target):
            raise FlashError("The AP partition changed since that backup. Take a new backup; nothing was written.")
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
    result = {"ap": state, "about_label": hook.about_label(ap), "module_present": filesystem.exists("/data", "glassly.o"),
              "disabled": filesystem.exists("/data", "glassly.off"), "boot_marker": None}
    if filesystem.exists("/data", "glassly.boot"):
        result["boot_marker"] = filesystem.read(hook.MARKER, 4096).decode("utf-8", "replace").strip()
    return result
