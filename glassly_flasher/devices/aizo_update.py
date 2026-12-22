import asyncio
from binascii import crc_hqx
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import struct

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError
from bleak.uuids import normalize_uuid_str

from .. import paths
from .aizo import CONTROL, EVENTS, SERVICE
from .base import FlashError


UPDATE, DATA, STATUS, BOOT = map(normalize_uuid_str, ('ff12', 'ff15', 'ff14', '010b'))
BLOCK = 512


@dataclass(frozen=True)
class Build:
    version: str
    ff14: bytes
    sha256: str
    blocks: int

    @property
    def package(self):
        return f'tm21-{self.version}-installed-package.fot'

    def load(self):
        revision = self.version.replace('.', '')
        image = paths.firmware(f'aizo-tm21/aizo-tm21-glassly-cfw-{revision}.fot')
        digest = hashlib.sha256(image).hexdigest()
        if digest != self.sha256 or len(image) != self.blocks * BLOCK:
            raise FlashError(f'Unexpected TM21 {self.version} package of {len(image)} bytes, SHA-256 {digest}.')
        return image

    def matches(self, record):
        return (isinstance(record, dict) and record.get('sha256') == self.sha256
                and record.get('version') == self.ff14.hex() and type(record.get('boot')) is int
                and 0 <= record['boot'] <= 65535)


V131 = Build('1.3.1', bytes.fromhex('9200010210130302000004020000'),
             '42a6185d2d44ce311ae76f34854a7f82bc890fb4e4ccc0f7dc50ef3a755df338', 169)
V132 = Build('1.3.2', bytes.fromhex('9200010220130302000004020000'),
             '21b21db9792043c2ed21dbce4c67092052f358df4a7f1cb3b6f7731e10e55508', 162)
V133 = Build('1.3.3', bytes.fromhex('9200010230130302000004020000'),
             '185ee3833453c127e6fef4e658727af73d9b0890bf8c82611dcdfeffe66c2b9c', 162)


def restarted(boot, uptime, previous_boot, previous_uptime):
    return boot != previous_boot or (
        type(uptime) is int and type(previous_uptime) is int and 0 <= uptime < previous_uptime <= 0xffffffff
    )


def session(folder):
    record = json.loads((folder / 'device.json').read_text())
    if V131.matches(record):
        source, target = V131, V132
        log = (folder / 'tm21-1.3.1-transfer.log').read_text()
        peers = re.findall(rf'^\S+ (\S+) verified [^\n]+ Target 1\.3\.1 {source.sha256}$', log, re.M)
        if len(peers) != 1 or peers[0] not in record.values() or 'Block 169 90aaff' not in log:
            raise FlashError('Expected a completed TM21 1.3.1 installation and matching peripheral record.')
        address = peers[0]
    elif V132.matches(record):
        source, target = V132, V133
        address = record.get('address')
        before = json.loads((folder / 'before.json').read_text())
        log = (folder / 'operation.log').read_text()
        if (not isinstance(address, str) or not address or not V131.matches(before)
                or before.get('address') != address
                or not restarted(record['boot'], record.get('uptime'), before['boot'], before.get('uptime'))
                or 'Confirmed all 162 blocks with final status 90a3ff.' not in log.splitlines()):
            raise FlashError('Expected a completed TM21 1.3.2 desktop update on this peripheral.')
    else:
        raise FlashError('Expected a TM21 1.3.1 or 1.3.2 installation receipt.')
    original = source.load()
    if (folder / source.package).read_bytes() != original:
        raise FlashError(f'The TM21 session does not contain the verified {source.version} package.')
    return address, record['boot'], source, target, original


def packets(image, limit):
    if not 20 <= limit <= 244 or not image or len(image) % BLOCK:
        raise FlashError(f'Invalid TM21 packet limit {limit} or image size {len(image)}.')
    sequence = 2
    for offset in range(0, len(image), BLOCK):
        data = image[offset:offset + BLOCK]
        batch = []
        while data:
            header = struct.pack('<BBII', 0xa0, sequence, offset, BLOCK) if not batch else bytes((0x20, sequence))
            size = limit - len(header)
            batch.append(header + data[:size])
            data = data[size:]
            sequence = (sequence + 1) % 256
        yield batch


def frame(body):
    return struct.pack('>HHH', len(body) + 2, 0x8140, 0) + body + struct.pack('>H', crc_hqx(body, 0xffff))


def characteristic(client, service_id, uuid, handle, *properties):
    service = client.services.get_service(service_id)
    item = service and service.get_characteristic(uuid)
    if not item or item.handle != handle or not set(properties).issubset(item.properties):
        raise FlashError(f'Expected TM21 {service_id[4:8]}/{uuid[4:8]} handle {handle} with {properties}.')
    return item


