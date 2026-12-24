"""Check queued Glassly replies through Strix OS 1.0.8.13's actual RNLink send path."""

import struct
from pathlib import Path

from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2

from check_arm_link import CURRENT, HEAP, STOP, Link, apply_patches, build

# The stock normal-priority queue and 16-bit sequence counter in rnlink's enqueue routine.
QUEUE = 0x1975D974
SEQUENCE = 0x1975D97C + 0x16


class Uplink(Link):
    def __init__(self):
        super().__init__(CURRENT)
        self.heap = 0x20100000
        for address, name in (
            (0x10675E98, "connected"), (0x10675F94, "ble"), (0x10675F4C, "spp"),
            (0x10691570, "alloc"), (0x1081A158, "memset"), (0x10819758, "memmove"),
            (0x1081A180, "lock"), (0x10819D18, "unlock"), (0x10685B68, "schedule"),
            (0x108B43BE, "trace"),
        ):
            self.stub(address, name)

    def service(self, u, address, size, name):
        if name == "rnlink_if_send_payload":
            return  # Run the stock function, including its return value.
        a, b, c = (u.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        if name in ("connected", "ble"):
            result = 1
        elif name == "alloc":
            result = self.heap
            self.heap += (a + 15) & ~15
        elif name == "memmove":
            u.mem_write(a, bytes(u.mem_read(b, c)))
            result = a
        else:
            return super().service(u, address, size, name)
        u.reg_write(UC_ARM_REG_R0, result)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def queued(self):
        node = self.word(QUEUE)
        packets = []
        while node:
            message = self.word(node + 4)
            assert self.u.mem_read(message + 1, 1) == b"\xf0"
            sequence = self.word(message + 0x1C) & 0xFFFF
            size = self.word(message + 0x16) & 0xFFFF
            packets.append((sequence, bytes(self.u.mem_read(self.word(message + 0x18), size))))
            node = self.word(node)
        return packets


def check_uplink():
    link = Uplink()
    start = int(link.spec["module_va"], 16)
    build.write_fw_header(build.resolve_all(apply_patches.stock_ap_from_cache(CURRENT), CURRENT), CURRENT)
    blob, funcs = build.compile_blob(str(Path(build.HERE) / "patches_main.c"), start, CURRENT)
    assert blob == link.ap[start - build.BASE:start - build.BASE + len(blob)], "requires matching clang output"

    def call(name, *args):
        link.run(start + funcs[name], STOP, HEAP, *args)

    expected = []
    for first, second in ((7, 8), (65535, 0)):
        link.u.mem_write(SEQUENCE, struct.pack("<H", first))
        call("cfw_send_diag")
        call("cfw_send_page_state", 1, 0)
        for _ in range(3):
            call("cfw_uplink_flush")
        replies = [(seq, data[:2]) for seq, data in link.queued()]
        expected.extend([(first, b"\x15\x02"), (second, b"\x13\x01")])
        assert replies == expected, replies
    print("Strix OS 1.0.8.13: UI DIAG and PAGE each queued once across sequence wrap")


if __name__ == "__main__":
    check_uplink()
