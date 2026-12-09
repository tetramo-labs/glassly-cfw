"""Read Halliday G2 update diagnostics through a USB phone or a Bluetooth capture."""

import argparse
import hashlib
from datetime import datetime, timezone
import ipaddress
import json
from pathlib import Path
import re
import shlex
import socket
import subprocess
import sys
import tempfile
import time
import zlib

from .. import paths
from .base import FlashError
from .halliday_ota import start_frame, finish_frame, stock_package

HOST = "192.168.4.1"
BUILD_2279 = "1.2.0.202610232100"
# The official archive checksum passed to CmdOtaStop, in network byte order.
STOCK_CRC = bytes.fromhex("6788fd80")


def read_trace(capture):
    command = [
        "tshark", "-n", "-r", str(capture), "-Y",
        "(btatt.handle == 0xa002 && (btatt.opcode == 0x52 || btatt.opcode == 0x12))"
        " || (btatt.handle == 0xa005 && btatt.opcode == 0x1b)",
        "-T", "fields", "-e", "btatt.handle", "-e", "bthci_acl.src.bd_addr",
        "-e", "bthci_acl.dst.bd_addr", "-e", "btatt.value",
    ]
    try:
        with subprocess.Popen(command, stdout=subprocess.PIPE, text=True) as process:
            for line in process.stdout:
                fields = line.rstrip("\n").split("\t")
                if len(fields) != 4:
                    continue
                handle, source, destination, value = fields
                outbound = handle == "0xa002"
                peer = destination if outbound else source
                if peer and re.fullmatch(r"(?:[0-9a-fA-F]{2})+", value):
                    yield peer, outbound, bytes.fromhex(value)
            if process.wait():
                raise FlashError("TShark could not read the Bluetooth capture.")
    except FileNotFoundError as error:
        raise FlashError("Install TShark to read Android Bluetooth snoop captures.") from error


def device_info(frame):
    if len(frame) < 10 or len(frame) - 10 != int.from_bytes(frame[8:10], "big"):
        return None
    try:
        record = json.loads(frame[10:])
    except (ValueError, UnicodeError):
        return None
    if (isinstance(record, dict) and record.get("model") == "Oasis" and record.get("sn")
            and type(record.get("build_no")) is int and isinstance(record.get("firmware"), str)):
        return record
    return None


def verify_update(records):
    # Bind each stage to the same glasses, and command acknowledgements to their request ID.
    peers = {}
    for peer, outbound, frame in records:
        if (len(frame) < 8 or frame[:2] != b"BF" or frame[3] != 0x14 or frame[5] != 0x14
                or frame[2] != sum(frame[3:]) % 256):
            continue
        state = peers.setdefault(peer, {})
        sid, command, payload = frame[4], frame[6:8], frame[8:]
        step = state.get("step")
        if not outbound and command == b"\x20\x17":
            info = device_info(frame)
            if info is None:
                continue
            if (step == "restart" and info["sn"] == state["serial"]
                    and info["build_no"] == 2279 and info["firmware"] == BUILD_2279):
                return {"model": "Oasis", "starting_build": state["baseline"],
                        "observed_build": info["build_no"], "firmware": info["firmware"],
                        "ota_crc32": STOCK_CRC.hex(), "post_restart_device_report": True}
            if step is None or state.get("serial") != info["sn"]:
                state.clear()
                state.update(serial=info["sn"], baseline=info["build_no"])
        elif outbound and command == b"\x40\x46":
            state["step"] = "start" if "serial" in state and frame == start_frame(sid) else None
            state["request"] = sid
        elif step == "start" and not outbound and command == b"\x40\x52":
            if sid == state["request"] and payload == b"\0\0":
                state["step"] = "started"
        elif step == "started" and outbound and command == b"\x41\x43":
            state.update(step="finish" if frame == finish_frame(sid, int.from_bytes(STOCK_CRC, "big")) else None, request=sid)
        elif step == "finish" and not outbound and command == b"\x41\x50":
            if sid == state["request"] and not payload:
                state["step"] = "finished"
        elif not outbound and command == b"\x46\x31":
            if step == "finished" and payload == b"\0":
                state["step"] = "rebooting"
            elif step == "rebooting" and payload == b"\x01":
                state["step"] = "restart"
            else:
                state["step"] = None
    raise FlashError("Capture lacks a complete build 2279 transfer-finalization and post-restart device report.")