class Link:
    def __init__(self, client):
        self.client = client
        self.data = characteristic(client, UPDATE, DATA, 2, 'read', 'write-without-response')
        self.status = characteristic(client, UPDATE, STATUS, 4, 'notify')
        self.control = characteristic(client, SERVICE, CONTROL, 8, 'write')
        self.events = characteristic(client, SERVICE, EVENTS, 10, 'notify')
        self.boot = characteristic(client, SERVICE, BOOT, 13, 'read')
        self.replies = asyncio.Queue()
        self.acks = asyncio.Queue()
        self.token = None

    async def request(self, body, prefix, size):
        await self.client.write_gatt_char(self.control, frame(body), response=True)
        reply = await asyncio.wait_for(self.replies.get(), 6)
        if (len(reply) != 8 + size or reply[:4] != struct.pack('>HH', size + 2, 0x2140)
                or crc_hqx(reply[6:-2], 0xffff) != int.from_bytes(reply[-2:], 'big')
                or not reply[6:-2].startswith(prefix)):
            raise FlashError(f'Invalid FE02 reply {reply.hex()} for {body[:3].hex()}.')
        token = int.from_bytes(reply[4:6], 'big')
        if self.token is not None and token != (self.token + 1) % 65536:
            raise FlashError(f'Unexpected FE02 token {token} after {self.token}.')
        self.token = token
        return reply[6+len(prefix):-2]

    async def read_page(self, code, page):
        return await self.request(bytes((0x39, code, page)), bytes((0x79, code, page)), 12)

    async def touch(self, tag, source):
        touch = await self.read_page(0xf1, 10)
        busy = touch[0] != 0x80 if source == V132 else touch[0] & 7
        if busy or int.from_bytes(touch[1:3], 'big') != tag:
            raise FlashError(f'TM21 touch is busy or boot changed. Saw {touch.hex()}.')

    async def power(self, source):
        raw = await self.read_page(0xf1, 4)
        flags, cell, die, age, driver, valid = struct.unpack('>BHHHBB', raw)
        idle = driver == 1 and (flags == 0x1d or (source != V132 and flags == 0x0d))
        charging = flags == 0x17 and driver in (3, 4, 5)
        if not ((idle or (source is None and charging)) and 3800 <= cell < 4000
                and 834 <= die <= 902 and age <= 1500 and valid == 1):
            raise FlashError(f'Check the powered dock and battery. Saw {cell} mV, flags {flags:02x}, '
                             f'driver {driver}, die {die} mV, sample age {age} ms, valid {valid}.')
        return flags, cell

    async def check(self, boot, build, previous_uptime=None):
        raw = await self.client.read_gatt_char(self.boot)
        tag = int.from_bytes(raw[6:8], 'big')
        uptime = int.from_bytes(raw[8:12], 'big')
        post = previous_uptime is not None
        expected_boot = restarted(tag, uptime, boot, previous_uptime) if post else tag == boot
        if len(raw) != 12 or raw[0] != 1 or not expected_boot:
            raise FlashError(f'Unexpected TM21 boot record {raw.hex()} for previous boot {boot:04x}.')
        if await self.client.read_gatt_char(self.data) != b'FOTA\0':
            raise FlashError('Missing FF15 FOTA marker.')
        await self.client.start_notify(self.events, lambda _, data: self.replies.put_nowait(bytes(data)))
        await self.request(b'00\x01' + bytes(65), b'pp\x01', 3)
        source = None if post else build
        await self.touch(tag, source)
        flags, cell = await self.power(source)
        if source == V131:
            state = await self.read_page(0xf8, 0)
            if state[:6] != bytes.fromhex('002530010100') or state[7:] != bytes(2):
                raise FlashError(f'Expected stopped optical controller 25/30. Saw {state.hex()}.')
            for page in (0, 2, 11, 12, 13):
                data = await self.read_page(0xf3, page)
                if data != (b'\x00\x25' + bytes(7) if page == 0 else bytes(9)):
                    raise FlashError(f'Unexpected TM21 optical page {page} = {data.hex()}.')
        if not post:
            cells = [cell]
            for _ in range(11):
                await asyncio.sleep(0.5)
                current, mv = await self.power(source)
                cells.append(mv)
                if current != flags or max(cells) - min(cells) > 35:
                    raise FlashError(f'Unstable TM21 dock power {current:02x}, {min(cells)}–{max(cells)} mV.')
        await self.client.start_notify(self.status, lambda _, data: self.acks.put_nowait(bytes(data)))
        await self.send(bytes.fromhex('ccaa55ee1219e4'))
        await asyncio.sleep(0.25)
        await self.send(bytes.fromhex('9200010003000400'))
        version = await asyncio.wait_for(self.acks.get(), 6)
        if version != build.ff14:
            raise FlashError(f'Unexpected FF14 version {version.hex()}.')
        return tag, uptime, flags, cell

    async def send(self, data):
        if not self.client.is_connected or not self.acks.empty():
            raise FlashError('TM21 link lost or unexpected FF14 reply. Check the session log.')
        await asyncio.wait_for(self.client.write_gatt_char(self.data, data, response=False), 6)

    async def transfer(self, target, image, reporter):
        prefix = hashlib.md5(image, usedforsecurity=False).digest()[:4]
        request = bytes.fromhex('910102') + target.ff14[4:6] + prefix
        await self.send(request)
        reply = await asyncio.wait_for(self.acks.get(), 10)
        if len(reply) != 14 or reply[:3] != request[:3]:
            raise FlashError(f'Invalid FF14 negotiation {reply.hex()}.')
        offset, size, cap, accepted = struct.unpack_from('<IIHB', reply, 3)
        if offset or size != BLOCK or not 20 <= cap <= 522 or accepted != 1:
            raise FlashError(f'Unexpected FF14 transfer offset, limits or refusal {reply.hex()}.')
        limit = min(cap, self.data.max_write_without_response_size, 244)
        blocks = len(image) // BLOCK
        reporter.log(f'FF14 negotiation {reply.hex()}, packet limit {limit} bytes.')
        reporter.status(f'Writing {blocks} blocks to the TM21. Keep the ring on its powered dock.')
        for index, batch in enumerate(packets(image, limit), 1):
            for packet in batch:
                await self.send(packet)
                await asyncio.sleep(0.015)
            ack = await asyncio.wait_for(self.acks.get(), 18)
            if ack != bytes((0x90, (index + 1) % 256, 255 if index == blocks else 0)):
                raise FlashError(f'TM21 block {index} returned {ack.hex()}. Transfer stopped.')
            reporter.log(f'Block {index} {ack.hex()}')
            reporter.progress(index, blocks)
        reporter.log(f'Confirmed all {blocks} blocks with final status {ack.hex()}.')


