"""Replay the R09 indicator driver against a memory-only sensor using Unicorn.

The two unmodified reference binaries are identified by hash. No radio, physical
bus, device, network, or bundled vendor code is involved. See stock-lighting.md.
"""
import argparse
import hashlib
from pathlib import Path
import struct
from typing import NamedTuple

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_MCLASS, UC_MODE_THUMB
from unicorn.arm_const import (UC_ARM_REG_LR as LR, UC_ARM_REG_PC as PC, UC_ARM_REG_SP as SP,
                               UC_ARM_REG_R0 as R0, UC_ARM_REG_R1 as R1,
                               UC_ARM_REG_R2 as R2, UC_ARM_REG_R3 as R3)


class Image(NamedTuple):
    charge: int
    status: int
    battery: int
    full_flag: int
    indicator: int
    read: int
    write: int


IMAGES = {
    'ac833c69852ccfeae7b4f4ae18b664d26a036f96ecc23e6111f78b88b11c23f2':
        Image(0x8294a8, 0x828d54, 0x828b82, 0x209cf8, 0x8355fa, 0x833c02, 0x833afe),
    '5e85bb1a2fc0c4d2f25dd7ef8927bf00b17d15c78b60851f0183fe0aa4d71d2e':
        Image(0x8294a4, 0x828d48, 0x828b76, 0x209cf0, 0x83562a, 0x833c2a, 0x833b26),
}
CAPTURE = bytes.fromhex('0000000080550fb5 000000000000c800 0000200000007c00')
START = [
    (0x7b, b'\x00'), (0x7b, b'\xa5'), (0x56, b'\x7c'), (0x4d, b'\x00\xc8'),
    (0x52, b'\x20'), (0x46, b'\x0f'), (0x46, b'\x0f'), (0x44, b'\x10'),
    (0x47, b'\xb0'), (0x44, bytes.fromhex('00550fb5')), (0x44, b'\x80'), (0x7b, b'\x5a'),
]
STOP = [(0x7b, b'\xa5'), (0x7b, b'\x00')]
RETURN = 0x849ff0


class Replay:
    def __init__(self, firmware, chip=0x25, revision=0x30, trim=None, charge=2, full=False, level=100):
        self.image = IMAGES[hashlib.sha256(firmware).hexdigest()]
        self.sensor = bytearray(256)
        self.sensor[:2] = bytes((chip, revision))
        self.charge = charge
        self.level = level
        self.writes = []
        self.timers = []
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        cpu.mem_map(0x826000, 0x24000)
        cpu.mem_write(0x826000, firmware[0x50:])
        cpu.mem_map(0x200000, 0x20000)
        cpu.mem_map(0x13000, 0x1000)
        cpu.mem_write(0x208598, struct.pack('<4I', 0x210000, 0x211000, 0x212000, 0x213000))
        if trim is not None:
            cpu.mem_write(0x212036, bytes((trim, 0, 1)))
        if full:
            cpu.mem_write(self.image.full_flag, b'\x01')
        cpu.hook_add(UC_HOOK_CODE, self.stub)

    def stub(self, cpu, pc, size, _):
        if pc not in (self.image.read, self.image.write, self.image.status, self.image.battery,
                      0x133f4, 0x1341c, 0x829cb8, 0x829ce4):
            return
        a, b, c, d = (cpu.reg_read(reg) for reg in (R0, R1, R2, R3))
        result = 0
        if pc in (self.image.read, self.image.write):
            assert a == 0x33 and 0 < d <= 256 - b
            if pc == self.image.read:
                cpu.mem_write(c, bytes(self.sensor[b:b+d]))
            else:
                data = bytes(cpu.mem_read(c, d))
                self.writes.append((b, data))
                self.sensor[b:b+d] = data
        elif pc == self.image.status:
            assert a == 8
            cpu.mem_write(b, bytes([self.charge << 3]))
        elif pc == self.image.battery:
            result = self.level
        elif pc == 0x829cb8:
            self.timers.append((b, c))
        elif pc in (0x133f4, 0x1341c):
            result = 1  # mutex
        cpu.reg_write(R0, result)
        cpu.reg_write(PC, cpu.reg_read(LR))

    def call(self, address, *args):
        self.writes.clear()
        self.cpu.reg_write(SP, 0x21ff00)
        self.cpu.reg_write(LR, RETURN | 1)
        for reg, value in zip((R0, R1, R2, R3), args):
            self.cpu.reg_write(reg, value)
        self.cpu.emu_start(address | 1, RETURN, count=10000)
        assert self.cpu.reg_read(PC) == RETURN
        return self.cpu.reg_read(R0)


