"""Drive the compiled ANCS hooks through the stock BLE event dispatcher offline.

uv run --no-project --with unicorn python patches/host/ancs_probe.py g2_2.3.0.24.bin g2_2.3.0.24_cfw.bin
"""

import hashlib
import json
from pathlib import Path
import re
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE, UC_PROT_READ, UC_PROT_EXEC
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
)

HERE = Path(__file__).resolve().parents[1]
FILE_DELTA = 0x379BF5
FLASH = 0x438000
RETURN = 0x100000
DISPATCH = 0x4D8C6C
ANCS = 0x20065CF0
HANDLES = 0x20020000
EVENT, VALUE, HEAP = 0x20021000, 0x20021100, 0x20030000
TICK, ENCRYPTED, SWITCH, FILE_FLAG = 0x20077E4C, 0x20077580, 0x200044D4, 0x20074B29
CONTEXT = 0x2029F59C


class Glasses:
    def __init__(self, image, entry_points=None):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        code = image[FLASH - FILE_DELTA:]
        self.cpu.mem_map(0x430000, 0x3D0000)
        self.cpu.mem_write(FLASH, code)
        self.cpu.mem_protect(0x430000, 0x3D0000, UC_PROT_READ | UC_PROT_EXEC)
        self.cpu.mem_map(0x20000000, 0x400000)
        self.cpu.mem_map(RETURN, 0x1000)
        self.att, self.pushed, self.sent, self.timers, self.started = [], [], [], {}, []
        self.heap = HEAP
        self.entry = entry_points
        self.put32(TICK, 100000)
        self.put32(ENCRYPTED, 1000)
        self.cpu.mem_write(SWITCH, b"\x01")
        self.put32(0x20077C88, HANDLES)
        self.cpu.mem_write(HANDLES, struct.pack("<5H", 0x10, 0x11, 0x12, 0x13, 0x14))
        self.cpu.mem_write(ANCS, b"\x01")
        self.put32(ANCS + 4, HANDLES)
        self.stubs = {
            0x43D74E: self.ret(0), 0x43DC9C: self.ret(0), 0x43CFF4: self.ret(0),
            0x458D86: self.ret(0), 0x458BE6: self.ret(0), 0x465D4C: self.ret(1),
            0x4805A4: self.ret(0), 0x4805AA: self.ret(0),
            0x4CA6BC: self.write, 0x4CA67A: self.read, 0x47EF04: self.send,
            0x442B64: self.timer_new, 0x442C4C: self.timer_start,
            0x4427C2: self.ret(0),
        }
        self.cpu.hook_add(UC_HOOK_CODE, self.step)

    def put32(self, address, value):
        self.cpu.mem_write(address, struct.pack("<I", value))

    def arg(self, n):
        return self.cpu.reg_read((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)[n])

    def ret(self, value):
        return lambda: value

    def write(self):
        self.att.append(("write", self.arg(0), self.arg(1), bytes(self.cpu.mem_read(self.arg(3), self.arg(2)))))
        return 0

    def read(self):
        self.att.append(("read", self.arg(0), self.arg(1)))
        return 0

    def send(self):
        assert (self.arg(0), self.arg(1)) == (1, 9)
        self.sent.append(bytes(self.cpu.mem_read(self.arg(2), self.arg(3))))
        return 0

    def timer_new(self):
        handle = 0x500 + len(self.timers)
        self.timers[handle] = (self.arg(0), self.arg(2))
        return handle

    def timer_start(self):
        self.started.append((self.arg(0), self.arg(1)))
        return 0

    def step(self, uc, address, size, data):
        if address == 0x4D7752:
            self.pushed.append(bytes(uc.mem_read(self.arg(0), 8)))
        stub = self.stubs.get(address)
        if stub is None:
            return
        uc.reg_write(UC_ARM_REG_R0, stub())
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def call(self, address, *args):
        self.cpu.reg_write(UC_ARM_REG_SP, 0x2000F000)
        self.cpu.reg_write(UC_ARM_REG_LR, RETURN | 1)
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.cpu.reg_write(register, value)
        self.cpu.emu_start(address | 1, RETURN, count=2000000)
        assert self.cpu.reg_read(UC_ARM_REG_PC) == RETURN, hex(self.cpu.reg_read(UC_ARM_REG_PC))
        assert self.cpu.reg_read(UC_ARM_REG_SP) == 0x2000F000

    def event(self, kind, handle, value=b"", status=0, conn=1):
        self.cpu.mem_write(VALUE, value or b"\0")
        self.cpu.mem_write(EVENT, struct.pack("<HBBIHH", conn, kind, status, VALUE, len(value), handle))
        self.call(DISPATCH, 0, EVENT)

    def control(self, op):
        self.cpu.mem_write(VALUE, bytes([0x41, 0x4E, 1, op]))
        self.call(self.entry["ancs_apply_control"], VALUE, 4)

    def run_timer(self):
        handle, _ = self.started.pop()
        assert not self.started
        callback, argument = self.timers[handle]
        assert callback & 1
        self.call(callback & ~1, argument)

    def status(self):
        self.sent.clear()
        self.control(3)
        (frame,) = self.sent
        assert frame[:6] == bytes.fromhex("08031000ea07") and frame[6] == len(frame) - 7 == 24
        body = frame[7:]
        return dict(gates=body[11], last_block=body[12], state=body[13], error=body[14],
                    seen=body[15] | body[16] << 8, blocked=body[17] | body[18] << 8,
                    preexisting=body[19] | body[20] << 8, resubscribes=body[21],
                    quiet=body[22] | body[23] << 8)

    def ancs_state(self):
        return bytes(self.cpu.mem_read(ANCS, 0x960)), list(self.pushed)


