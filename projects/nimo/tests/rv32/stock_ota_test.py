#!/usr/bin/env python3
"""Exercise the pinned 1.1.5.1 application's staged-image verifier offline.

Run with the runtime emulator's Unicorn interpreter. Only the vendor application
executes. The candidate is data, and the bootloader and OTA handshake are out
of scope.
"""
import argparse
from pathlib import Path
import struct
import sys

import unicorn as u
from unicorn import riscv_const as r

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import nimo_ota  # noqa: E402

STOCK = ROOT / "captures/firmware/ota-1.1.5.1-20261027111705-8e6f7a-vendor-app.bin"
STOCK_SHA256 = "baa41550d8af80b48a623c0b8bf006664804e83acee6520305bd9f4f341636bf"
STAGING, CAPACITY = 0x044DE000, 0x24C000
RETURN = 0x041B4000


def ram_call(cpu, address, size, user):
    if address == 0x02000000:  # memcpy
        dest, src, count = [cpu.reg_read(reg) for reg in (r.UC_RISCV_REG_A0, r.UC_RISCV_REG_A1, r.UC_RISCV_REG_A2)]
        cpu.mem_write(dest, bytes(cpu.mem_read(src, count)))
    elif address != 0x02004184:  # logging
        raise RuntimeError(f"Unexpected RAM call at {address:#x}")
    cpu.reg_write(r.UC_RISCV_REG_PC, cpu.reg_read(r.UC_RISCV_REG_RA))


def verify(app, payload):
    cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV32)
    cpu.mem_map(0x02000000, 0x100000)
    cpu.mem_map(0x041B4000, 0x28C000, u.UC_PROT_READ | u.UC_PROT_EXEC)
    cpu.mem_write(0x041B4020, app)
    cpu.mem_map(STAGING, CAPACITY, u.UC_PROT_READ)
    cpu.mem_write(STAGING, payload)
    # Cached staging bounds and a single active OTA session in the stock list.
    session, handle = 0x02030000, 123
    cpu.mem_write(0x020133EC, struct.pack("<4I", STAGING, session, 0, CAPACITY))
    cpu.mem_write(session, struct.pack("<5I", 0x020133F0, 0x020133F0, 0, 0, handle))
    cpu.reg_write(r.UC_RISCV_REG_SP, 0x020FF000)
    cpu.reg_write(r.UC_RISCV_REG_A0, handle)
    cpu.reg_write(r.UC_RISCV_REG_RA, RETURN)
    cpu.hook_add(u.UC_HOOK_CODE, ram_call, begin=0x02000000, end=0x020FFFFF)
    cpu.emu_start(0x042FB532, RETURN, timeout=10_000_000)
    nimo_ota.require(cpu.reg_read(r.UC_RISCV_REG_PC) == RETURN, "Stock verifier did not return")
    return cpu.reg_read(r.UC_RISCV_REG_A0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    stock = STOCK.read_bytes()
    nimo_ota.require(nimo_ota.sha(stock) == STOCK_SHA256, "Verifier requires the pinned 1.1.5.1 application")
    _, streams = nimo_ota.unpack_ota(stock)
    app = streams[6]["raw"][32:]
    image = args.image.read_bytes()
    report, _ = nimo_ota.unpack_ota(image)
    nimo_ota.require(image[22:26] == bytes.fromhex("01502020"), "Expected the 2.1.5.1 candidate")
    payload = image[nimo_ota.OUTER_SIZE:]
    original = payload[:4] + struct.pack("<I", 1) + payload[8:]
    for name, data in (("original word", original), ("2.1.5.1", payload)):
        nimo_ota.require(verify(app, data) == 0, f"Stock verifier rejected {name}")
    for offset in (report["table_crc_offset"], len(image) - 4):
        damaged = bytearray(payload)
        damaged[offset - nimo_ota.OUTER_SIZE] ^= 1
        nimo_ota.require(verify(app, bytes(damaged)) == 16, f"Expected CRC error at file offset {offset}")
    print("PASS: both labels accepted, table and stream CRC errors rejected by stock 1.1.5.1")


if __name__ == "__main__":
    main()