def phone_command(adb, command, *, root=False, allow_failure=False):
    if root:
        command = shlex.join(["su", "-c", command])
    result = subprocess.run([*adb, "shell", "-T", command], text=True, capture_output=True, timeout=12)
    if result.returncode and not allow_failure:
        raise FlashError("Phone command failed. Check USB debugging, root access and the Halliday app.")
    return result.stdout


def last_report(adb):
    logs = "/data/user/0/com.halliday.oasis/files/logs/app/app_*.log"
    lines = phone_command(adb, "for f in " + logs + '; do [ -f "$f" ] && '
                          + """grep -F ' utf8=' "$f" | grep -F 'build_no' | tail -n 2; done""", root=True)
    for line in reversed(lines.splitlines()):
        stamp, _, payload = line.partition(" utf8=")
        if not payload:
            continue
        try:
            info = json.loads(json.loads(payload))
        except (ValueError, TypeError):
            continue
        if (isinstance(info, dict) and info.get("model") == "Oasis"
                and type(info.get("build_no")) is int
                and re.fullmatch(r"Halliday-G2-[A-Fa-f0-9]{4}", str(info.get("bt_name", "")))):
            return ({"model": "Oasis", "build": info["build_no"], "firmware": info.get("firmware"),
                     "phone_log_time": stamp.partition("|")[0]}, info["bt_name"], info.get("bt_addr"))
    raise FlashError("No G2 device report in the companion logs. Reconnect the glasses in the Halliday app.")


def last_update_check(adb):
    logs = "/data/user/0/com.halliday.oasis/files/logs/app/app_*.log"
    lines = phone_command(adb, "for f in " + logs + '; do [ -f "$f" ] && '
                          + """grep -F 'UpgradeToInfo{needUpdate:' "$f" | tail -n 1; done""", root=True)
    for line in sorted(lines.splitlines(), reverse=True):
        decision = re.search(r"UpgradeToInfo\{needUpdate: (true|false)\b", line)
        build = re.search(r"\btargetFirmwareVersionCode: (\d+)\b", line)
        if decision and build:
            return {"phone_log_time": line.partition("|")[0], "update_offered": decision[1] == "true",
                    "target_build": int(build[1])}
    return None


def companion_bluetooth(adb, address):
    power = phone_command(adb, "settings get global bluetooth_on").strip()
    result = {"adapter_enabled": {"1": True, "0": False}.get(power)}
    if not isinstance(address, str) or not re.fullmatch(r"(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}", address):
        return result
    logs = "/data/user/0/com.halliday.oasis/files/logs/app/app_*.log"
    marker = f"init handshake summary mac={address} "
    command = f'for f in {logs}; do [ -f "$f" ] && grep -iF {shlex.quote(marker)} "$f" | tail -n 1; done'
    for line in sorted(phone_command(adb, command, root=True).splitlines(), reverse=True):
        match = re.search(re.escape(marker) + r"version=(\w+) bond=(\w+) ready=(true|false)\b", line, re.I)
        if match:
            result["last_handshake"] = {"phone_log_time": line.partition("|")[0], "version": match[1],
                                        "bond": match[2], "ready": match[3].lower() == "true"}
            break
    return result


def glasses_address(status, name):
    for line in status.splitlines():
        if not re.search(r'WifiInfo: SSID: "' + re.escape(name) + r'",', line):
            continue
        match = re.search(r"\bIP: /([0-9.]+),", line)
        if match:
            address = ipaddress.IPv4Address(match[1])
            if address in ipaddress.IPv4Network("192.168.4.0/24") and address.packed[-1] not in (0, 1, 255):
                return str(address)
    return None