def verify(path):
    firmware = path.read_bytes()
    if hashlib.sha256(firmware).hexdigest() not in IMAGES:
        raise ValueError(f'Unknown image {path.name}')
    for revision, default_trim in ((0x10, 0x40), (0x30, 0x7f)):
        for charge, full, level, slot in (
            (1, False, 80, 1), (2, False, 95, 1), (3, False, 100, 1),
            (3, True, 99, 1), (3, True, 100, 0),
        ):
            replay = Replay(firmware, revision=revision, charge=charge, full=full, level=level)
            replay.call(replay.image.charge)
            assert replay.sensor[0x56] == default_trim
            assert replay.sensor[0x40 + slot*4] == 0x80
            assert replay.sensor[0x42 + slot*4] == 0x29
            assert replay.writes[-1] == (0x7b, b'\x5a')
            assert replay.timers == [(0x829a9b, 100)]
            for tick in range(20):
                replay.call(replay.timers[0][0])
                assert replay.writes == (STOP if tick == 19 else [])
        replay = Replay(firmware, revision=revision, trim=CAPTURE[0x16])
        assert replay.call(replay.image.indicator, 0, 0, 1, CAPTURE[6]) == 0
        assert replay.sensor[0x40:0x58] == CAPTURE
        assert replay.writes == START
        print(f'{path.name} ID 25/{revision:02x} matched all 24 bytes with captured trim and drive')
        print(' '.join(f'{r:02x}={v.hex()}' for r, v in replay.writes))
        replay.charge = 0
        replay.call(replay.image.charge)
        assert replay.writes == STOP
        assert replay.call(replay.image.indicator, 0, 0, 1, CAPTURE[6]) == 0
        assert replay.sensor[0x40:0x58] == CAPTURE
        assert replay.writes == START[:7] + [
            (0x44, b'\x90'), (0x47, b'\xb5'), (0x44, CAPTURE[4:8]),
        ] + START[10:]
        replay.call(replay.image.charge)
        assert replay.writes == STOP
        for chip, args, changed in (
            (0x25, (0, 0, 1, 0x0e), {0x46: 0x0e}),
            (0x25, (1, 0x0f, 0, 0), {0x40: 0x80, 0x41: 0x15, 0x42: 0x0f, 0x43: 0xb5,
                                     0x44: 0, 0x45: 0, 0x46: 0, 0x47: 0}),
            (0x27, (0, 0, 1, 0x0f), {0x53: 0x7c, 0x56: 0}),
        ):
            control = Replay(firmware, chip=chip, revision=revision, trim=CAPTURE[0x16])
            assert control.call(control.image.indicator, *args) == 0
            assert {i: control.sensor[i] for i in range(0x40, 0x58)
                    if control.sensor[i] != CAPTURE[i-0x40]} == changed
    for chip, revision in ((0x21, 0x30), (0x25, 0x00)):
        replay = Replay(firmware, chip=chip, revision=revision)
        assert replay.call(replay.image.indicator, 0, 0, 1, CAPTURE[6]) == 0xffffffff
        assert not replay.writes
    print('Charge states, timeout, stop, drive, slot, trim and invalid IDs passed')


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions must be enabled')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('images', nargs='+', type=Path)
    for filename in parser.parse_args().images:
        verify(filename)
