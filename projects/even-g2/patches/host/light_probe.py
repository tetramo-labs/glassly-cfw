"""Run automatic brightness on stock and patched ARM code offline, from the phone's bytes to the panel level.

uv run --no-project --with unicorn python patches/host/light_probe.py g2_2.3.0.24.bin g2_2.3.0.24_cfw.bin
"""

import hashlib
import json
from pathlib import Path
import re
import struct
import sys

from unicorn.arm_const import UC_ARM_REG_R0

from ancs_probe import CONTEXT, FILE_DELTA, HERE, TICK, Glasses, entry_points

SETTINGS_FIELDS, STREAM_FROM_BUFFER, PB_DECODE, RECEIVE_INFO = 0x7ADB98, 0x49E520, 0x49F1A4, 0x46BF2E
STREAM, WIRE, MESSAGE = 0x20022000, 0x20022100, 0x20022400
SETTINGS, SCALE, SAVED_SCALE = 0x20075E08, 0x20000068, 0x20000064
LUX_BASE = 0x2000478C + 0x28
HUB_OPEN, HUB_CLOSE, SENSOR = 5, 6, 4
SENSOR_OPEN, SENSOR_CLOSE, SENSOR_TICK = 0x4C2440, 0x4C2554, 0x4C2A80
BRIGHTNESS_MESSAGE = 0x10E
CONTEXT_LIGHT_PAUSED = 0xC3C + 42


def phone(*brightness):
    body = b"".join(bytes([field << 3, value]) for field, value in brightness)
    info = bytes([0x0A, len(body)]) + body
    return bytes([0x08, 1, 0x10, 9, 0x1A, len(info)]) + info


OLD_APP_AUTO = [phone((1, 1), (2, 50))]
OLD_APP_MANUAL = [phone((1, 0), (2, 80))]
NEW_APP_AUTO = [phone((1, 0)), phone((1, 1))]
NEW_APP_MANUAL = [phone((1, 0)), phone((2, 80))]


class LightGlasses(Glasses):
    def __init__(self, image, entry=None):
        super().__init__(image, entry)
        self.tenth_lux = 0
        self.period = self.delay = None
        self.queue = []
        self.level = None
        self.put32(SAVED_SCALE, 1024)
        self.put32(SCALE, 1024)
        self.put32(LUX_BASE, 0)
        self.cpu.mem_write(SETTINGS, bytes([50, 50, 0]))
        self.stubs |= {
            0x4BFF34: self.ret(0), 0x44518E: self.ret(1), 0x4BAEFE: self.ret(1), 0x44B9AE: self.clock,
            0x44B4D0: self.ret(0), 0x46FEB8: self.ret(0), 0x487DCA: self.ret(0), 0x4AAB78: self.ret(0),
            0x47AB98: self.panel, 0x4BA984: self.post, 0x4BA8E8: self.arm, 0x4BA8F8: self.disarm,
            0x4C227E: self.ret(0), 0x4C2396: self.ret(0), 0x52F73C: self.read_light, 0x46A860: self.bridge,
        }
        if entry:
            self.stubs[entry["cfw_malloc"]] = self.allocate

    def get32(self, address):
        return struct.unpack("<I", self.cpu.mem_read(address, 4))[0]

    def clock(self):
        return self.get32(TICK) // 1000

    def allocate(self):
        size = (self.arg(0) + 7) & ~7
        address, self.heap = self.heap, self.heap + size
        return address

    def panel(self):
        self.level = self.arg(0) & 0xFF
        return 0

    def post(self):
        kind, _, value = struct.unpack("<HHI", self.cpu.mem_read(self.arg(0), 8))
        self.queue.append((kind, value))
        return 0

    def arm(self):
        self.period = self.delay = self.arg(0)
        return 0

    def disarm(self):
        self.period = self.delay = None
        return 0

    def read_light(self):
        raw, exponent = self.tenth_lux * 10, 0
        while raw > 0xFFF:
            raw, exponent = raw >> 1, exponent + 1
        self.cpu.mem_write(self.arg(1), struct.pack("<H", exponent << 12 | raw))
        return 0

    def bridge(self):
        assert self.arg(0) == BRIGHTNESS_MESSAGE and self.arg(2) == 2
        self.level = self.cpu.mem_read(self.arg(1), 1)[0]
        self.cpu.mem_write(SETTINGS + 1, bytes([self.level]))
        return 0

    def hub(self):
        while self.queue:
            kind, value = self.queue.pop(0)
            assert value == SENSOR and kind in (HUB_OPEN, HUB_CLOSE)
            self.call(SENSOR_OPEN if kind == HUB_OPEN else SENSOR_CLOSE)

    def wait(self, ms):
        self.hub()
        while self.delay is not None and self.delay <= ms:
            ms -= self.delay
            self.put32(TICK, self.get32(TICK) + self.delay)
            self.delay = self.period
            self.call(SENSOR_TICK)
            self.hub()
        if self.delay is not None:
            self.delay -= ms
        self.put32(TICK, self.get32(TICK) + ms)

    def receive(self, *messages):
        for wire in messages:
            self.cpu.mem_write(MESSAGE, bytes(0x68))
            self.cpu.mem_write(WIRE, wire)
            self.call(STREAM_FROM_BUFFER, STREAM, WIRE, len(wire))
            decode = self.entry["settings_decode_wrapper"] if self.entry else PB_DECODE
            self.call(decode, STREAM, SETTINGS_FIELDS, MESSAGE)
            assert self.cpu.reg_read(UC_ARM_REG_R0) & 0xFF == 1
            if self.cpu.mem_read(MESSAGE + 8, 1)[0] == 3:
                self.call(RECEIVE_INFO, MESSAGE)
            self.hub()

    def offset(self, value):
        self.receive(bytes([0x08, 1, 0x10, 0, 0xAA, 0x06, 6]) + b"FC" + bytes([1, 11, 50 + value, 0]))

    @property
    def auto(self):
        return self.cpu.mem_read(SETTINGS + 2, 1)[0]

    @property
    def locked(self):
        return self.get32(SETTINGS + 4) != 0