def phone_endpoint(adb, name):
    address = glasses_address(phone_command(adb, "cmd wifi status"), name)
    if not address:
        return "phone_off_glasses_wifi"
    route = phone_command(adb, f"ip -4 route get {HOST} from {address}", root=True)
    if " via " in route or not re.search(r"\bdev wlan\d+\b", route):
        return "no_direct_phone_route"
    reply = phone_command(adb, f"printf 'QUIT\\r\\n' | toybox nc -4 -n -w 3 -W 3 -q 2"
                               f" -s {address} {HOST} 21", root=True, allow_failure=True)
    if any(line.strip() == "220 NuttX FTP Server" for line in reply.splitlines()):
        return "ftp_ready"
    return "no_glasses_ftp_greeting"


def mac_endpoint(interface):
    index = socket.if_nametoindex(interface)
    result = subprocess.run(["/usr/sbin/ipconfig", "getifaddr", interface], text=True,
                            capture_output=True, timeout=3)
    if result.returncode:
        return "mac_off_update_subnet"
    address = ipaddress.IPv4Address(result.stdout.strip())
    if address not in ipaddress.IPv4Network("192.168.4.0/24") or address.packed[-1] in (0, 1, 255):
        return "mac_off_update_subnet"
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as connection:
        connection.settimeout(3)
        # Darwin's IP_BOUND_IF is defined in netinet/in.h and absent in some Python builds.
        connection.setsockopt(socket.IPPROTO_IP, getattr(socket, "IP_BOUND_IF", 25), index)
        connection.bind((str(address), 0))
        try:
            connection.connect((HOST, 21))
            with connection.makefile("rb") as response:
                if response.readline(128).rstrip(b"\r\n") != b"220 NuttX FTP Server":
                    return "no_glasses_ftp_greeting"
            connection.sendall(b"QUIT\r\n")
        except OSError:
            return "no_glasses_ftp_greeting"
    return "ftp_ready"


def watch_endpoint(check, wait, record):
    previous = None
    deadline = time.monotonic() + wait
    while True:
        status = check()
        record("sample", wifi_probe=status)
        if wait and status != previous:
            print(f"Wi-Fi probe: {status}", file=sys.stderr, flush=True)
            previous = status
        if status == "ftp_ready" or time.monotonic() >= deadline:
            return status
        time.sleep(min(2, max(0, deadline - time.monotonic())))


def run_probe(args):
    directory = paths.backups_dir() / "halliday-g2-probes"
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    prefix = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ-")
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=directory, prefix=prefix,
                                     suffix=".jsonl", delete=False) as log:
        print(f"Probe log: {log.name}", file=sys.stderr, flush=True)

        def record(event, **fields):
            timestamp = datetime.now(timezone.utc).isoformat(timespec="milliseconds")
            log.write(json.dumps({"time_utc": timestamp, "event": event, **fields}) + "\n")
            log.flush()

        record("start", transport="mac" if args.mac_interface else "usb_phone", wait_seconds=args.wait)
        try:
            if args.mac_interface:
                status = watch_endpoint(lambda: mac_endpoint(args.mac_interface), args.wait, record)
                result = {"interface": args.mac_interface, "wifi_probe": status}
            else:
                from .rokid.adb import find
                adb = [find(), "-s", args.serial] if args.serial else [find(), "-d"]
                report, name, address = last_report(adb)
                record("last_device_report", **report)
                bluetooth = companion_bluetooth(adb, address)
                record("companion_bluetooth", **bluetooth)
                if bluetooth["adapter_enabled"] is False:
                    print("Phone Bluetooth is off. Enable it to reconnect the paired companion.", file=sys.stderr)
                check = last_update_check(adb)
                if check is not None:
                    record("last_update_check", **check)
                status = watch_endpoint(lambda: phone_endpoint(adb, name), args.wait, record)
                result = {"last_device_report": report, "bluetooth_at_start": bluetooth, "wifi_probe": status}
                if check is not None:
                    result["last_update_check"] = check
        except KeyboardInterrupt:
            record("interrupted")
            raise
        except (FlashError, OSError, ValueError, subprocess.TimeoutExpired) as error:
            record("error", error_type=type(error).__name__, message=str(error) if isinstance(error, FlashError)
                   else "Probe operation failed")
            raise
        record("result", **result)
        return result


