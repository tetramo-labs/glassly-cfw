"""Replay the 4.17.06 Mac capture without connecting to a device."""
import unittest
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
