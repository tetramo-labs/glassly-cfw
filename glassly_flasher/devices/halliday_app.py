"""Halliday G2 as the app's device: find the glasses, then back up, install, restore or test over Bluetooth and the
glasses' own Wi-Fi."""

import asyncio
import importlib
import json
import re
import sys

from .base import FlashError, Installed
from . import halliday_cfw as cfw
from . import halliday_wifi as wifi

NAME = re.compile(r"Halliday-G2-[0-9A-Za-z]{2,8}")


async def _scan(timeout):
    from bleak import BleakScanner
    found = await BleakScanner.discover(timeout=timeout, return_adv=True)
    names = set()
    for device, advertisement in found.values():
        name = (advertisement.local_name or device.name or "").removesuffix("-LE")
        if NAME.fullmatch(name):
            names.add(name)
    return sorted(names)


def find_glasses(reporter, timeout=10, attempts=6):
    for _ in range(attempts):
        reporter.check_cancel()
        names = asyncio.run(_scan(timeout))
        if len(names) == 1:
            reporter.log(f"Found {names[0]}.")
            return names[0]
        if len(names) > 1:
            raise FlashError(f"More than one pair of glasses is advertising ({', '.join(names)}). Switch off the "
                             "ones you are not flashing and start again.")
        reporter.status("Looking for the glasses")
    raise FlashError("No Halliday G2 glasses were found. Wake them, close the Halliday and Glassly apps on your phone "
                     "(or switch the phone's Bluetooth off), keep them close to this Mac and start again.")


def _installed(ap, info, revision=None):
    if ap == "hooked":
        return Installed("glassly-cfw", info.get("firmware"), revision)
    return Installed("stock" if ap.startswith("stock-") else "unknown", info.get("firmware"))


def _identify(filesystem, info):
    found = cfw.check(filesystem, info)
    module = cfw.module_bytes()
    current = found["ap"] == "hooked" and filesystem.exists("/data", cfw.MODULE.rsplit("/", 1)[1]) \
        and filesystem.read(cfw.MODULE, len(module) + 1) == module
    return {**found, "installed": _installed(found["ap"], info, int(cfw.MODULE_REVISION) if current else None)}


def _backup(filesystem, info):
    taken = cfw.backup(filesystem, info)
    return {**taken, "installed": _installed(taken["ap"], info)}


def _test(filesystem, info):
    result = cfw.self_test()(filesystem, info)
    if not result["passed"]:
        return result
    return {**result, "installed": _installed("hooked", info, int(cfw.MODULE_REVISION))}


def _install(filesystem, info):
    taken = cfw.backup(filesystem, info)
    print(f"Backup saved to {taken['backup']}.", file=sys.stderr)
    saved = cfw.stock_backup(info["sn"])
    print(f"Writing from the stock startup partition saved in {saved}.", file=sys.stderr)
    result = cfw.install_hook(saved, development=False)(filesystem, info)
    return {**result, "backup": taken["backup"], "restore_from": str(saved),
            "installed": _installed("hooked", info, int(cfw.MODULE_REVISION))}


def _restore(filesystem, info):
    saved = cfw.stock_backup(info["sn"])
    print(f"Putting back the stock startup partition saved in {saved}.", file=sys.stderr)
    return {**cfw.remove_hook(saved)(filesystem, info), "restored_from": str(saved),
            "installed": Installed("stock", info.get("firmware"))}


def run(mode, output, reporter, **_extra):
    if sys.platform != "darwin":
        raise FlashError("Halliday G2 runs from macOS for now.")
    importlib.import_module("bleak")
    reporter.check_cancel()
    reporter.status("Looking for the glasses")
    name = find_glasses(reporter)
    reporter.check_cancel()
    work = {"install": _install, "restore": _restore, "backup": _backup, "test": _test,
            "identify": _identify}[mode]
    reporter.status({"install": "Backing up, then installing", "restore": "Restoring the official startup files",
                     "backup": "Backing up every partition", "test": "Running the CFW test suite",
                     "identify": "Reading the installed firmware"}[mode])
    result = cfw.run(name, wifi.interface(), work)
    if "installed" in result:
        reporter.installed(result.pop("installed"))
    if mode == "test":
        (output / "test-report.json").write_text(json.dumps(result, indent=2) + "\n")
        if not result["passed"]:
            raise FlashError(f"{len(result['failed'])} of {len(result['checks'])} checks failed: "
                             f"{', '.join(result['failed'])}. The log above says what each one saw.")
    return result
