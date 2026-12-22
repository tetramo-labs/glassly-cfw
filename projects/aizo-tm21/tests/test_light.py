"""Exercise the same host checks used for the 1.3.0 optical bench."""
import unittest
from unittest.mock import patch

from indicator import indicator_test
from light import CAPTURE, SLOT0


class LightTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.count = 0
        self.stopped = False
        self.commands = []
        self.revision = 0x30
        self.config = CAPTURE
        self.stop_error = False

    async def request(self, body, size):
        self.assertEqual((body[0], size), (0x39, 12))
        code, page = body[1:]
        if code == 0xf1:
            data = {10: bytes.fromhex('8096f5') + bytes(6),
                    4: bytes.fromhex('040f3c036600010101')}[page]
        elif code == 0xf3:
            config = bytes(24) if self.stopped else self.config
            data = {0: b'\x25', 2: bytes(4) if self.stopped else b'\x11\x22\x1e\x00', 11: config[:8],
                    12: config[8:16], 13: config[16:]}[page]
            data = b'\0' + data.ljust(8, b'\0')
        else:
            self.assertEqual(code, 0xf8)
            self.commands.append(page)
            if page in (2, 4):
                self.config = SLOT0 if page == 4 else CAPTURE
                self.assertTrue(self.stopped)
                self.count += 1
                self.stopped = False
            if page in (1, 3):
                self.stopped = True
            data = bytes([0, 0x25, self.revision, 1, self.stopped, page in (2, 4), self.count,
                          6 if page == 3 and self.stop_error else 0, 0])
        return bytes(9) + data + bytes(2)

    @patch('light.asyncio.sleep')
    async def test_sequence(self, sleep):
        for action, selectors in [('check', [0]), ('off', [0, 1]), ('pulse', [0, 2, 3]),
                                  ('blink', [0, 2, 3, 2, 3, 2, 3]), ('slot0', [0, 4, 3])]:
            self.commands.clear()
            await indicator_test(self.request, action, 0x96f5)
            self.assertEqual(self.commands, selectors)

    @patch('light.asyncio.sleep')
    async def test_no_start_on_mismatch(self, sleep):
        with self.assertRaisesRegex(RuntimeError, 'boot'):
            await indicator_test(self.request, 'blink', 0)
        self.revision = 0
        with self.assertRaisesRegex(RuntimeError, 'identity'):
            await indicator_test(self.request, 'blink', 0x96f5)
        self.revision = 0x10
        self.config = bytes(24)
        with self.assertRaisesRegex(RuntimeError, 'initial'):
            await indicator_test(self.request, 'blink', 0x96f5)
        self.assertEqual(self.commands, [0, 0])

    @patch('light.asyncio.sleep')
    async def test_abort_on_failed_timeout(self, sleep):
        self.stop_error = True
        with self.assertRaisesRegex(RuntimeError, 'operation failed'):
            await indicator_test(self.request, 'blink', 0x96f5)
        self.assertEqual(self.commands, [0, 1, 2, 3])
