#!/usr/bin/env python3
"""Exercise the pinned 1.1.5.1 and 1.1.6.4 staged-image verifiers offline.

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
RELEASE = ROOT / "captures/firmware/ota-1.1.6.4-20261211221840-db4148.bin"
RELEASE_SHA256 = "9df4ebc137f162f36e27ede994bf9087eb3582e3c00003d50a06a7805c6da0e0"
GP = 0x02012128
STAGING, CAPACITY = 0x044DE000, 0x24C000
RETURN = 0x041B4000


def ram_call(cpu, address, size, user):
    if address == 0x02000000:  # memcpy
        dest, src, count = [cpu.reg_read(reg) for reg in (r.UC_RISCV_REG_A0, r.UC_RISCV_REG_A1, r.UC_RISCV_REG_A2)]
        cpu.mem_write(dest, bytes(cpu.mem_read(src, count)))
    elif address not in (0x02004184, 0x020041D4, 0x0200EFA4, 0x0200EFB0, 0x041FCC26):  # logs and critical sections
        raise RuntimeError(f"Unexpected RAM call at {address:#x}")
    cpu.reg_write(r.UC_RISCV_REG_PC, cpu.reg_read(r.UC_RISCV_REG_RA))


def machine(app, payload, release=False):
    cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV32)
    cpu.mem_map(0x02000000, 0x100000)
    cpu.mem_map(0x041B4000, 0x2B8000, u.UC_PROT_READ | u.UC_PROT_EXEC)
    cpu.mem_write(0x041B4020, app)
    cpu.mem_write(0x02000000, app[0x64:0x64 + (0xFA90 if release else 0xFA3C)])
    cpu.mem_map(STAGING, CAPACITY, u.UC_PROT_READ)
    cpu.mem_write(STAGING, payload)
    # Cached staging bounds and a single active OTA session in the stock list.
    session, handle = 0x02030000, 123
    cache = 0x020142A8 if release else 0x020133EC
    cpu.mem_write(cache, struct.pack("<4I", STAGING, session, 0, CAPACITY))
    cpu.mem_write(session, struct.pack("<5I", cache + 4, cache + 4, 0, 0, handle))
    cpu.reg_write(r.UC_RISCV_REG_SP, 0x020FF000)
    cpu.reg_write(r.UC_RISCV_REG_A0, handle)
    cpu.reg_write(r.UC_RISCV_REG_RA, RETURN)
    cpu.hook_add(u.UC_HOOK_CODE, ram_call, begin=0x02000000, end=0x020FFFFF)
    if release:
        cpu.reg_write(r.UC_RISCV_REG_GP, GP)
        cpu.mem_write(0x02013D58, bytes([1]))  # initialized partition service
        cpu.mem_write(GP + 1016, struct.pack("<I", handle))
        cpu.hook_add(u.UC_HOOK_CODE, ram_call, begin=0x041FCC26, end=0x041FCC26)
    return cpu


def verify(app, payload, release=False):
    cpu = machine(app, payload, release)
    cpu.emu_start(0x0433F26C if release else 0x042FB532, RETURN, timeout=10_000_000)
    nimo_ota.require(cpu.reg_read(r.UC_RISCV_REG_PC) == RETURN, "Stock verifier did not return")
    return cpu.reg_read(r.UC_RISCV_REG_A0)


def sync_error(app, payload):
    """Run through stage 2 completion up to its callback, then issue E8 with sequence DF."""
    cpu = machine(app, payload, True)
    cpu.emu_start(0x041E0BC6, 0x041E0338, timeout=10_000_000)
    nimo_ota.require(cpu.reg_read(r.UC_RISCV_REG_PC) == 0x041E0338, "Missing completion callback")
    if cpu.mem_read(GP + 1033, 1)[0] == 0:
        return None
    request, frame = 0x02040000, 0x020FE000
    cpu.reg_write(r.UC_RISCV_REG_A4, 0xE8)
    cpu.reg_write(r.UC_RISCV_REG_S1, request)
    cpu.reg_write(r.UC_RISCV_REG_S0, frame)
    cpu.mem_write(request + 7, bytes([0xDF]))
    cpu.mem_write(GP + 974, bytes([1]))
    cpu.emu_start(0x041DEF34, 0x041DEFCC, timeout=1_000_000)
    nimo_ota.require(cpu.reg_read(r.UC_RISCV_REG_PC) == 0x041DEFCC, "Missing sync reply")
    return bytes(cpu.mem_read(frame - 60, 3))


def check_release(payload, stock):
    nimo_ota.require(nimo_ota.sha(stock) == RELEASE_SHA256, "Expected pinned 1.1.6.4")
    _, streams = nimo_ota.unpack_ota(stock)
    app = streams[6]["raw"][32:]
    for name, data in (("stock", stock[18:]), ("candidate", payload)):
        nimo_ota.require(verify(app, data, True) == 0, f"1.1.6.4 rejected {name}")
        nimo_ota.require(sync_error(app, data) is None, f"Unexpected stage error for {name}")
    previous = ROOT / "captures/firmware/nimo-glassly-cfw-16-ota2.bin"
    controls = [STOCK]
    if previous.is_file():
        nimo_ota.require(nimo_ota.sha(previous.read_bytes()) ==
                         "4e1655852f6c218057fc0becb02d36d1537375b614a4c7261219b7993be92165",
                         "Expected the pinned revision 16 image")
        controls.append(previous)
    for path in controls:
        old = path.read_bytes()[18:]
        nimo_ota.require(verify(app, old, True) == 1 and sync_error(app, old) == bytes.fromhex("01df04"),
                         f"Expected command 232 status 01df04 for {path.name}")
        print(f"PASS: reproduced 01df04 for {path.name}")
    for word in (bytes.fromhex("ffffffff"), stock[30:34]):
        stale = payload[:12] + word + payload[16:]
        nimo_ota.require(verify(app, stale, True) == 1, "Expected release header rejection")
        nimo_ota.require(sync_error(app, stale) == bytes.fromhex("01df04"), "Expected command 232 status 01df04")
    damaged = bytearray(payload)
    damaged[132] ^= 1
    nimo_ota.require(verify(app, bytes(damaged), True) == 16, "Expected stream CRC failure")
    print("PASS: stock 1.1.6.4 accepts both images, rejects stale checksums with 01df04 and detects corruption")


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
    label = {bytes.fromhex("01502020"): "2.1.5.1", bytes.fromhex("04602020"): "2.1.6.4"}.get(image[22:26])
    nimo_ota.require(label is not None, "Unexpected OTA label")
    nimo_ota.require(len(image) - nimo_ota.OUTER_SIZE <= CAPACITY, "Image exceeds staging capacity")
    payload = image[nimo_ota.OUTER_SIZE:]
    original = payload[:4] + struct.pack("<I", 1) + payload[8:]
    for name, data in (("original word", original), (label, payload)):
        nimo_ota.require(verify(app, data) == 0, f"Stock verifier rejected {name}")
    for offset in (report["table_crc_offset"], len(image) - 4):
        damaged = bytearray(payload)
        damaged[offset - nimo_ota.OUTER_SIZE] ^= 1
        nimo_ota.require(verify(app, bytes(damaged)) == 16, f"Expected CRC error at file offset {offset}")
    print("PASS: both labels accepted, table and stream CRC errors rejected by stock 1.1.5.1")
    if label == "2.1.6.4":
        check_release(payload, RELEASE.read_bytes())


if __name__ == "__main__":
    main()