def settle(glasses, tenth_lux, ms=18000):
    glasses.tenth_lux = tenth_lux
    glasses.wait(ms)
    return glasses.level


def main():
    sys.path.insert(0, str(HERE))
    stock_image, cfw_image = (Path(p).read_bytes() for p in sys.argv[1:3])
    patches = json.loads((HERE / "cfw_patches.json").read_text())
    expected = re.search(r'OUT_SHA256="(\w+)"', (HERE.parent / "build_cfw.sh").read_text())[1]
    assert hashlib.sha256(cfw_image).hexdigest() == expected, "build the image first"
    entries = entry_points(patches)
    assert cfw_image[entries["als_target_hook"] - FILE_DELTA]

    def stock():
        return LightGlasses(stock_image)

    def cfw():
        return LightGlasses(cfw_image, entries)

    glasses = stock()
    glasses.receive(*OLD_APP_AUTO)
    assert (glasses.auto, glasses.level) == (0, 50)
    glasses.receive(phone((1, 1)))
    assert settle(glasses, 30) == 50 and settle(glasses, 300) == 70
    glasses.receive(*OLD_APP_AUTO)
    assert glasses.locked and settle(glasses, 30) == 50 and settle(glasses, 300) == 50
    glasses.receive(*OLD_APP_MANUAL)
    assert glasses.auto == 1
    print("PASS stock drops the auto switch from the old message, and its level locks automatic brightness")

    for make in (stock, cfw):
        glasses = make()
        glasses.receive(*NEW_APP_AUTO)
        assert glasses.auto == 1 and not glasses.locked
        assert settle(glasses, 30) == 50 and settle(glasses, 300) == 70 and settle(glasses, 5000) == 100
        glasses.receive(phone((2, 50)))
        assert glasses.locked
        glasses.receive(*NEW_APP_AUTO)
        assert not glasses.locked
        glasses.receive(*NEW_APP_MANUAL)
        assert (glasses.auto, glasses.level) == (0, 80) and settle(glasses, 5000) == 80
    print("PASS separate messages switch and unlock automatic brightness on stock and patched firmware")

    glasses = cfw()
    glasses.receive(*OLD_APP_AUTO)
    assert glasses.auto == 1 and not glasses.locked
    assert settle(glasses, 30) == 50 and settle(glasses, 300) == 70
    glasses.receive(*OLD_APP_AUTO)
    assert not glasses.locked and settle(glasses, 5000) == 100
    glasses.receive(*OLD_APP_MANUAL)
    assert (glasses.auto, glasses.level) == (0, 80) and settle(glasses, 30) == 80
    print("PASS the patched firmware takes both fields of the old message")

    glasses = cfw()
    glasses.put32(SAVED_SCALE, 0x266)
    glasses.receive(*NEW_APP_AUTO)
    assert settle(glasses, 300) == 70
    glasses = stock()
    glasses.put32(SAVED_SCALE, 0x266)
    glasses.receive(*NEW_APP_AUTO)
    assert settle(glasses, 300) == 56
    print("PASS a scale learned from the old messages no longer dims the patched firmware")

    glasses = cfw()
    glasses.receive(*NEW_APP_AUTO)
    settle(glasses, 300)
    for offset, dark, indoor, bright in ((-20, 15, 50, 80), (20, 55, 90, 100), (-50, 2, 20, 50), (0, 35, 70, 100)):
        glasses.offset(offset)
        assert (settle(glasses, 5), settle(glasses, 300), settle(glasses, 5000)) == (dark, indoor, bright), offset
    print("PASS the wearer's offset moves every level and stays between 2 and 100")

    glasses = cfw()
    glasses.receive(*NEW_APP_AUTO)
    glasses.offset(0)
    assert settle(glasses, 30) == 50
    glasses.call(SENSOR_CLOSE)
    assert settle(glasses, 5000) == 50
    context = glasses.get32(CONTEXT)
    glasses.call(entries["power_light_resume"], context)
    assert not glasses.queue
    glasses.cpu.mem_write(context + CONTEXT_LIGHT_PAUSED, b"\1")
    glasses.call(entries["power_light_resume"], context)
    assert glasses.queue == [(HUB_OPEN, SENSOR)]
    assert settle(glasses, 5000, 109) == 50 and settle(glasses, 5000, 1) == 100
    print("PASS a paused sensor reopens on wake and sets the level in one step after 110 ms")


if __name__ == "__main__":
    main()
