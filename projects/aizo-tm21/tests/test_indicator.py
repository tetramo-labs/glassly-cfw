"""Check the host command order against a simulated TM21."""
import struct
import unittest
from unittest.mock import patch

from indicator import indicator_test, PINS


class IndicatorTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.commands = []
        self.stuck = self.coupled = False
        self.level = 0
        self.flags = 0x1d
        self.mv = 3887
        self.step = 0

    async def request(self, body, size):
        self.assertEqual((body[0], size), (0x39, 12))
        group, selector = body[1:]
        self.commands.append((group, selector))
        if group == 0xf1:
            if selector == 10:
                data = bytes.fromhex('80d2f2') + bytes(6)
            elif selector == 4:
                data = struct.pack('>BHHHBB', self.flags, self.mv, 870, 250, 1, 1)
            else:
                data = bytes([0, 0, self.level if selector == 0 else 0]) + bytes(6)
        elif group == 0xf5:
            data = struct.pack('>BBBHHH', 0, self.step, [2, 16, 20, 5][self.step], 0, 2, 47)
            self.step += 1
        elif group == 0xf6 and not selector:
            data = bytes([0, self.step, list(PINS.values())[self.step % 8], 0, 127, 127, 0, 0, 0])
            self.step += 1
        elif group == 0xf7:
            pin, level = [(2, 47), (20, 25)][selector - 1 if selector else self.step % 2]
            data = struct.pack('>BBBHHH', 0, 1 if selector else self.step, pin, 0, level, level)
            if not selector:
                self.step += 1
        else:
            pin = list(PINS.values())[selector - 1]
            levels = (1 << pin) | (8 << 16 if self.coupled else 0)
            data = struct.pack('>BBBBBHH', 0, 1, pin, 0, 127, levels & 0xffff, levels >> 16)
            if self.stuck:
                self.level = 16
        return bytes(9) + data + bytes(2)

    async def test_fixed_sequences(self):
        await indicator_test(self.request, 'survey', 0xd2f2)
        self.assertEqual(self.commands.count((0xf6, 0)), 16)
        self.step = 0
        await indicator_test(self.request, 'voltage', 0xd2f2)
        self.assertEqual(self.commands.count((0xf5, 0)), 4)

    async def test_no_pulse_after_reboot_or_during_charge(self):
        with self.assertRaisesRegex(RuntimeError, 'boot'):
            await indicator_test(self.request, ['PA4'], 0)
        for self.flags in (0x17, 0x0d):
            with self.assertRaisesRegex(RuntimeError, 'dock'):
                await indicator_test(self.request, ['PA4'], 0xd2f2)
        self.assertTrue(all(group == 0xf1 for group, _ in self.commands))

    async def test_battery_only_for_load_commands(self):
        self.flags = 4
        for other in ('survey', 'voltage', ['PA4']):
            with self.assertRaisesRegex(RuntimeError, 'power'):
                await indicator_test(self.request, other, 0xd2f2)
        self.mv = 3799
        with self.assertRaisesRegex(RuntimeError, 'power'):
            await indicator_test(self.request, 'trace', 0xd2f2)
        self.assertTrue(all(g == 0xf1 for g, _ in self.commands))
        self.mv = 3800
        await indicator_test(self.request, 'trace', 0xd2f2)
        self.assertEqual(self.step, 4)

        async def move(body, size):
            result = await self.request(body, size)
            if body[1] == 0xf7:
                self.flags = 0x1d
            return result

        with patch('indicator.asyncio.sleep'), self.assertRaisesRegex(RuntimeError, 'source changed'):
            await indicator_test(move, ['PB4', 'PA2'], 0xd2f2)
        self.assertNotIn((0xf7, 1), self.commands)

    async def test_lift_requires_three_consecutive_battery_samples(self):
        readings = iter([0x17, 0x1c, 4, 4, 0x1d, 4, 4, 4])

        async def lift(body, size):
            if body[1:] == bytes([0xf1, 4]):
                self.flags = next(readings, 4)
            if body[1] == 0xf7:
                self.assertGreaterEqual(self.commands.count((0xf1, 4)), 9)
            return await self.request(body, size)

        with patch('indicator.asyncio.sleep') as wait:
            await indicator_test(lift, 'lift', 0xd2f2)
        self.assertEqual([s for g, s in self.commands if g == 0xf7], [0] * 4 + [1, 1, 2, 2, 2])
        self.assertEqual([args.args[0] for args in wait.await_args_list],
                         [1] * 7 + [1.1, 0.6] * 2 + [2] + [1.1, 0.6] * 3)

    async def test_lift_no_test_without_dock_transition(self):
        self.flags = 4
        with self.assertRaisesRegex(RuntimeError, 'powered dock'):
            await indicator_test(self.request, 'lift', 0xd2f2)
        self.flags = 0x1d
        with patch('indicator.asyncio.sleep'), self.assertRaisesRegex(RuntimeError, 'Timed out'):
            await indicator_test(self.request, 'lift', 0xd2f2)
        self.assertTrue(all(g == 0xf1 for g, _ in self.commands))

    async def test_lift_requires_both_inputs_to_qualify(self):
        async def lift(body, size):
            packet = bytearray(await self.request(body, size))
            if body[1:] == bytes([0xf1, 4]):
                self.flags = 4
            if body[1] == 0xf7 and self.step == 2:
                packet[17] += 6
            return packet

        with patch('indicator.asyncio.sleep'), self.assertRaisesRegex(RuntimeError, 'Both inputs'):
            await indicator_test(lift, 'lift', 0xd2f2)
        self.assertEqual([s for g, s in self.commands if g == 0xf7], [0] * 4)

    async def test_load_settling_and_selector_order(self):
        async def drift(body, size):
            packet = bytearray(await self.request(body, size))
            if body[1] == 0xf7 and self.step == 3:
                packet[17] += 6
            return packet

        with patch('builtins.print') as output:
            await indicator_test(drift, 'trace', 0xd2f2)
        self.assertEqual(output.call_args.args[1:], ('PB4',))
        with patch('indicator.asyncio.sleep'):
            await indicator_test(self.request, ['PB4', 'PA2'], 0xd2f2)
        self.assertEqual([s for g, s in self.commands if g == 0xf7], [0, 0, 0, 0, 2, 1])

    async def test_load_rejection_stops_all_remaining_pulses(self):
        async def reject(body, size):
            packet = bytearray(await self.request(body, size))
            if body[1] == 0xf7:
                packet[9] = 9
            return packet

        with self.assertRaisesRegex(RuntimeError, 'status 9'):
            await indicator_test(reject, ['PA2', 'PB4'], 0xd2f2)
        self.assertNotIn((0xf7, 2), self.commands)

    async def test_no_load_pulse_if_10k_pull_remains(self):
        async def stuck(body, size):
            packet = bytearray(await self.request(body, size))
            if body[1:] == bytes([0xf1, 2]) and (0xf7, 1) in self.commands:
                packet[11] = 4
            return packet

        with patch('indicator.asyncio.sleep'), self.assertRaisesRegex(RuntimeError, 'pulls active'):
            await indicator_test(stuck, ['PA2', 'PB4'], 0xd2f2)
        self.assertNotIn((0xf7, 2), self.commands)

    async def test_ineligible_pin_does_not_truncate_survey(self):
        async def request(body, size):
            packet = bytearray(await self.request(body, size))
            if body[1] == 0xf6:
                if packet[10] == 1:
                    packet[9] = 6
                if packet[10] == 8:
                    packet[13] = 0x3f
            return packet

        with patch('builtins.print') as output:
            await indicator_test(request, 'survey', 0xd2f2)
        self.assertEqual(self.commands.count((0xf6, 0)), 16)
        self.assertEqual(output.call_args.args[1:], ())

    async def test_pulse_order_and_release(self):
        with patch('indicator.asyncio.sleep'):
            await indicator_test(self.request, ['PA4', 'PA5'], 0xd2f2)
            self.assertEqual([s for g, s in self.commands if g == 0xf6], [1, 2])
            self.commands.clear()
            self.stuck = True
            with self.assertRaisesRegex(RuntimeError, 'return to idle'):
                await indicator_test(self.request, ['PA4', 'PA5'], 0xd2f2)
            self.assertNotIn((0xf6, 2), self.commands)

    async def test_shared_and_unbonded_selectors_block_whole_sequence(self):
        for name in list(PINS)[2:]:
            with self.assertRaisesRegex(RuntimeError, 'independent'):
                await indicator_test(self.request, ['PA4', name], 0xd2f2)
        self.assertFalse(any(g == 0xf6 for g, _ in self.commands))

    async def test_busy_shared_pad_stops_survey(self):
        async def request(body, size):
            packet = bytearray(await self.request(body, size))
            if body[1:] == bytes([0xf1, 8]):
                packet[13] = 0x11
            return packet

        with self.assertRaisesRegex(RuntimeError, 'PB1/PB3'):
            await indicator_test(request, 'survey', 0xd2f2)
        self.assertEqual(self.step, 2)

    async def test_second_level_change_stops_sequence(self):
        self.coupled = True
        with patch('indicator.asyncio.sleep'), self.assertRaisesRegex(RuntimeError, '00080010'):
            await indicator_test(self.request, ['PA4', 'PA5'], 0xd2f2)
        self.assertNotIn((0xf6, 2), self.commands)
