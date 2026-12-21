import struct
import sys
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import (
    UC_CPU_ARM_MAX, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP,
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R4,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "patches"))
import apply_patches
import build


def check_link():
    stock = apply_patches.stock_ap_from_cache()
    ap = apply_patches.apply(stock, apply_patches.load_spec())
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    u.ctl_set_cpu_model(UC_CPU_ARM_MAX)
    for address, size in [(build.BASE, 0xA00000), (0x18000000, 0x2000000), (0x20000000, 0x200000)]:
        u.mem_map(address, size)
    u.mem_write(build.BASE, ap)
    u.mem_write(0x18000000, ap[0x40E20:0x291140])
    read, write = u.reg_read, u.reg_write
    stack = 0x201F0000
    heap = 0x20010000
    replies = []
    messages = []
    query = bytes([0x10, 0, 1, 0])

    def word(address):
        return int.from_bytes(u.mem_read(address, 4), "little")

    def service(cpu, address, size, name):
        nonlocal heap
        a, b, c = read(UC_ARM_REG_R0), read(UC_ARM_REG_R1), read(UC_ARM_REG_R2)
        result = 0
        if name == "memset":
            u.mem_write(a, bytes([b]) * c)
            result = a
        elif name == "memalign":
            assert a in (4, 8, 16) and 0 < b <= 262144
            result = (heap + a - 1) & -a
            heap = result + b
        elif name == "rnlink_if_send_payload":
            assert a == 0xF0 and 0 < c <= 191
            replies.append(bytes(u.mem_read(b, c)))
        elif name == "message_processor_send":
            assert a == 5 and word(b) == 0x54494D47
            assert word(b + 8) == len(query) and word(b + 20) == 0
            messages.append(bytes(u.mem_read(word(b + 4), len(query))))
        write(UC_ARM_REG_R0, result)
        write(UC_ARM_REG_PC, read(UC_ARM_REG_LR))

    symbols = {r["alias"]: r["address"] & ~1 for r in build.resolve_all(stock)}
    for name in ("memalign", "os_get_tick_count", "mallinfo", "rnlink_if_send_payload",
                 "message_processor_register_c_handler", "message_processor_send"):
        u.hook_add(UC_HOOK_CODE, service, name, begin=symbols[name], end=symbols[name])
    for address in (0x104A93BA, 0x1049D198, 0x1097F5BC, 0x10674C00):
        u.hook_add(UC_HOOK_CODE, service, "runtime", begin=address, end=address)

    def run(start, end):
        write(UC_ARM_REG_SP, stack)
        write(UC_ARM_REG_LR, end | 1)
        u.emu_start(start | 1, end, count=2000000)
        assert read(UC_ARM_REG_PC) == end and read(UC_ARM_REG_SP) == stack

    registry = build.DATA_LITERALS["rnlink_registry"][0]
    entry = registry + 23 * 48
    for pos in range(registry, entry, 48):
        u.mem_write(pos + 44, bytes([1, 0, 0, 15]))
    launcher = build.DATA_LITERALS["launcher_table"][0]
    u.mem_write(launcher + 24, b"test")
    for _ in range(2):
        run(build.SHIM_SITE, build.SHIM_SITE + 10)
        assert read(UC_ARM_REG_R0) == launcher and read(UC_ARM_REG_R4) == 0
        assert word(launcher) == build.DATA_LITERALS["launcher_callback"][0]
        assert word(launcher + 24) == 0
        assert word(entry) & 1 and u.mem_read(entry + 4, 32) == bytes(32)
        assert word(entry + 44) == 0xF0000001
        write(UC_ARM_REG_R0, 0xF0)
        write(UC_ARM_REG_R1, 0x20000000)
        write(UC_ARM_REG_R2, len(query))
        u.mem_write(0x20000000, query)
        u.mem_write(stack, b"\x01")
        run(0x1068EA84, 0x201FFFF0)
        assert word(entry + 40) == 0
        assert word(entry + 36) == 0x20010000
        assert word(word(entry + 36)) == 0x47494F43
    assert messages == [query, query] and len(replies) == 4
    for ident, diag in zip(replies[::2], replies[1::2]):
        assert ident[:2] == bytes([0x11, 21]) and b"GLASSLYCFW-IO/21\0" in ident
        assert ident[12] == 0xDF
        assert diag[:10] == struct.pack("<BBII", 0x15, 1, entry, word(entry + 36))
    print("ARM registration, two RNLink queries, IDENT, DIAG and message handoff passed")

    if "--sensors" in sys.argv:
        start = int(apply_patches.load_spec()["module_va"], 16)
        blob, funcs = build.compile_blob(str(Path(build.HERE) / "patches_main.c"), start)
        assert blob == ap[start - build.BASE:start - build.BASE + len(blob)], "requires matching clang output"
        transport = []

        def handle(cpu, address, size, name):
            transport.append(address)
            service(cpu, address, size, name)

        for address in (0x1062DF38, 0x1062DFFC, 0x1062E22C, 0x1097F500):
            u.hook_add(UC_HOOK_CODE, handle, "runtime", begin=address, end=address)
        u.hook_add(UC_HOOK_CODE, service, "memset", begin=0x1081A158, end=0x1081A158)
        sensors = 0x19721938
        u.mem_write(sensors - 8, struct.pack("<Q", 2**33))

        def invoke(action, user):
            write(UC_ARM_REG_R0, word(entry + 36))
            write(UC_ARM_REG_R1, user)
            run(start + funcs["cfw_sensor_" + action], 0x201FFFF0)

        invoke("acquire", 2)
        invoke("acquire", 4)
        assert word(sensors) == 1 and word(sensors + 4) == 2
        assert word(sensors + 12) == start + funcs["cfw_sensor_cb"] + 1
        assert u.mem_read(sensors + 17, 1) == bytes([1])
        write(UC_ARM_REG_R0, 3)
        write(UC_ARM_REG_R1, 0x20001000)
        sample = struct.pack("<QI9f", 10000, 0, 9.8, 0, 0, 0, 0, 0, 11, 13, 35)
        u.mem_write(0x20001000, sample + bytes(24))
        run(0x106308D0, 0x201FFFF0)
        assert word(sensors + 20) == 0
        invoke("release", 4)
        assert u.mem_read(sensors + 17, 1) == bytes([1])
        invoke("release", 2)
        assert u.mem_read(sensors + 17, 3) == bytes([0, 0, 1])
        assert transport.count(0x1062DF38) == transport.count(0x1062DFFC) == 1
        print("ARM sensor registration, dispatch and release passed")


if __name__ == "__main__":
    check_link()
