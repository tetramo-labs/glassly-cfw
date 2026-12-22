"""Exercise Glassly's Swift session against a development ring or an explicitly selected stock TM21."""
from binascii import crc_hqx
import argparse
import asyncio
from pathlib import Path
import sys
import struct
import time

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError
from bleak.uuids import normalize_uuid_str

from indicator import LOAD_PINS, PULSE_PINS, indicator_test

SERVICE, CONTROL, EVENTS = map(normalize_uuid_str, ("fe02", "0101", "010a"))
UPDATE, DATA, STATUS = map(normalize_uuid_str, ("ff12", "ff15", "ff14"))
DIAGNOSTICS = normalize_uuid_str("010b")
CLIENT = Path(__file__).resolve().parents[1] / "build/ios"


def check_services(services):
    missing = []
    for uuid, expected in (
        (SERVICE, ((CONTROL, "write"), (EVENTS, "notify"))),
        (UPDATE, ((DATA, "read"), (DATA, "write-without-response"), (STATUS, "notify"))),
    ):
        service = services.get_service(uuid)
        name = uuid[4:8].upper()
        if not service:
            missing.append(name)
            continue
        print(f"Discovered {name}", flush=True)
        for char_uuid, prop in expected:
            char = service.get_characteristic(char_uuid)
            if not char or prop not in char.properties:
                missing.append(f"{name}/{char_uuid[4:8].upper()} {prop}")
    if missing:
        raise RuntimeError("Missing " + ", ".join(missing))


def probe_request(index, routes=False):
    slot = index % 32
    if routes == "sleep" and slot == 10:
        body = bytes((0x39, 0xf1, 10))
    elif routes in ("reset", "sleep") and slot == 9:
        body = bytes((0x39, 0xf1, 9))
    elif routes and index < 4:
        body = bytes((0x39, 0xf1, 5 + index))
    elif slot < 5 or slot == 17:
        body = bytes((0x39, 0xf1, min(slot, 4)))
    else:
        body = bytes((0x39, 0xf0, index % 2))
    return bytes.fromhex('000581400000') + body + crc_hqx(body, 0xffff).to_bytes(2, "big")


def decode_probe(packet):
    if packet[6:8] not in (b"\x79\xf0", b"\x79\xf1"):
        return None
    if (len(packet) != 20 or packet[:4] != bytes.fromhex("000e2140") or
            crc_hqx(packet[6:-2], 0xffff) != int.from_bytes(packet[-2:], "big")):
        raise RuntimeError("Malformed bench reply")
    page, flags, a, b, c, d, e = struct.unpack(">BBHHHBB", packet[8:-2])
    if packet[7] == 0xf0 and page < 2:
        return (f"TK{page} flags {flags:02x} samples {a} raw {b} baseline {c} "
                f"threshold {d} peak {e}")
    if packet[7] == 0xf1:
        if page == 4:
            return (f"dock {flags & 1} red target (unmapped) {(flags >> 1) & 1} stopped {(flags >> 3) & 1} "
                    f"cell {a} mV die {b} mV age {c} ms driver {d} sample valid {e} "
                    f"charge session {(flags >> 4) & 1} flags {flags:02x}")
        if page == 10:
            return (f"touch flags {flags:02x} boot {a:04x} tick {(b << 16) | c} ms "
                    f"input enables {d:02x}{e:02x}")
        if page == 9:
            return (f"reset source touch {flags & 1} WK0 field {flags >> 4:x} cause {a:04x}{b:04x} "
                    f"hardware baseline {c} threshold {d * 256 + e}")
        if page in (7, 8):
            return f"port {'AB'[page - 7]} output routes 0-7 = {packet[10:18].hex(' ')}"
        if page in (5, 6):
            return f"port {'AB'[page - 5]} pu200k pd200k fdir drv = {a:04x} {b:04x} {c:04x} {d:02x}{e:02x}"
        if page < 4:
            fields = "level dir de fen" if page < 2 else "pu pd pu300 pd300"
            return f"port {'AB'[page % 2]} {fields} = {a:04x} {b:04x} {c:04x} {d:02x}{e:02x}"
    raise RuntimeError("Unknown bench reply")