async def find(address):
    def matches(device, ad):
        return (device.address == address and ad.local_name == 'Glassly TM21' and
                SERVICE in ad.service_uuids and ad.rssi >= -83)

    device = await BleakScanner.find_device_by_filter(matches, timeout=60)
    if not device:
        raise FlashError('The TM21 from the saved session was not found. Keep it near the computer.')
    return BleakClient(device, timeout=60, services=[SERVICE, UPDATE])


async def update(folder, output, reporter, install):
    address, boot, source, target, original = session(folder)
    if install:
        lock = folder / f'update-{target.version}.lock'
        if lock.exists():
            raise FlashError(f'An update was already attempted. Inspect the log in {lock.read_text()}.')
        image = target.load()
    reporter.check_cancel()
    reporter.status(f'Checking the saved TM21, boot, dock and installed version {source.version}…')
    async with await find(address) as client:
        if client.address != address:
            raise FlashError(f'Unexpected TM21 peripheral {client.address}.')
        link = Link(client)
        _, uptime, flags, cell = await asyncio.wait_for(link.check(boot, source), 45)
        reporter.log(f'Confirmed {source.version}, boot {boot:04x}, dock {flags:02x}, {cell} mV.')
        result = dict(address=address, boot=boot, uptime=uptime, version=source.ff14.hex(), sha256=source.sha256)
        reporter.check_cancel()
        if not install:
            return dict(mode='test', flash_modified=False, **result)
        with (output / source.package).open('xb') as f:
            f.write(original)
        if (output / source.package).read_bytes() != original:
            raise FlashError(f'Could not verify the saved {source.version} package.')
        (output / 'before.json').write_text(json.dumps(result, indent=2) + '\n')
        reporter.status(f'Saved the installed {source.version} package. Starting the {target.version} update…')
        if source == V132:
            await link.touch(boot, source)
        await link.power(source)
        reporter.check_cancel()
        with lock.open('x') as f:
            f.write(str(output))
        await link.transfer(target, image, reporter)
        await asyncio.sleep(7)
    reporter.status(f'Checking {target.version} on the same TM21 after reboot…')
    async with await find(address) as client:
        if client.address != address:
            raise FlashError(f'Unexpected peripheral after reboot {client.address}.')
        tag, new_uptime, flags, cell = await asyncio.wait_for(Link(client).check(boot, target, uptime), 30)
    reporter.log(f'Confirmed {target.version}, boot {tag:04x}, dock {flags:02x}, {cell} mV.')
    receipt = dict(address=address, boot=tag, uptime=new_uptime, version=target.ff14.hex(), sha256=target.sha256)
    (output / 'device.json').write_text(json.dumps(receipt, indent=2) + '\n')
    (output / target.package).write_bytes(image)
    return dict(mode='install', flash_modified=True, **receipt)


def run(mode, output, reporter, folder):
    try:
        return asyncio.run(update(Path(folder), output, reporter, mode == 'install'))
    except (BleakError, OSError, ValueError) as exc:
        raise FlashError(f'TM21 {mode} failed ({type(exc).__name__}). {exc} Keep the session folder.') from exc