def check_offer(archive, app_log, build):
    offer = None
    decoder = json.JSONDecoder()
    with app_log.open(encoding="utf-8", errors="replace") as lines:
        for line in lines:
            if '"checkCode"' not in line:
                continue
            try:
                response, _ = decoder.raw_decode(line[line.index("{"):])
                metadata = response["data"]
                if (response.get("code") == 200 and metadata["targetFirmwareVersionCode"] == build
                        and re.fullmatch(r"[a-fA-F0-9]{64}", metadata["checkCode"])):
                    offer = (int(metadata["packageSize"]), metadata["checkCode"].lower())
            except (AttributeError, KeyError, ValueError, TypeError):
                continue
    if offer is None:
        raise FlashError(f"No complete OTA offer for build {build} in the selected companion log.")
    data = archive.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    return {"build": build, "offered_bytes": offer[0], "archive_bytes": len(data), "offered_sha256": offer[1],
            "archive_sha256": digest, "matches_offer": (len(data), digest) == offer}


def bond_key_from_account(email, glasses, password=None, client=None, replace=False):
    from . import halliday_cfw as cfw
    from . import halliday_cloud as cloud
    if password is None:
        import getpass
        password = getpass.getpass(f"Halliday password for {email.strip()}: ")
    keys, source = cloud.fetch_bond_key(email, password, glasses, client)
    path = cfw.folder() / "bond-keys.json"
    before = set(json.loads(path.read_text()).values()) if path.exists() else None
    if before is not None and before != set(keys.values()) and not replace:
        raise FlashError(f"Halliday's cloud ({source}) gave a different key from the one saved in {path}, so nothing "
                         f"was saved. Glasses accept only the key they bonded with; if the saved key works, keep it. "
                         f"Add --replace to save the new key instead.")
    saved = cfw.save_bond_keys(keys)
    return {"saved": str(saved), "devices": len(keys), "source": source,
            "glasses": next(iter(keys)).rpartition("MAC:")[2],
            "matches_previous_key": None if before is None else before == set(keys.values())}