async def exercise(client, app, duration, trace=False, probe=False):
    async def command():
        raw = await asyncio.wait_for(app.stdout.readline(), 5)
        if not raw:
            raise RuntimeError("Swift session stopped unexpectedly")
        return raw.decode().strip()

    service = client.services.get_service(SERVICE)
    control = service and service.get_characteristic(CONTROL)
    events = service and service.get_characteristic(EVENTS)
    if not control or not events or "write" not in control.properties or "notify" not in events.properties:
        raise RuntimeError("Missing Glassly FE02 characteristics")
    packets = asyncio.Queue()
    await client.start_notify(events, lambda _, data: packets.put_nowait(bytes(data)))
    await client.write_gatt_char(control, bytes.fromhex(await command()), response=True)
    ready = False
    count = 0
    started = time.monotonic()
    deadline = started + 22
    retries = []
    poll_at = polls = reports = 0
    while time.monotonic() < deadline:
        if not client.is_connected:
            raise RuntimeError("Ring disconnected")
        if not ready and retries and time.monotonic() >= retries[0][0]:
            await client.write_gatt_char(control, retries.pop(0)[1], response=True)
        wait = 1
        if ready and probe:
            if time.monotonic() >= poll_at:
                await client.write_gatt_char(control, probe_request(polls, probe if probe in ("routes", "reset", "sleep") else False), response=True)
                polls += 1
                poll_at = time.monotonic() + 0.2
            wait = poll_at - time.monotonic()
        try:
            packet = await asyncio.wait_for(packets.get(), min(wait, deadline - time.monotonic()))
        except asyncio.TimeoutError:
            continue
        if probe and (report := decode_probe(packet)):
            reports += 1
            print(f"{time.monotonic()-started:.3f} {report}", flush=True)
            continue
        if trace:
            # The authorization reply includes device identifiers.
            command_id = packet[6:8] if packet[2:4] == b"\x21\x40" else b""
            value = (packet.hex() if command_id.hex() in {"8128", "8127", "8204", "7901", "8203", "8161"}
                     else f"{command_id.hex()} ({len(packet)} bytes)")
            print(f"{time.monotonic()-started:.3f} 010A {value}", flush=True)
        app.stdin.write(packet.hex().encode() + b"\n")
        await app.stdin.drain()
        while (action := await command()) != ".":
            if action.startswith("rejected "):
                raise RuntimeError(action)
            if action.startswith("verify "):
                touch = bytes.fromhex(action.split()[1])
                retries = [(time.monotonic() + delay, touch) for delay in (3, 9, 15)]
                continue
            if action.startswith(("battery ", "gesture ")) or action == "ready":
                print("Touch mode confirmed. Waiting for 8161 gestures…" if action == "ready" else action, flush=True)
                if action == "ready" and not ready:
                    ready = True
                    deadline = time.monotonic() + duration
                if action.startswith("gesture "):
                    count += 1
            else:
                await client.write_gatt_char(control, bytes.fromhex(action), response=True)
    if not ready:
        raise RuntimeError("No verified touch-ready reply from the ring")
    if probe:
        if not reports:
            raise RuntimeError("No bench replies from the ring")
        print(f"Received {reports} bench replies and decoded {count} gestures")
        return
    if not count:
        raise RuntimeError(f"Touch mode confirmed but no 8161 gestures decoded in {duration} seconds.")
    print(f"{count} gesture events in {duration} seconds")


async def stock_session(args):
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from glassly_flasher.devices import aizo
    from glassly_flasher.devices.base import Reporter, FlashError

    def target(device):
        return device.address.lower() == args.address.lower()

    # macOS may claim the HID connection during the scan, ending advertisements.
    for _ in range(5):
        device = next((d for d in await aizo.connected_rings() if target(d)), None)
        if device:
            break
        device = await BleakScanner.find_device_by_filter(
            lambda d, ad: target(d) and ad.local_name == "TM21", timeout=7)
        if device:
            break
    if not device:
        raise RuntimeError("Selected stock TM21 not found. Wake the ring near this computer.")
    async with BleakClient(device, services=[SERVICE], timeout=20, pair=False) as client:
        try:
            info = await asyncio.wait_for(aizo.inspect_ring(client, Reporter()), 10)
        except FlashError as exc:
            raise RuntimeError(str(exc)) from exc
        await client.stop_notify(EVENTS)
        print(f"Stock {info['brand']} {info['model']} {info['firmware']}, MTU {client.mtu_size}", flush=True)
        await session(client, args)


