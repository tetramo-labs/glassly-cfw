"""Exercise Glassly's Swift session against a development ring or an explicitly selected stock TM21."""
import argparse
import asyncio
from pathlib import Path
import sys
import time

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError
from bleak.uuids import normalize_uuid_str

SERVICE, CONTROL, EVENTS = map(normalize_uuid_str, ("fe02", "0101", "010a"))
UPDATE, DATA, STATUS = map(normalize_uuid_str, ("ff12", "ff15", "ff14"))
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


async def exercise(client, app, duration, trace=False):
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
    while time.monotonic() < deadline:
        if not client.is_connected:
            raise RuntimeError("Ring disconnected")
        if not ready and retries and time.monotonic() >= retries[0][0]:
            await client.write_gatt_char(control, retries.pop(0)[1], response=True)
        try:
            packet = await asyncio.wait_for(packets.get(), min(1, deadline - time.monotonic()))
        except asyncio.TimeoutError:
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


async def session(client, args):
    app = await asyncio.create_subprocess_exec(
        str(CLIENT), "--live", stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
    try:
        await exercise(client, app, args.seconds, args.trace)
    finally:
        app.stdin.close()
        await app.wait()


async def run(args):
    if not args.services_only and not CLIENT.is_file():
        raise RuntimeError("Run tests/run.py first to build the Swift session")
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
        if args.services_only:
            check_services(client.services)
            return
        print(f"Connected to Glassly TM21, MTU {client.mtu_size}", flush=True)
        await session(client, args)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--address", help="BLE address or macOS peripheral identifier")
    parser.add_argument("--stock-gestures", action="store_true",
                        help="Run Glassly setup on a stock TM21. May bind the ring and change touch mode.")
    parser.add_argument("--trace", action="store_true", help="Trace 010A notification timing and touch replies")
    parser.add_argument("--services-only", action="store_true",
                        help="Check FE02 and FF12 without subscribing or writing, then disconnect")
    parser.add_argument("--seconds", type=int, default=60)
    try:
        asyncio.run(run(parser.parse_args()))
    except asyncio.TimeoutError:
        parser.exit(1, "Live test timed out before completion.\n")
    except (BleakError, RuntimeError) as exc:
        parser.exit(1, f"Live test failed. {str(exc) or type(exc).__name__}\n")
