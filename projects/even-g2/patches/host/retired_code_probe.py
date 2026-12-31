"""Run the compass and a two-message file transfer on stock and patched ARM code offline.

uv run --no-project --with unicorn python patches/host/retired_code_probe.py g2_2.3.0.24.bin g2_2.3.0.24_cfw.bin
"""

from pathlib import Path
import struct
import sys

from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_MCLASS, UC_MODE_THUMB, UC_PROT_EXEC, UC_PROT_READ, Uc, UcError
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP

FILE_DELTA, CODE_START, CODE_END = 0x379BF5, 0x438000, 0x7F0000
RAM, RETURN, DELIVER = 0x20000000, 0x100200, 0x100100
STACK, PACKET, BUFFER = 0x203F0000, 0x20310000, 0x20300000
LOG_FLAGS, LOG, TRACE = 0x43D74E, 0x43DC9C, 0x43CFF4
CREATE_TIMER, START_TIMER, DELETE_TIMER = 0x4BAF06, 0x4BB010, 0x4BAF80
STOP_FILE_TIMER, START_FILE_TIMER, REPORT_FILE_ERROR = 0x458D86, 0x458BE6, 0x45B7F6
STUBS = {LOG_FLAGS, LOG, TRACE, CREATE_TIMER, START_TIMER, DELETE_TIMER,
         STOP_FILE_TIMER, START_FILE_TIMER, REPORT_FILE_ERROR}
COMPASS_START, COMPASS_STOP, FILE_RECEIVE_CALL = 0x56311A, 0x5631A2, 0x4D6F96
FILE_STORAGE_SLOT, FILE_CALLBACK_SLOT = 0x20000A64, 0x20000A70
COMMAND_SID, DATA_SID, DATA_COMMAND = 0xC4, 0xC5, b"\x01"
MESSAGE_BYTES, FRAGMENT_BYTES = 4096, 232
APP_LIST = bytes(index * 7 & 0xFF for index in range(4940))


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = (crc << 1 ^ (0x1021 if crc & 0x8000 else 0)) & 0xFFFF
    return crc


class Lens:
    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.cpu.mem_map(0x430000, CODE_END - 0x430000)
        self.cpu.mem_write(CODE_START, image[CODE_START - FILE_DELTA:CODE_END - FILE_DELTA])
        self.cpu.mem_protect(0x430000, CODE_END - 0x430000, UC_PROT_READ | UC_PROT_EXEC)
        self.cpu.mem_map(RAM, 0x400000)
        self.cpu.mem_map(RETURN & ~0xFFF, 0x1000)
        self.cpu.mem_write(FILE_STORAGE_SLOT, struct.pack("<I", BUFFER))
        self.cpu.mem_write(FILE_CALLBACK_SLOT, struct.pack("<I", DELIVER | 1))
        self.cpu.hook_add(UC_HOOK_CODE, self.step)
        self.delivered = []
        self.sequence = 0
        high, low = struct.unpack("<HH", self.cpu.mem_read(FILE_RECEIVE_CALL, 4))
        sign, j1, j2 = high >> 10 & 1, low >> 13 & 1, low >> 11 & 1
        offset = sign << 24 | (j1 ^ sign ^ 1) << 23 | (j2 ^ sign ^ 1) << 22 | (high & 0x3FF) << 12 | (low & 0x7FF) << 1
        self.file_receive = FILE_RECEIVE_CALL + 4 + offset - (sign << 25)

    def step(self, cpu, address, size, _):
        if address == DELIVER:
            service, data, length = (cpu.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
            self.delivered.append((service, bytes(cpu.mem_read(data, length))))
        if address in STUBS or address == DELIVER:
            cpu.reg_write(UC_ARM_REG_R0, 0)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    def call(self, function, first=0, second=0):
        for register, value in ((UC_ARM_REG_SP, STACK), (UC_ARM_REG_LR, RETURN | 1),
                                (UC_ARM_REG_R0, first), (UC_ARM_REG_R1, second)):
            self.cpu.reg_write(register, value)
        try:
            self.cpu.emu_start(function | 1, RETURN, count=200000)
        except UcError:
            return False
        return self.cpu.reg_read(UC_ARM_REG_PC) == RETURN

    def message(self, service, payload):
        self.sequence += 1
        body = payload + struct.pack("<H", crc16(payload))
        parts = [body[at:at + FRAGMENT_BYTES] for at in range(0, len(body), FRAGMENT_BYTES)]
        for number, part in enumerate(parts, 1):
            packet = bytes([0xAA, 0x21, self.sequence, len(part), len(parts), number, service, 0]) + part
            self.cpu.mem_write(PACKET, packet)
            if not self.call(self.file_receive, PACKET, len(packet)):
                return False
        return True

    def send_file(self, command_each):
        for start in range(0, len(APP_LIST), MESSAGE_BYTES):
            if (start == 0 or command_each) and not self.message(COMMAND_SID, DATA_COMMAND):
                return False
            if not self.message(DATA_SID, APP_LIST[start:start + MESSAGE_BYTES]):
                return False
        return b"".join(data for service, data in self.delivered if service == DATA_SID) == APP_LIST


def results(image):
    return {
        "compass start": Lens(image).call(COMPASS_START),
        "compass stop": Lens(image).call(COMPASS_STOP),
        "file, command before each message": Lens(image).send_file(True),
        "file, one command": Lens(image).send_file(False),
    }


def main():
    stock, patched = (results(Path(path).read_bytes()) for path in sys.argv[1:3])
    for name in stock:
        print(f"{name:36} stock {'ok' if stock[name] else 'crash':6} patched {'ok' if patched[name] else 'crash'}")
    assert stock == {**dict.fromkeys(stock, True), "file, one command": False}
    assert all(patched.values())


if __name__ == "__main__":
    main()