async def bench_session(client, app, read_registers=False, indicator=None, boot=None):
    """Open a bench session without starting touch or a health measurement."""
    packets = asyncio.Queue()

    async def exchange(request, prefix, length):
        await client.write_gatt_char(CONTROL, request, response=True)
        packet = await asyncio.wait_for(packets.get(), 5)
        if (len(packet) != length + 8 or packet[:4] != bytes([0, length + 2, 0x21, 0x40])
                or not packet[6:-2].startswith(prefix)
                or crc_hqx(packet[6:-2], 0xffff) != int.from_bytes(packet[-2:], 'big')):
            raise RuntimeError("Unexpected bench response")
        return packet

    await client.start_notify(EVENTS, lambda _, data: packets.put_nowait(bytes(data)))
    hello = bytes.fromhex((await asyncio.wait_for(app.stdout.readline(), 5)).decode())
    if len(hello) != 76 or hello[6:9] != bytes.fromhex("303001"):
        raise RuntimeError("Missing opening frame")
    await exchange(hello, bytes.fromhex("707001"), 3)
    async def request(body, length):
        packet = bytes.fromhex("000581400000") + body + crc_hqx(body, 0xffff).to_bytes(2, "big")
        return await exchange(packet, b"\x79" + body[1:], length)

    if indicator:
        return await indicator_test(request, indicator, boot)

    power = await request(bytes.fromhex("39f104"), 12)
    print(decode_probe(power), flush=True)
    if not power[9] & 4:
        raise RuntimeError("Optical test requires a fresh valid reading")
    if read_registers:
        if int.from_bytes(power[10:12], "big") < 3650:
            raise RuntimeError("Low battery for sensor test")
        pages = ((0, 1), (3, 1), (7, 4), (16, 8), (24, 8), (32, 1))
        if read_registers == "map":
            pages += ((0x0b, 5), (0x21, 8), (0x29, 8), (0x31, 8), (0x39, 2))
            pages += tuple((reg, 8) for reg in range(0x40, 0x80, 8))
        readings = []
        for index in range(3):
            if index:
                await asyncio.sleep(0.6)
            current = {}
            for page, (reg, size) in enumerate(pages):
                response = await request(bytes([0x39, 0xf3, page]), 12)
                if response[9]:
                    raise RuntimeError(f"Optical page {page} refused or failed with status {response[9]}")
                if any(response[10 + size:-2]):
                    raise RuntimeError("Unexpected sensor reply padding")
                data = response[10:10 + size]
                if read_registers == "map" and reg == 0 and data != b"\x25":
                    raise RuntimeError("Expected optical ID 0x25")
                current[reg] = data
                print(f"Sample {index+1} reg {reg:02x} = {data.hex(' ')}", flush=True)
            if current[0] in (b'\0', b'\xff') or (readings and current[0] != readings[0][0]):
                raise RuntimeError("Missing or inconsistent optical ID")
            readings.append(current)
            after = await request(bytes.fromhex("39f104"), 12)
            if (after[9] & 5) != (power[9] & 5):
                raise RuntimeError("Dock or power state changed during the recording")
        print(decode_probe(after), flush=True)
        return readings
    if not power[9] & 1:
        raise RuntimeError("Address test requires dock power")
    reply = await request(bytes.fromhex("39f233"), 4)
    result = reply[9]
    names = {1: "power unavailable", 2: "touch busy", 3: "pins busy",
             4: "floating input", 5: "line fault", 6: "no ACK",
             7: "ACK with PA6 clock", 8: "ACK with PA7 clock"}
    if result not in names:
        raise RuntimeError("Unknown address test result")
    print("0x33", names[result])
    return result


