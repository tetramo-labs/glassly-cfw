"""Replay the stock 1.0.8.13 offer on the patched AP up to the install-manifest builder."""

import hashlib
import json
import struct
from pathlib import Path

from unicorn.arm_const import (
    UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP,
)

import ota_pack
from check_arm_link import CURRENT, STACK, STOP, Link, apply_patches

SERVICE, MESSAGE, BODY = 0x20000000, 0x20040000, 0x20041000
VERSION, PACKAGE = 0x10814690, 0x1081DED8


class Restore(Link):
    def __init__(self):
        super().__init__(CURRENT)
        self.heap = 0x20100000
        self.events = []
        self.u.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        self.u.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
        self.u.mem_write(MESSAGE + 20, struct.pack("<I", BODY))
        # Run the firmware's JSON parser and validators. Supply ROM routines,
        # allocation, logging and the OTA event queue. Stop before storage I/O.
        for address, name in (
            (0x1081A548, "strlen"), (0x10819F48, "strcmp"), (0x1081A158, "memset"),
            (0x10819E00, "memcpy"), (0x10819758, "memmove"), (0x104B0374, "malloc"),
            (0x104B0360, "free"), (0x104EC554, "log_enabled"), (0x105374C4, "log"),
            (0x108EC3A4, "trace"), (0x10575C24, "registry"), (0x1054D13C, "service_name"),
            (0x1054CF74, "release_name"), (0x10811C24, "lookup"), (0x10811E64, "post"),
            (0x10812808, "error"), (0x10818AF8, "build_manifest"),
        ):
            self.stub(address, name)

    def service(self, u, address, size, name):
        a, b, c = (u.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        if name in ("error", "build_manifest"):
            self.events.append(("error", b) if name == "error" else ("build_manifest",))
            u.emu_stop()
            return
        result = 0
        if name == "malloc":
            result = self.heap
            self.heap += (a + 15) & ~15
            assert self.heap < STACK - 0x10000
        elif name == "strlen":
            result = u.mem_read(a, 16384).index(0)
        elif name == "strcmp":
            x, y = (u.mem_read(p, 512).split(b"\0")[0] for p in (a, b))
            result = (x > y) - (x < y)
        elif name in ("memcpy", "memmove"):
            u.mem_write(a, bytes(u.mem_read(b, c)))
            result = a
        elif name == "lookup":
            result = SERVICE
        elif name == "post":
            self.events.append(("post", u.mem_read(b + 4, 1)[0]))
        else:
            return super().service(u, address, size, name)
        u.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def handle(self, handler, body):
        self.u.mem_write(BODY, body + b"\0")
        self.u.reg_write(UC_ARM_REG_R0, SERVICE)
        self.u.reg_write(UC_ARM_REG_R1, MESSAGE)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, STOP | 1)
        self.u.emu_start(handler | 1, STOP, count=2000000)


def check_restore():
    archive = Path(apply_patches.cached_archive(CURRENT))
    assert hashlib.sha256(archive.read_bytes()).hexdigest() == CURRENT.archive_sha256
    order, members, rows = ota_pack.read_archive(archive)
    ota_pack.verify_members(order, members, rows)
    target = "Strix OS " + CURRENT.version
    offer = json.dumps({"OtaVersion": target}).encode()
    invalid = Restore()
    invalid.handle(VERSION, b"{")
    assert invalid.events == [("error", 4)], invalid.events

    incomplete = [row for row in rows if row["Name"] != "nuttx_ota.bin"]
    for manifest, expected in (
        (members[ota_pack.MANIFEST], ("build_manifest",)),
        (ota_pack.serialize_manifest(incomplete), ("error", 5)),
    ):
        device = Restore()
        assert ota_pack.has_version(device.ap, CURRENT.stock_os, CURRENT.stock_build)
        device.handle(VERSION, offer)
        assert device.events == [("post", 3)], device.events
        assert device.u.mem_read(SERVICE + 0x105, len(target) + 1) == target.encode() + b"\0"
        device.handle(PACKAGE, manifest)
        assert device.events == [("post", 3), expected], device.events
    print(f"{target}: same-version stock offer passed, malformed version and missing installer rejected")


if __name__ == "__main__":
    check_restore()