def main(argv):
    parser = argparse.ArgumentParser(prog="glassly-flash-tool --cli halliday-g2")
    sub = parser.add_subparsers(dest="mode", required=True)
    package = sub.add_parser("inspect-ota", help="Check the transfer size and checksum of a stock OTA")
    package.add_argument("archive", type=Path)
    offered = sub.add_parser("check-offer", help="Compare a ZIP with the last recorded companion offer for a build")
    offered.add_argument("archive", type=Path)
    offered.add_argument("--app-log", type=Path, required=True)
    offered.add_argument("--build", type=int, required=True)
    replay = sub.add_parser("verify-update", help="Verify the captured official build 2279 update")
    replay.add_argument("capture", type=Path)
    live = sub.add_parser("probe", help="Check the G2 update endpoint through a USB-connected Android phone")
    link = live.add_mutually_exclusive_group()
    link.add_argument("--mac-interface", metavar="IFACE", help="Check this Mac interface directly")
    link.add_argument("--serial", help="ADB serial (defaults to the single USB device)")
    live.add_argument("--wait", type=int, default=0, metavar="SECONDS")
    keys = sub.add_parser("bond-key", help="Save the companion's bond key for these glasses")
    source = keys.add_mutually_exclusive_group(required=True)
    source.add_argument("--from-phone", action="store_true", help="Read it from a rooted phone over USB")
    source.add_argument("--mmkv", type=Path, help="Read it from a copy of the app's mmkv.default")
    source.add_argument("--archive", type=Path, help="Read it from a tar of the app's data directory")
    source.add_argument("--from-account", metavar="EMAIL",
                        help="Sign in to this Halliday account and get the key from Halliday's cloud")
    keys.add_argument("--glasses", metavar="MAC_OR_NAME",
                      help="With --from-account: the glasses' classic Bluetooth MAC (bt_addr), or their Bluetooth "
                           "name such as Halliday-G2-06AE")
    keys.add_argument("--replace", action="store_true",
                      help="With --from-account: save the key even if it differs from the one already saved")
    keys.add_argument("--serial", help="ADB serial (defaults to the single USB device)")
    for mode, text in (("backup", "Read every listed partition twice over filesystem FTP and save it"),
                       ("check", "Report the startup hook state, About label and boot marker"),
                       ("hook", "Install the Glassly startup hook and About label (developer glasses only)"),
                       ("unhook", "Restore the stock sectors from a backup (developer glasses only)"),
                       ("shell", "Run NuttShell lines on hooked developer glasses"),
                       ("watchdog", "Restart hooked developer glasses after five minutes without a command"),
                       ("screenshot", "Save the last frame the glasses drew as a PNG")):
        command = sub.add_parser(mode, help=text)
        command.add_argument("name", help="Bluetooth name shown in the Halliday app, such as Halliday-G2-06AE")
        command.add_argument("--interface", default="en0", help="Mac Wi-Fi interface (default en0)")
        if mode in ("hook", "unhook"):
            command.add_argument("--backup", type=Path, required=True, help="Folder written by the backup command")
        if mode == "shell":
            command.add_argument("script", help="Lines to run; send their output to /tmp/glassly.out to get it back")
            command.add_argument("--timeout", type=int, default=30, metavar="SECONDS")
        if mode == "watchdog":
            command.add_argument("state", choices=("on", "off"))
        if mode == "screenshot":
            command.add_argument("output", type=Path, help="PNG file to write")
    args = parser.parse_args(argv)
    try:
        if args.mode == "inspect-ota":
            data = stock_package(args.archive)
            result = {"build": 2279, "bytes": len(data), "ota_crc32": f"{zlib.crc32(data):08x}"}
        elif args.mode == "check-offer":
            result = check_offer(args.archive, args.app_log, args.build)
            print(json.dumps(result, indent=2))
            return 0 if result["matches_offer"] else 2
        elif args.mode == "verify-update":
            result = verify_update(read_trace(args.capture))
        elif args.mode == "bond-key" and args.from_account:
            if not args.glasses:
                parser.error("--from-account needs --glasses with the glasses' classic Bluetooth MAC or name")
            result = bond_key_from_account(args.from_account, args.glasses, replace=args.replace)
        elif args.mode == "bond-key":
            from . import halliday_cfw as cfw
            keys = cfw.bond_keys(cfw.read_mmkv(serial=args.serial, mmkv=args.mmkv, archive=args.archive))
            result = {"saved": str(cfw.save_bond_keys(keys)), "devices": len(keys)}
        elif args.mode in ("backup", "check", "hook", "unhook", "shell", "watchdog", "screenshot"):
            from . import halliday_cfw as cfw
            if args.mode in ("hook", "unhook", "shell", "watchdog"):
                cfw.developer_only()
            work = {"backup": lambda: cfw.backup, "check": lambda: cfw.check,
                    "shell": lambda: cfw.shell(args.script, args.timeout),
                    "watchdog": lambda: cfw.watchdog(args.state == "on"),
                    "screenshot": lambda: cfw.screenshot(args.output),
                    "hook": lambda: cfw.install_hook(args.backup), "unhook": lambda: cfw.remove_hook(args.backup)}
            result = cfw.run(args.name, args.interface, work[args.mode]())
        else:
            if args.wait < 0:
                parser.error("--wait must be zero or greater")
            if args.mac_interface and sys.platform != "darwin":
                parser.error("--mac-interface requires macOS")
            result = run_probe(args)
        print(json.dumps(result, indent=2))
        return 0 if result.get("wifi_probe", "ftp_ready") == "ftp_ready" else 2
    except (FlashError, OSError, ValueError, subprocess.TimeoutExpired) as error:
        print(error, file=sys.stderr)
        return 1
