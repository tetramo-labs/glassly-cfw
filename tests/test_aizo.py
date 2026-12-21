import asyncio
from binascii import crc_hqx
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, Mock, patch

from glassly_flasher.devices import DEVICES, aizo
from glassly_flasher.devices.base import FlashError, Reporter


def frame(model='H25_017', platform='AB2026'):
    header = bytes.fromhex('787803020100040001000000000000000000')
    body = header + f'china;{platform};oled@360X360;4.17.06;HW-V0.0.0.3.0.1.0.1.0.0-A:17;{model};'.encode()
    body += b'1.00.00;1.0.00;eTUI-1.0.0;AIZO;BATT;DEF2405131716;1;'
    return (len(body)+2).to_bytes(2, 'big') + bytes.fromhex('214000a4') + body + crc_hqx(body, 0xffff).to_bytes(2, 'big')


class AizoTests(unittest.TestCase):
    def test_mira_is_not_a_candidate_even_with_fe02(self):
        ad = SimpleNamespace(local_name='Mira Ring', service_uuids=[aizo.SERVICE])
        self.assertFalse(aizo.candidate(SimpleNamespace(name='TM21'), ad))
        ad.local_name = None
        self.assertFalse(aizo.candidate(SimpleNamespace(name='Mira Ring'), ad))
        self.assertTrue(aizo.candidate(SimpleNamespace(name='TM21'), ad))

    def test_mira_and_ambiguous_scans_never_connect(self):
        def found(name):
            return SimpleNamespace(name=name), SimpleNamespace(local_name=name, service_uuids=[aizo.SERVICE])

        for results in [{'one': found('Mira Ring')}, {'one': found('TM21'), 'two': found('TM21')}]:
            with patch.object(aizo, 'connected_rings', return_value=[]), \
                    patch('bleak.BleakScanner.discover', new=AsyncMock(return_value=results)), \
                    patch('bleak.BleakClient') as client:
                with self.assertRaisesRegex(FlashError, 'Found [02] TM21'):
                    asyncio.run(aizo.capture(Mock()))
                client.assert_not_called()

    def test_system_connected_ring_with_or_without_advertising(self):
        ring = SimpleNamespace(name='TM21', address='one')
        for seen in ({}, {'one': (ring, SimpleNamespace(local_name='TM21'))}):
            with patch.object(aizo, 'connected_rings', return_value=[ring]), \
                    patch('bleak.BleakScanner.discover', new=AsyncMock(return_value=seen)), \
                    patch('bleak.BleakClient') as client, \
                    patch.object(aizo, 'inspect_ring', return_value={'model': 'H25_017'}):
                result = asyncio.run(aizo.capture(Mock()))
                self.assertEqual(result['address'], 'one')
                client.assert_called_once_with(ring, timeout=12)

    def test_no_flash_paths(self):
        device = DEVICES['aizo-tm21']
        self.assertEqual(device.modes, ('backup',))
        for mode in ('install', 'restore', 'restore-backup'):
            with self.assertRaises(FlashError):
                device.run(mode, None, Reporter())

    def test_fragments_and_identity_mismatch(self):
        data = frame()
        for split in range(1, len(data)):
            parser = aizo.Replies()
            self.assertIsNone(parser.feed(data[:split]))
            self.assertEqual(parser.feed(data[split:])['firmware'], '4.17.06')
        for wrong in (frame(model='MIRA'), frame(platform='AB9999'), data[:-1] + bytes([data[-1] ^ 1])):
            with self.assertRaises(FlashError):
                aizo.Replies().feed(wrong)

    def test_only_queries_identity(self):
        client = Mock()
        tx, rx = SimpleNamespace(properties=['write']), SimpleNamespace(properties=['notify'])
        client.services.get_service.return_value.get_characteristic.side_effect = [tx, rx]

        async def subscribe(channel, listener):
            listener(channel, frame()[:20])
            listener(channel, frame()[20:])

        client.start_notify = AsyncMock(side_effect=subscribe)
        client.write_gatt_char = AsyncMock()
        result = asyncio.run(aizo.inspect_ring(client, Reporter()))
        self.assertEqual(result['model'], 'H25_017')
        client.services.get_service.assert_called_once_with(aizo.SERVICE)
        client.write_gatt_char.assert_awaited_once_with(tx, bytes.fromhex('0005814000003838031cc7'), response=True)
        client.start_notify.assert_awaited_once()

    def test_capture_is_not_a_recovery_image(self):
        summary = dict(device=aizo.Replies().feed(frame()), flash_modified=False, firmware_image_saved=False)
        with tempfile.TemporaryDirectory() as output, patch.object(aizo, 'capture', return_value=summary):
            result = DEVICES['aizo-tm21'].run('backup', Path(output), Mock())
            self.assertEqual(result, json.loads((Path(output) / 'identity.json').read_text()))
            self.assertEqual(len(list(Path(output).iterdir())), 1)
            self.assertFalse(result['firmware_image_saved'])
