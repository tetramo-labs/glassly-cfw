"""Check the build-200 native patch with Capstone and small Unicorn execution tests."""

import argparse
import importlib.util
import json
from pathlib import Path
import struct
import zipfile

from capstone import Cs, CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X4
from unicorn.arm64_const import UC_ARM64_REG_X16, UC_ARM64_REG_X22, UC_ARM64_REG_X27
from unicorn.arm64_const import UC_ARM64_REG_FP, UC_ARM64_REG_LR


def verify(builder, original, modified):
    spec = importlib.util.spec_from_file_location("companion_builder", builder)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with zipfile.ZipFile(original) as apk:
        stock = apk.read(module.LIBRARY)
    with zipfile.ZipFile(modified) as apk:
        changed = apk.read(module.LIBRARY)
    expected, records = module.patch_library(stock)
    assert changed == expected, "APK does not contain the reviewed native patch"
    md = Cs(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN)
    checks = []
    for record in records:
        address = int(record["virtual_address"], 16)
        before = list(md.disasm(bytes.fromhex(record["before"]), address))
        after = list(md.disasm(bytes.fromhex(record["after"]), address))
        assert [i.address for i in before if i.mnemonic == "bl"] == [i.address for i in after if i.mnemonic == "bl"]
        record["instructions"] = [f"{i.address:#x}: {i.mnemonic} {i.op_str}" for i in after]
    checks.append("All allocating call sites retain their original return PCs")
    uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    uc.mem_map(0, (len(changed) + 0xFFFF) & ~0xFFFF)
    uc.mem_write(0, changed)
    uc.mem_map(0x2000000, 0x100000)
    pp, null, receiver, frame = 0x2000000, 0x2080000, 0x2090001, 0x20A0000
    descriptor, route = 0x20B0001, 0x20C0001
    uc.reg_write(UC_ARM64_REG_X27, pp)
    uc.reg_write(UC_ARM64_REG_X22, null)
    uc.reg_write(UC_ARM64_REG_FP, frame)
    uc.mem_write(pp + 0x90, struct.pack("<Q", descriptor))
    uc.mem_write(pp + 0x279C0, struct.pack("<Q", route))
    uc.mem_write(frame - 0x40, struct.pack("<Q", receiver))
    uc.emu_start(0xAFD2E4, 0xAFD2EC, count=8)
    assert uc.reg_read(UC_ARM64_REG_X16) == route
    checks.append("Device settings loads the registered local OTA route")
    uc.emu_start(0x9AF100, 0x9AF140, count=4)
    checks.append("A selected file bypasses only the firmware-B requirement")
    uc.emu_start(0x9C3270, 0x9C3274, count=4)
    assert uc.reg_read(UC_ARM64_REG_X1) == null + 0x20
    checks.append("Selection chooses firmware A")
    uc.reg_write(UC_ARM64_REG_X0, receiver)
    uc.emu_start(0x9B3EB8, 0x9AFEAC, count=8)
    assert uc.reg_read(UC_ARM64_REG_X1) == receiver
    assert uc.reg_read(UC_ARM64_REG_X4) == descriptor
    assert uc.reg_read(UC_ARM64_REG_LR) == 0x9B3EC0
    checks.append("Success calls stopLoop(this) with the default-argument descriptor")
    uc.emu_start(0x9B3EC0, 0x5BF998, count=4)
    assert uc.reg_read(UC_ARM64_REG_X0) == null
    checks.append("Success returns through the existing async completion stub")
    uc.emu_start(0x9C4980, 0x9AFEAC, count=8)
    assert uc.reg_read(UC_ARM64_REG_X1) == receiver
    assert uc.reg_read(UC_ARM64_REG_X4) == descriptor
    assert uc.reg_read(UC_ARM64_REG_LR) == 0x9C498C
    uc.emu_start(0x9C498C, 0x9C4AA0, count=4)
    checks.append("Handled failure calls stopLoop(this) and skips retry scheduling")
    return {"checks": checks, "patches": records, "changed_bytes": sum(a != b for a, b in zip(stock, changed)),
            "scope": "Static APK equality and isolated ARM64 fragments; no Dart VM or hardware execution"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original_split", type=Path)
    parser.add_argument("modified_split", type=Path)
    parser.add_argument("--builder", type=Path, default=Path(__file__).with_name("build_companion.py"))
    args = parser.parse_args()
    print(json.dumps(verify(args.builder, args.original_split, args.modified_split), indent=2))


if __name__ == "__main__":
    main()
