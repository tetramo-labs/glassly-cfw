"""Replay the 4.17.06 Mac capture without connecting to a device."""
import unittest
from unittest.mock import AsyncMock, Mock
from types import SimpleNamespace

import live


class Replay:
    is_connected = True

    def __init__(self, extra=()):
        self.services = self
        self.control = SimpleNamespace(properties=["write"])
        self.events = SimpleNamespace(properties=["notify"])
        self.extra = extra
        self.writes = []

    def get_service(self, uuid):
        return {live.SERVICE: self}[uuid]

    def get_characteristic(self, uuid):
        return {live.CONTROL: self.control, live.EVENTS: self.events}[uuid]

    async def start_notify(self, characteristic, callback):
        assert characteristic is self.events
        self.notify = lambda frame: callback(characteristic, bytes.fromhex(frame))

    async def write_gatt_char(self, characteristic, data, response):
        assert characteristic is self.control and response
        command = data[6:-2].hex()
        self.writes.append(command[:4])
        if command.startswith("3030"):
            # Minimal success response in place of the device-specific identity.
            self.notify("0005214000047070010cec")
        elif command == "8103":
            for packet in (
                "0005214000058128015f98",
                "0005214000068127005f87",
                "0005214000078204014543",
                "000621400008790101641de1",
                "000621400009820301085ff9",
                "00062140000a790100642ed0",
                "00062140000b820301085ff9",
                *self.extra,
            ):
                self.notify(packet)


