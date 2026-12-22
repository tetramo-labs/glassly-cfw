from binascii import crc_hqx
import json
from pathlib import Path
import struct
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from glassly_flasher import paths
from glassly_flasher.devices import aizo, aizo_update as ota, tm21_session
from glassly_flasher.devices.base import FlashError


class Ring:
    def __init__(self, boot, version):
        self.address = 'paired-ring'
        self.is_connected = True
        self.boot = boot
        self.uptime = 0
        self.version = version
        self.token = 65534
        self.services = Mock()
        self.services.get_service.return_value.get_characteristic.side_effect = {
            uuid: SimpleNamespace(uuid=uuid, handle=handle, properties=props, max_write_without_response_size=182)
            for uuid, handle, props in [
                (ota.DATA, 2, ['read', 'write-without-response']), (ota.STATUS, 4, ['notify']),
                (ota.CONTROL, 8, ['write']), (ota.EVENTS, 10, ['notify']), (ota.BOOT, 13, ['read'])]
        }.get
        self.listeners = {}
        self.pages = {
            b'\xf1\x04': struct.pack('>BHHHBB', 29, 3900, 875, 91, 1, 1),
            b'\xf1\x0a': b'\x80' + boot.to_bytes(2, 'big') + bytes(6),
            b'\xf8\x00': bytes.fromhex('002530010100030000'),
            b'\xf3\x00': b'\x00\x25' + bytes(7),
        }
        self.reads = []
        self.updates = []
        self.written = bytearray()
        self.start = 0
        self.done = 255

    async def __aenter__(self):
        return self

    async def __aexit__(self, *args):
        self.is_connected = False

    async def read_gatt_char(self, item):
        if item.uuid == ota.BOOT:
            return b'\x01' + bytes(5) + self.boot.to_bytes(2, 'big') + self.uptime.to_bytes(4, 'big')
        return b'FOTA\0'

    async def start_notify(self, item, callback):
        self.listeners[item.uuid] = callback

    async def write_gatt_char(self, item, data, response):
        if item.uuid == ota.CONTROL:
            assert response
            if data[6:9] == b'00\x01':
                assert len(data) == 76
                body = b'pp\x01'
            else:
                assert data[6] == 0x39 and len(data) == 11
                self.reads.append(data[7:9])
                body = b'\x79' + data[7:9] + self.pages.get(data[7:9], bytes(9))
            self.token = (self.token + 1) % 65536
            header = struct.pack('>HHH', len(body) + 2, 0x2140, self.token)
            self.listeners[ota.EVENTS](None, header + body + struct.pack('>H', crc_hqx(body, 65535)))
            return
        assert item.uuid == ota.DATA and not response
        self.updates.append(data)
        if data[0] == 0x92:
            self.listeners[ota.STATUS](None, self.version)
        elif data[0] == 0x91:
            self.on_start()
            self.listeners[ota.STATUS](None, struct.pack('<BBBIIHB', 0x91, 1, 2, self.start, 512, 244, 1))
        elif data[0] in (0xa0, 0x20):
            self.written.extend(data[10 if data[0] == 0xa0 else 2:])
            size = len(self.written)
            if size % 512 == 0:
                ack = bytes((0x90, (size // 512 + 1) % 256, self.done if size == len(self.image) else 0))
                self.listeners[ota.STATUS](None, ack)


class UpgradeTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.session = Path(tmp.name)
        self.output = self.session / 'backup'
        self.output.mkdir()
        self.ring = Ring(42, ota.V131.ff14)
        self.reboot = Ring(43, ota.V132.ff14)
        self.original = paths.firmware('aizo-tm21/aizo-tm21-glassly-cfw-131.fot')
        self.ring.image = paths.firmware('aizo-tm21/aizo-tm21-glassly-cfw-132.fot')
        (self.session / ota.V131.package).write_bytes(self.original)
        record = dict(peer=self.ring.address, version=ota.V131.ff14.hex(), boot=42, sha256=ota.V131.sha256)
        (self.session / 'device.json').write_text(json.dumps(record))
        (self.session / 'tm21-1.3.1-transfer.log').write_text(
            f'date paired-ring verified 1.3.0 and power. Target 1.3.1 {ota.V131.sha256}\ndate Block 169 90aaff\n')
        self.ring.on_start = self.check_backup
        self.find = self.enterContext(patch.object(ota, 'find', side_effect=[self.ring, self.reboot]))
        self.enterContext(patch.object(ota.asyncio, 'sleep'))
        self.folder = self.enterContext(patch.object(aizo, 'tm21_session', return_value=str(self.session)))
        self.firmware = self.enterContext(patch.object(paths, 'firmware', wraps=paths.firmware))

    def check_backup(self):
        self.assertEqual((self.output / ota.V131.package).read_bytes(), self.original)
        self.assertEqual(json.loads((self.output / 'before.json').read_text())['boot'], 42)
        self.assertTrue((self.session / 'update-1.3.2.lock').exists())

    def test_upgrade(self):
        receipt = aizo.run('install', self.output, Mock())
        self.assertEqual(receipt['boot'], 43)
        self.assertEqual(receipt['version'], ota.V132.ff14.hex())
        self.assertEqual(self.ring.updates[2], bytes.fromhex('91010220135c334d3b'))
        self.assertEqual(self.ring.written, self.ring.image)
        self.assertEqual(self.reboot.reads, [b'\xf1\x0a', b'\xf1\x04'])
        self.assertTrue((self.output / 'device.json').exists())

    def installed_132(self):
        reporter = Mock()
        aizo.run('install', self.output, reporter)
        self.session = self.output
        self.folder.return_value = str(self.session)
        (self.session / 'operation.log').write_text('\n'.join(call.args[0] for call in reporter.log.call_args_list))
        self.output = self.session / 'next'
        self.output.mkdir()
        self.original = self.ring.image
        self.ring = Ring(43, ota.V132.ff14)
        self.reboot = Ring(44, bytes.fromhex('9200010230130302000004020000'))
        self.find.reset_mock()
        self.find.side_effect = [self.ring, self.reboot]

    def test_desktop_upgrade_chain(self):
        self.installed_132()
        self.ring.image = paths.firmware('aizo-tm21/aizo-tm21-glassly-cfw-133.fot')

        def check_backup():
            self.assertEqual((self.output / ota.V132.package).read_bytes(), self.original)
            self.assertEqual(json.loads((self.output / 'before.json').read_text())['boot'], 43)
            self.assertTrue((self.session / 'update-1.3.3.lock').exists())

        self.ring.on_start = check_backup
        receipt = aizo.run('install', self.output, Mock())
        self.assertEqual(receipt['boot'], 44)
        self.assertEqual(receipt['version'], self.reboot.version.hex())
        self.assertEqual(self.ring.updates[2], bytes.fromhex('9101023013e2cf4e3c'))
        self.assertEqual(self.ring.written, self.ring.image)
        self.assertEqual(set(self.ring.reads), {b'\xf1\x0a', b'\xf1\x04'})
        self.assertEqual(self.ring.reads[-2:], [b'\xf1\x0a', b'\xf1\x04'])
        self.assertEqual(self.reboot.reads, [b'\xf1\x0a', b'\xf1\x04'])
        self.assertEqual((self.output / ota.V133.package).read_bytes(), self.ring.image)
        with self.assertRaisesRegex(FlashError, 'receipt'):
            ota.session(self.output)

    def test_desktop_receipt_missing_final_block(self):
        self.installed_132()
        (self.session / 'operation.log').write_text('Partial update')
        with self.assertRaisesRegex(FlashError, 'completed TM21 1.3.2'):
            aizo.run('test', self.output, Mock())
        self.find.assert_not_called()

    def test_desktop_receipt_for_different_ring(self):
        self.installed_132()
        before = self.session / 'before.json'
        before.write_text(json.dumps(dict(json.loads(before.read_text()), address='other-ring')))
        with self.assertRaisesRegex(FlashError, 'completed TM21 1.3.2'):
            aizo.run('test', self.output, Mock())
        self.find.assert_not_called()

    def test_132_requires_stopped_charge_session(self):
        self.installed_132()
        self.ring.pages[b'\xf1\x04'] = struct.pack('>BHHHBB', 13, 3900, 875, 5, 1, 1)
        with self.assertRaisesRegex(FlashError, 'flags 0d'):
            aizo.run('test', self.output, Mock())
        self.assertFalse(self.ring.updates)

    def test_132_requires_idle_touch(self):
        self.installed_132()
        self.ring.pages[b'\xf1\x0a'] = b'\x00\x00\x2b' + bytes(6)
        with self.assertRaisesRegex(FlashError, 'touch'):
            aizo.run('test', self.output, Mock())
        self.assertFalse(self.ring.updates)

    def test_preflight_only(self):
        self.assertFalse(aizo.run('test', self.output, Mock())['flash_modified'])
        self.assertEqual(self.ring.updates, [bytes.fromhex('ccaa55ee1219e4'), bytes.fromhex('9200010003000400')])
        self.firmware.assert_called_once()
        self.assertFalse((self.session / 'update-1.3.2.lock').exists())

    def test_wrong_source_package(self):
        (self.session / ota.V131.package).write_bytes(b'wrong')
        with self.assertRaisesRegex(FlashError, 'verified'):
            aizo.run('install', self.output, Mock())
        self.find.assert_not_called()

    def test_wrong_target(self):
        self.firmware.return_value = self.original
        with self.assertRaisesRegex(FlashError, '1.3.2 package'):
            aizo.run('install', self.output, Mock())
        self.find.assert_not_called()

    def test_repeat_blocked(self):
        (self.session / 'update-1.3.2.lock').write_text('earlier-session')
        with self.assertRaisesRegex(FlashError, 'earlier-session'):
            aizo.run('install', self.output, Mock())
        self.find.assert_not_called()

    def test_developer_session_disabled_in_releases(self):
        with patch.dict('os.environ', GLASSLY_TM21_SESSION=str(self.session)), patch('sys.platform', 'darwin'):
            self.assertEqual(tm21_session(), str(self.session))
            with patch('sys.frozen', True, create=True):
                self.assertIsNone(tm21_session())
            with patch('sys.platform', 'linux'):
                self.assertIsNone(tm21_session())

    def test_wrong_sensor(self):
        self.ring.pages[b'\xf8\x00'] = bytes(9)
        with self.assertRaisesRegex(FlashError, '25/30'):
            aizo.run('install', self.output, Mock())
        self.assertEqual(self.ring.updates, [])

    def test_wrong_peripheral(self):
        self.ring.address = 'different-ring'
        with self.assertRaisesRegex(FlashError, 'different-ring'):
            aizo.run('install', self.output, Mock())
        self.assertFalse(self.ring.reads)

    def test_wrong_peripheral_after_reboot(self):
        self.reboot.address = 'different-ring'
        with self.assertRaisesRegex(FlashError, 'after reboot'):
            aizo.run('install', self.output, Mock())
        self.assertFalse((self.output / 'device.json').exists())

    def test_missing_update_characteristic(self):
        self.ring.services.get_service.return_value.get_characteristic.side_effect = lambda _: None
        with self.assertRaisesRegex(FlashError, 'ff12/ff15'):
            aizo.run('install', self.output, Mock())
        self.assertFalse(self.ring.updates)

    def test_charging(self):
        self.ring.pages[b'\xf1\x04'] = struct.pack('>BHHHBB', 23, 3900, 875, 5, 4, 1)
        with self.assertRaisesRegex(FlashError, 'powered dock'):
            aizo.run('install', self.output, Mock())
        self.assertFalse(self.ring.updates)

    def test_wrong_version(self):
        self.ring.version = ota.V132.ff14
        with self.assertRaisesRegex(FlashError, 'FF14 version'):
            aizo.run('install', self.output, Mock())
        self.assertEqual(len(self.ring.updates), 2)

    def test_unclean_start(self):
        self.ring.start = 512
        with self.assertRaisesRegex(FlashError, 'offset'):
            aizo.run('install', self.output, Mock())
        self.assertFalse(self.ring.written)

    def test_bad_last_ack(self):
        self.ring.done = 0
        with self.assertRaisesRegex(FlashError, 'block'):
            aizo.run('install', self.output, Mock())
        self.find.assert_awaited_once()

    def test_repeated_boot_id_with_reset_uptime(self):
        self.ring.uptime = 199609
        self.reboot.uptime = 7557
        self.reboot.boot = 42
        self.reboot.pages[b'\xf1\x0a'] = self.ring.pages[b'\xf1\x0a']
        result = aizo.run('install', self.output, Mock())
        self.assertEqual(result['uptime'], 7557)
        (self.output / 'operation.log').write_text('Confirmed all 162 blocks with final status 90a3ff.\n')
        self.assertEqual(ota.session(self.output)[1], 42)

    def test_reset_uptime_still_requires_target_version(self):
        self.ring.uptime = 199609
        self.reboot.uptime = 7557
        self.reboot.boot = 42
        self.reboot.pages[b'\xf1\x0a'] = self.ring.pages[b'\xf1\x0a']
        self.reboot.version = ota.V131.ff14
        with self.assertRaisesRegex(FlashError, 'FF14 version'):
            aizo.run('install', self.output, Mock())
        self.assertFalse((self.output / 'device.json').exists())

    def test_no_reboot(self):
        self.reboot.boot = 42
        with self.assertRaisesRegex(FlashError, 'boot'):
            aizo.run('install', self.output, Mock())
        self.assertFalse((self.output / 'device.json').exists())

    def test_packet_boundaries(self):
        for limit in (20, 21, 63, 160, 182, 241, 244):
            seq = 2
            data = bytearray()
            for batch in ota.packets(self.original, limit):
                self.assertEqual(struct.unpack_from('<II', batch[0], 2), (len(data), 512))
                for i, packet in enumerate(batch):
                    self.assertLessEqual(len(packet), limit)
                    self.assertEqual(packet[:2], bytes((0x20 if i else 0xa0, seq)))
                    seq = (seq + 1) % 256
                    data.extend(packet[2 if i else 10:])
            self.assertEqual(data, self.original)