async def session(client, args):
    app = await asyncio.create_subprocess_exec(
        str(CLIENT), "--live", stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
    try:
        read = getattr(args, "optical_read", False)
        indicator = getattr(args, "indicator", None)
        if indicator or read or getattr(args, "optical_address", False):
            return await bench_session(client, app, read, indicator, getattr(args, "boot", None))
        await exercise(client, app, args.seconds, args.trace, getattr(args, "probe", False))
    finally:
        app.stdin.close()
        await app.wait()


async def read_status(client):
    service = client.services.get_service(SERVICE)
    char = service and service.get_characteristic(DIAGNOSTICS)
    if not char or "read" not in char.properties:
        raise RuntimeError("No readable FE02/010B status characteristic. Requires 1.1.2 or later.")
    data = await asyncio.wait_for(client.read_gatt_char(char), 5)
    if len(data) != 12 or data[0] != 1:
        raise RuntimeError("Unknown TM21 status format")
    _, stage, error, flags, mv, boot, ticks = struct.unpack(">BBBBHHI", data)
    stages = ("idle", "opening queued", "building reply", "sending", "retry pending", "sent")
    if stage >= len(stages) or flags not in (0, 2, 3):
        raise RuntimeError("Invalid TM21 status fields")
    power = (f"{mv} mV, charger flag {flags & 1}" if flags & 2 and mv
             else "voltage unavailable")
    return f"{power}, boot {boot:04x}, tick {ticks}, last TX {stages[stage]}, SDK result {error}"


async def run(args):
    if not args.services_only and not args.status_only and not CLIENT.is_file():
        raise RuntimeError("Run tests/run.py first to build the Swift session")
    if args.indicator and (not args.address or args.boot is None):
        raise RuntimeError("Indicator tests require --address and --boot from the verified bench ring")
    if (args.optical_address or args.optical_read) and not args.address:
        raise RuntimeError("The bench address test requires --address")
    if args.stock_gestures:
        if not args.address or args.services_only:
            raise RuntimeError("Stock gesture setup requires --address and cannot use --services-only.")
        return await stock_session(args)
    found = await BleakScanner.discover(timeout=8, return_adv=True)
    rings = [device for device, ad in found.values()
             if ad.local_name == "Glassly TM21" and SERVICE in ad.service_uuids
             and (not args.address or args.address.lower() == device.address.lower())]
    if len(rings) != 1:
        raise RuntimeError(f"Found {len(rings)} matching development rings. Specify one with --address.")
    print(f"Glassly TM21 advertised FE02 at {rings[0].address}. Connecting…", flush=True)
    async with BleakClient(rings[0], timeout=20) as client:
        if args.indicator:
            check_services(client.services)
            status = await client.read_gatt_char(DIAGNOSTICS)
            if len(status) != 12 or status[0] != 1 or int.from_bytes(status[6:8], 'big') != args.boot:
                raise RuntimeError("Unexpected 010B boot tag")
        if args.status_only:
            print(await read_status(client))
            return
        if args.services_only:
            check_services(client.services)
            return
        print(f"Connected to Glassly TM21, MTU {client.mtu_size}", flush=True)
        await session(client, args)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--address", help="BLE address or macOS peripheral identifier")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--probe-sleep", action="store_const", const="sleep", dest="probe",
                      help="Include boot, clock and interrupt status on 1.2.3 and later")
    mode.add_argument("--probe-reset", action="store_const", const="reset", dest="probe",
                      help="Include hardware threshold and reset reason on development 1.1.5+")
    parser.add_argument("--boot", type=lambda value: int(value, 16), help="Expected 010B boot tag in hex")
    mode.add_argument("--optical-light", dest="indicator", choices=("check", "off", "pulse", "blink", "slot0"),
                      help="Check IDs, stop or request one or three slot 1 pulses, or a slot 0 pulse on 1.3.1")
    mode.add_argument("--load-on-lift", dest="indicator", action="store_const", const="lift",
                      help="On 1.2.9, wait for dock removal, qualify both inputs and pulse PA2 twice then PB4 three times")
    mode.add_argument("--load-trace", dest="indicator", action="store_const", const="trace",
                      help="Measure PA2 and PB4 twice on 1.2.8 (dock) or 1.2.9 (dock or battery)")
    mode.add_argument("--load-pulse", dest="indicator", nargs="+", choices=LOAD_PINS,
                      help="Request timed 10k pulls after the 1.2.8 or 1.2.9 trace")
    mode.add_argument("--line-voltage", dest="indicator", action="store_const", const="voltage",
                      help="Sample four fixed inputs on a stopped 1.2.7 development ring")
    mode.add_argument("--weak-survey", dest="indicator", action="store_const", const="survey",
                      help="Qualify eight input pulls twice on 1.2.7, once per boot")
    mode.add_argument("--weak-pulse", dest="indicator", nargs="+", choices=PULSE_PINS,
                      help="Pulse qualified 1.2.7 inputs, one at a time")
    mode.add_argument("--optical-map", dest="optical_read", action="store_const", const="map",
                      help="Read extra fixed pages on 1.2.1, 1.2.2, 1.2.7, 1.2.8 and 1.2.9 after verifying optical ID 0x25")
    mode.add_argument("--optical-read", action="store_true",
                      help="Read fixed sensor pages on the 1.2.0 bench build with touch disabled")
    mode.add_argument("--optical-address", action="store_true",
                      help="On the 1.1.9 bench build only, pulse PA6/PA7 once to test address 0x33")
    mode.add_argument("--probe-routes", action="store_const", const="routes", dest="probe",
                      help="Include weak pulls and peripheral routing on development 1.1.4+")
    mode.add_argument("--probe", action="store_true",
                      help="Poll touch, port and charger readings after setup on development 1.1.3+")
    mode.add_argument("--status-only", action="store_true",
                      help="Read FE02/010B power and transmission status without starting a session")
    mode.add_argument("--stock-gestures", action="store_true",
                        help="Run Glassly setup on a stock TM21. May bind the ring and change touch mode.")
    parser.add_argument("--trace", action="store_true", help="Trace 010A notification timing and touch replies")
    mode.add_argument("--services-only", action="store_true",
                        help="Check FE02 and FF12 without subscribing or writing, then disconnect")
    parser.add_argument("--seconds", type=int, default=60)
    try:
        asyncio.run(run(parser.parse_args()))
    except asyncio.TimeoutError:
        parser.exit(1, "Live test timed out before completion.\n")
    except (BleakError, RuntimeError) as exc:
        parser.exit(1, f"Live test failed. {str(exc) or type(exc).__name__}\n")