class LiveTests(unittest.IsolatedAsyncioTestCase):
    args = SimpleNamespace(seconds=0.15, trace=False)

    async def test_bench_replies_are_not_gestures(self):
        trace = ("000e2140000479f1000100c0fffffffffffff80c",
                 "000e2140000879f104170f83036301430401c07e",
                 "000e2140000979f001070081003e003e0600509e")
        ring = Replay(trace)
        await live.session(ring, SimpleNamespace(seconds=0.15, trace=False, probe=True))
        self.assertEqual(ring.writes[-1], "39f1")
        self.assertNotIn("8152", ring.writes)
        port, power, pad = [live.decode_probe(bytes.fromhex(x)) for x in trace]
        self.assertIn("00c0 ffff ffff ffff", port)
        self.assertIn("dock 1 red target (unmapped) 1 stopped 0 cell 3971 mV", power)
        self.assertIn("charge session 1 flags 17", power)
        self.assertIn("TK1 flags 07 samples 129 raw 62 baseline 62", pad)
        with self.assertRaisesRegex(RuntimeError, "Malformed"):
            live.decode_probe(bytes.fromhex(trace[-1][:-2] + "00"))
        self.assertEqual(live.probe_request(6)[6:-2], bytes.fromhex("39f000"))
        self.assertEqual(live.probe_request(17)[6:-2], bytes.fromhex("39f104"))

    def test_diagnostics_by_revision(self):
        from binascii import crc_hqx
        body = bytes.fromhex("79f1040d0f4d036600e10101")
        reply = bytes.fromhex("000e2140015c") + body + crc_hqx(body, 65535).to_bytes(2, 'big')
        self.assertIn("charge session 0 flags 0d", live.decode_probe(reply))
        self.assertEqual(live.probe_request(9, "sleep")[6:-2], bytes.fromhex("39f109"))
        self.assertEqual(live.probe_request(10, "sleep")[6:-2], bytes.fromhex("39f10a"))
        body = bytes.fromhex("79f10afb12340001000221e1")
        reply = bytes.fromhex("000e21400001") + body + crc_hqx(body, 65535).to_bytes(2, 'big')
        self.assertEqual(live.decode_probe(reply), "touch flags fb boot 1234 tick 65538 ms input enables 21e1")
        for mode, page in ((False, 0), ("routes", 5), ("reset", 5)):
            self.assertEqual(live.probe_request(0, mode)[6:-2], bytes([0x39, 0xf1, page]))
        self.assertEqual(live.probe_request(9, "reset")[6:-2], bytes.fromhex("39f109"))
        self.assertEqual(live.probe_request(9, "routes")[6:-2], bytes.fromhex("39f001"))
        body = bytes.fromhex("79f109a10008000009ec0080")
        packet = bytes.fromhex("000e21400000") + body + crc_hqx(body, 0xffff).to_bytes(2, "big")
        self.assertEqual(live.decode_probe(packet),
                         "reset source touch 1 WK0 field a cause 00080000 hardware baseline 2540 threshold 128")

    async def test_status_before_setup(self):
        client = Mock()
        char = SimpleNamespace(properties=["read"])
        client.services.get_service.return_value.get_characteristic.return_value = char
        client.read_gatt_char = AsyncMock(return_value=bytes.fromhex("010401030f0caabb0000002a"))
        status = await live.read_status(client)
        self.assertEqual(status, "3852 mV, charger flag 1, boot aabb, tick 42, last TX retry pending, SDK result 1")
        client.read_gatt_char.assert_awaited_once_with(char)
        client.write_gatt_char.assert_not_called()
        client.start_notify.assert_not_called()
        for data in [b"", bytes(12), bytes([1, 6]) + bytes(10)]:
            client.read_gatt_char.return_value = data
            with self.assertRaises(RuntimeError):
                await live.read_status(client)

    async def test_address_request_is_separate_from_touch_setup(self):
        from binascii import crc_hqx

        def frame(body):
            return bytes([0, len(body) + 2, 0x21, 0x40, 0, 1]) + body + crc_hqx(body, 0xffff).to_bytes(2, "big")

        class Bench:
            def __init__(self, flags):
                self.writes = []
                self.flags = flags

            async def start_notify(self, uuid, callback):
                self.notify = callback

            async def write_gatt_char(self, uuid, data, response):
                body = data[6:-2]
                self.writes.append(body[:2] if len(body) > 3 else body)
                assert crc_hqx(body, 0xffff) == int.from_bytes(data[-2:], 'big')
                reply = {b'00': b'pp' + bytes([1]),
                         bytes.fromhex("39f104"): bytes.fromhex("79f104") + bytes([self.flags]) + bytes(8),
                         bytes.fromhex("39f233"): bytes.fromhex("79f23308")}
                self.notify(None, frame(reply[self.writes[-1]]))

        args = SimpleNamespace(optical_address=True)
        for flags in (1, 4, 29):
            ring = Bench(flags)
            if flags == 29:
                self.assertEqual(await live.session(ring, args), 8)
            else:
                with self.assertRaisesRegex(RuntimeError, "dock power|fresh valid"):
                    await live.session(ring, args)
            self.assertEqual([x.hex() for x in ring.writes],
                             ["3030", "39f104"] + (["39f233"] if flags == 29 else []))

    async def test_optical_snapshots_and_failures(self):
        from binascii import crc_hqx

        class Sensor:
            async def start_notify(self, uuid, callback):
                self.notify = callback
                self.pages = []

            async def write_gatt_char(self, uuid, data, response):
                body = data[6:-2]
                if body[:2] == b'00':
                    reply = bytes.fromhex('707001')
                elif body == bytes.fromhex('39f104'):
                    flags = 4 if fault != 'dock' or not self.pages else 5
                    reply = bytes.fromhex('79f104') + bytes([flags, 15, 12]) + bytes(6)
                else:
                    assert body[:2] == bytes.fromhex('39f3') and len(body) == 3
                    self.pages.append(body[2])
                    size = (1, 1, 4, 8, 8, 1, 5, 8, 8, 8, 2, *([8] * 8))[body[2]]
                    value = {'id': 0, 'map': 0x25, 'lc12s': 0x27}.get(fault, 0x21)
                    reply = bytes([0x79, 0xf3, body[2], 6 if fault == 'nack' else 0])
                    reply += bytes([value] * size).ljust(8, b'\0')
                self.notify(None, bytes([0, len(reply)+2, 0x21, 0x40, 0, 1]) +
                            reply + crc_hqx(reply, 0xffff).to_bytes(2, 'big'))

        args = SimpleNamespace(optical_read=True)
        for fault in ('nack', 'id', 'dock', None):
            client = Sensor()
            if fault:
                with self.assertRaises(RuntimeError):
                    await live.session(client, args)
                self.assertEqual(len(client.pages), 1 if fault == 'nack' else 6)
            else:
                snapshots = await live.session(client, args)
                self.assertEqual(client.pages, list(range(6)) * 3)
                self.assertEqual(snapshots[0][7], bytes([0x21] * 4))

        args.optical_read = "map"
        for fault in (None, 'lc12s'):
            client = Sensor()
            with self.assertRaisesRegex(RuntimeError, "Expected optical ID"):
                await live.session(client, args)
            self.assertEqual(client.pages, [0])
        fault = "map"
        client = Sensor()
        snapshots = await live.session(client, args)
        self.assertEqual(client.pages, list(range(19)) * 3)
        self.assertEqual(snapshots[2][0x78], b'\x25' * 8)

    async def test_stock_mode_confirmation_is_not_a_gesture(self):
        ring = Replay()
        with self.assertRaisesRegex(RuntimeError, "no 8161 gestures"):
            await live.session(ring, self.args)
        self.assertEqual(ring.writes, ["3030", "8118", "8104", "8163", "3901", "8103"])

    async def test_only_valid_gesture_is_acknowledged(self):
        # Two synthetic packets. The first has a deliberately invalid CRC.
        ring = Replay(("000c2140000c81611a0c1412312601050000", "000c2140000d81611a0c141231260104c69f"))
        await live.session(ring, self.args)
        self.assertEqual(ring.writes, ["3030", "8118", "8104", "8163", "3901", "8103", "8152"])


if __name__ == "__main__":
    unittest.main()