def entry_points(patches):
    from patch_compress import build_blob
    blob = build_blob("patches_main.c")
    append = next(p for p in patches["patches"] if p["old"] == "")
    base = append["offset"] + FILE_DELTA
    text = bytes.fromhex(append["new"])
    base += text.index(bytes.fromhex(blob["text"])[:64])
    return {f["name"]: base + f["offset"] for f in blob["functions"]}


def main():
    sys.path.insert(0, str(HERE))
    stock_image, cfw_image = (Path(p).read_bytes() for p in sys.argv[1:3])
    patches = json.loads((HERE / "cfw_patches.json").read_text())
    expected = re.search(r'OUT_SHA256="(\w+)"', (HERE.parent / "build_cfw.sh").read_text())[1]
    assert hashlib.sha256(cfw_image).hexdigest() == expected, "build the image first"
    entries = entry_points(patches)

    added = bytes([0, 0, 4, 1, 1, 0, 0, 0])
    existing = bytes([0, 4, 4, 1, 2, 0, 0, 0])
    removed = bytes([2, 0, 4, 0, 1, 0, 0, 0])
    stream = [(13, 0x10, added), (13, 0x10, existing), (13, 0x10, removed), (14, 0x10, added), (13, 0x10, b"\0\0"),
              (13, 0x77, added), (5, 0x40, b"\1\0"), (9, 0x12, b""), (10, 0x12, b"")]
    for closed in (None, SWITCH, FILE_FLAG, ENCRYPTED):
        states = []
        for image, entry in ((stock_image, None), (cfw_image, entries)):
            glasses = Glasses(image, entry)
            if closed == SWITCH:
                glasses.cpu.mem_write(SWITCH, b"\0")
            elif closed == FILE_FLAG:
                glasses.cpu.mem_write(FILE_FLAG, b"\1")
            elif closed == ENCRYPTED:
                glasses.put32(ENCRYPTED, 99000)
            for item in stream:
                glasses.event(*item)
            states.append(glasses.ancs_state())
        assert states[0] == states[1], "the hook changed stock behaviour"
        assert len(states[0][1]) == (2 if closed is None else 0)
    print("PASS stock behaviour is identical with every gate open or closed")

    glasses = Glasses(cfw_image, entries)
    context_calls = []

    def allocate():
        context_calls.append(glasses.arg(0))
        address, glasses.heap = glasses.heap, glasses.heap + ((glasses.arg(0) + 7) & ~7)
        return address

    glasses.stubs[entries["cfw_malloc"]] = allocate
    glasses.control(1)
    assert context_calls and struct.unpack("<I", glasses.cpu.mem_read(CONTEXT, 4))[0] == HEAP
    glasses.started.clear()
    glasses.event(13, 0x10, existing)
    glasses.cpu.mem_write(FILE_FLAG, b"\1")
    glasses.event(13, 0x10, added)
    glasses.put32(TICK, 100000 + 361 * 60000)
    state = glasses.status()
    assert state == dict(gates=4, last_block=4, state=0, error=0, seen=2, blocked=1, preexisting=1, resubscribes=0,
                         quiet=361), state
    glasses.cpu.mem_write(FILE_FLAG, b"\0")
    print("PASS the status names the gate that dropped an event")

    glasses.control(6)
    assert glasses.att == [("read", 1, 0x11)]
    glasses.event(5, 0x11, b"\1\0")
    glasses.run_timer()
    assert glasses.status()["state"] == 1
    glasses.att.clear()
    glasses.control(7)
    for _ in range(3):
        glasses.event(9, glasses.att[-1][2])
        glasses.run_timer()
        glasses.run_timer()
    assert glasses.att == [("write", 1, 0x11, b"\0\0"), ("write", 1, 0x11, b"\1\0"),
                           ("write", 1, 0x14, b"\1\0"), ("read", 1, 0x11)], glasses.att
    glasses.event(5, 0x11, b"\0\0")
    glasses.run_timer()
    state = glasses.status()
    assert state["state"] == 2 and state["resubscribes"] == 1 and not glasses.started, state
    print("PASS check and resubscribe complete through the stock dispatcher")


if __name__ == "__main__":
    main()
