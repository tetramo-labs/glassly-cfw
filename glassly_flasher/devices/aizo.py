import asyncio
from binascii import crc_hqx
import json
import sys

from . import tm21_session
from .base import FlashError, Installed


SERVICE = '0000fe02-0000-1000-8000-00805f9b34fb'
CONTROL = '00000101-0000-1000-8000-00805f9b34fb'
EVENTS = '0000010a-0000-1000-8000-00805f9b34fb'
INFO = bytes.fromhex('0005 8140 0000 383803 1cc7')


def candidate(device, advertisement):
    return (advertisement.local_name or device.name or '').strip() == 'TM21'


async def connected_rings():
    # external(macOS): a HID connection can outlive the ring's last advertisement.
    if sys.platform != 'darwin':
        return []
    from CoreBluetooth import CBUUID
    from bleak.backends.corebluetooth.CentralManagerDelegate import CentralManagerDelegate
    from bleak.backends.device import BLEDevice

    manager = CentralManagerDelegate()
    await asyncio.wait_for(manager.wait_until_ready(), 5)
    services = [CBUUID.UUIDWithString_('FE02')]
    devices = manager.central_manager.retrieveConnectedPeripheralsWithServices_(services)
    return [BLEDevice(str(p.identifier().UUIDString()), 'TM21', (p, manager)) for p in devices
            if (p.name() or '').strip() == 'TM21']


def identity(body):
    try:
        fields = body[18:].rstrip(b'\0').decode('ascii').split(';')
        platform, version, hardware, model, brand = (fields[i] for i in (1, 3, 4, 5, 9))
    except (IndexError, UnicodeDecodeError) as exc:
        raise FlashError(f'Invalid TM21 identity reply ({len(body)} bytes).') from exc
    if (platform, model, brand) != ('AB2026', 'H25_017', 'AIZO') or not version or not hardware:
        raise FlashError(f'Unexpected ring. Saw {brand!r} {model!r}, platform {platform!r}, '
                         f'hardware {hardware!r}, firmware {version!r}.')
    return dict(platform=platform, model=model, firmware=version, hardware=hardware, brand=brand)


def installed(info):
    version = info['firmware']
    if version.startswith('1.'):
        return Installed('glassly-cfw', revision=int(version.replace('.', '')))
    return Installed('stock', version)


class Replies:
    def __init__(self):
        self.buffer = bytearray()

    def feed(self, chunk):
        self.buffer.extend(chunk)
        while len(self.buffer) >= 6:
            size = int.from_bytes(self.buffer[:2], 'big')
            if not 4 <= size <= 1024 or self.buffer[2:4] != b'\x21\x40':
                del self.buffer[0]
                continue
            if len(self.buffer) < size + 6:
                break
            body = bytes(self.buffer[6:size+4])
            check = int.from_bytes(self.buffer[size+4:size+6], 'big')
            del self.buffer[:size+6]
            if body.startswith(b'\x78\x78\x03'):
                if crc_hqx(body, 0xffff) != check:
                    raise FlashError('TM21 identity checksum failed. Try again with the ring nearby.')
                return identity(body)


async def inspect_ring(client, reporter):
    service = client.services.get_service(SERVICE)
    tx = service and service.get_characteristic(CONTROL)
    rx = service and service.get_characteristic(EVENTS)
    if not tx or not rx or 'write' not in tx.properties or 'notify' not in rx.properties:
        raise FlashError('Expected FE02 with 0101 write and 010A notify on the TM21.')
    chunks = asyncio.Queue()
    replies = Replies()
    await client.start_notify(rx, lambda _, data: chunks.put_nowait(bytes(data)))
    reporter.check_cancel()
    await client.write_gatt_char(tx, INFO, response=True)
    while True:
        reporter.check_cancel()
        try:
            info = replies.feed(await asyncio.wait_for(chunks.get(), 0.25))
        except asyncio.TimeoutError:
            continue
        if info:
            return info


async def capture(reporter):
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError

    reporter.status('Looking for an Aizo TM21…')
    try:
        scan = asyncio.create_task(BleakScanner.discover(timeout=5, return_adv=True))
        try:
            for _ in range(180):
                if (await asyncio.wait([scan], timeout=0.25))[0]:
                    break
                reporter.check_cancel()
            else:
                raise FlashError('Bluetooth scan timed out. Check Bluetooth access for Glassly Flash Tool.')
            seen = scan.result()
        finally:
            scan.cancel()
        rings = {d.address: d for d in await connected_rings()}
        for address, (device, ad) in seen.items():
            if candidate(device, ad):
                rings[address] = device
            else:
                rings.pop(address, None)
        reporter.check_cancel()
        if len(rings) != 1:
            raise FlashError(f'Found {len(rings)} TM21 rings. Keep one awake nearby and disconnect it from your phone.')
        device = next(iter(rings.values()))
        reporter.status('Reading TM21 model and firmware…')
        async with BleakClient(device, timeout=12) as client:
            info = await asyncio.wait_for(inspect_ring(client, reporter), 8)
    except asyncio.TimeoutError as exc:
        raise FlashError('The TM21 did not answer the identity query. No pairing or firmware change was attempted.') from exc
    except (BleakError, OSError) as exc:
        raise FlashError(f'Could not read the TM21 over Bluetooth. {exc}') from exc
    return dict(mode='backup', address=device.address, device=info, flash_modified=False,
                firmware_image_saved=False)


def run(mode, output, reporter):
    folder = tm21_session()
    if folder and mode in ('test', 'install'):
        from . import aizo_update
        return aizo_update.run(mode, output, reporter, folder)
    if mode != 'backup':
        raise FlashError('Aizo TM21 supports identity capture only. The development build is not available for desktop installation.')
    reporter.check_cancel()
    summary = asyncio.run(capture(reporter))
    reporter.check_cancel()
    (output / 'identity.json').write_text(json.dumps(summary, indent=2) + '\n')
    info = summary['device']
    reporter.installed(installed(info))
    reporter.log(f"Recorded {info['model']} {info['platform']} hardware {info['hardware']}, "
                 f"firmware {info['firmware']}. Identity only. No flash image was saved.")
    return summary
