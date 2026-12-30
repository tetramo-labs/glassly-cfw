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
from bases import CURRENT, LEGACY

STACK, HEAP, PAYLOAD, STOP = 0x201F0000, 0x20010000, 0x20000000, 0x201FFFF0
ENTRIES, FILE_BUSINESS = 24, 0x12
QUERY = bytes([0x10, 0, 1, 0])
RECEIVE = {CURRENT: 0x1068EA84, LEGACY: 0x1077634C}
RUNTIME = {CURRENT: (0x104A93BA, 0x1049D198, 0x1097F5BC, 0x10674C00), LEGACY: (0x10760088,)}
# external(Unicorn): it does not decode the Armv8.1-M DLS and LE instructions.
LOOP_START, LOOP_END, LOOP_BODY = 0x1077641C, 0x10776432, 0x10776424
DATA_FILE = {CURRENT: 0x40E20, LEGACY: 0x3D838}


class Link:
    def __init__(self, base):
        self.base = base
        stock = apply_patches.stock_ap_from_cache(base)
        self.spec = apply_patches.load_spec(base)
        self.ap = apply_patches.apply(stock, self.spec)
        self.heap, self.replies, self.messages, self.files = HEAP, [], [], 0
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.ctl_set_cpu_model(UC_CPU_ARM_MAX)
        for address, size in ((build.BASE, 0xA10000), (0x18000000, 0x2000000), (0x20000000, 0x200000)):
            u.mem_map(address, size)
        u.mem_write(build.BASE, self.ap)
        u.mem_write(0x18000000, self.ap[DATA_FILE[base]:DATA_FILE[base] + 0x250000])
        symbols = {r["alias"]: r["address"] & ~1 for r in build.resolve_all(stock, base)}
        for name in ("memalign", "os_get_tick_count", "mallinfo", "rnlink_if_send_payload",
                     "message_processor_register_c_handler", "message_processor_send"):
            self.stub(symbols[name], name)
        for address in RUNTIME[base]:
            self.stub(address, "runtime")

        if base is LEGACY:
            u.hook_add(UC_HOOK_CODE, self.loop, begin=LOOP_START, end=LOOP_END)

    def loop(self, u, address, size, _):
        count = u.reg_read(UC_ARM_REG_LR)
        if address == LOOP_START:
            u.reg_write(UC_ARM_REG_PC, (address + 4) | 1)
        elif address == LOOP_END:
            u.reg_write(UC_ARM_REG_LR, count - 1 if count > 1 else count)
            u.reg_write(UC_ARM_REG_PC, (LOOP_BODY if count > 1 else address + 4) | 1)

    def stub(self, address, name):
        self.u.hook_add(UC_HOOK_CODE, self.service, name, begin=address, end=address)

    def word(self, address):
        return int.from_bytes(self.u.mem_read(address, 4), "little")

    def service(self, u, address, size, name):
        a, b, c = (u.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        result = 0
        if name == "memset":
            u.mem_write(a, bytes([b]) * c)
            result = a
        elif name == "memalign":
            assert a in (4, 8, 16) and 0 < b <= 262144
            result = (self.heap + a - 1) & -a
            self.heap = result + b
        elif name == "rnlink_if_send_payload":
            assert a == 0xF0 and 0 < c <= 191
            self.replies.append(bytes(u.mem_read(b, c)))
        elif name == "message_processor_send":
            release = 0 if self.base is LEGACY else self.base.calls["free"][0]
            assert a == 5 and self.word(b) == 0x54494D47
            assert self.word(b + 8) == len(QUERY) and self.word(b + 20) == release
            self.messages.append(bytes(u.mem_read(self.word(b + 4), len(QUERY))))
        elif name == "file":
            assert a == FILE_BUSINESS and b == PAYLOAD and c == len(QUERY)
            self.files += 1
        u.reg_write(UC_ARM_REG_R0, result)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def run(self, start, end, *args):
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), args):
            self.u.reg_write(register, value)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, end | 1)
        self.u.emu_start(start | 1, end, count=2000000)
        assert self.u.reg_read(UC_ARM_REG_PC) == end and self.u.reg_read(UC_ARM_REG_SP) == STACK

    def receive(self, business, parsed=1):
        self.u.mem_write(PAYLOAD, QUERY)
        self.u.mem_write(STACK, bytes([parsed]))
        self.run(RECEIVE[self.base], STOP, business, PAYLOAD, len(QUERY))

    def fill(self, entries, business):
        stride = self.base.layout["RN_STRIDE"]
        for index in entries:
            entry = self.base.literals["rnlink_registry"][0] + index * stride
            self.u.mem_write(entry + self.base.layout["RN_USED"], b"\1")
            self.u.mem_write(entry + self.base.layout["RN_BUSINESS"], bytes([business]))
        return entry

    def boot(self):
        registry, layout = self.base.literals["rnlink_registry"][0], self.base.layout
        if self.base is CURRENT:
            self.fill(range(ENTRIES), 15)
            entry = self.fill([7], FILE_BUSINESS)
            callback = self.base.literals["launcher_file_callback"][0]
            self.u.mem_write(entry, struct.pack("<I", callback))
            self.stub(callback & ~1, "file")
            return entry
        entry = registry + (ENTRIES - 1) * layout["RN_STRIDE"]
        self.fill(range(ENTRIES - 1), 15)
        launcher, site = self.base.literals["launcher_table"][0], self.base.shim[0]
        for _ in range(2):
            self.u.mem_write(launcher + 24, b"test")
            self.run(site, site + 10)
            assert self.u.reg_read(UC_ARM_REG_R0) == launcher and self.u.reg_read(UC_ARM_REG_R4) == 0
            assert self.word(launcher) == self.base.literals["launcher_callback"][0]
            assert self.word(launcher + 24) == 0
            assert self.word(entry) & 1 and self.u.mem_read(entry + 4, 28) == bytes(28)
            assert self.u.mem_read(entry + layout["RN_BUSINESS"], 1) == b"\xf0"
        return entry


def check_link(base):
    link = Link(base)
    entry = link.boot()
    context = entry + base.layout["RN_SUB"]
    link.receive(0xF0, parsed=0)
    assert not link.replies and not link.messages and link.word(context) == 0
    link.receive(0xF0)
    link.receive(0xF0)
    assert link.word(context) == HEAP and link.word(HEAP) == 0x47494F43
    assert link.messages == [QUERY, QUERY] and len(link.replies) == 4
    for ident, diag in zip(link.replies[::2], link.replies[1::2]):
        assert ident[:2] == bytes([0x11, 27]) and b"GLASSLYCFW-IO/27\0" in ident
        assert ident[12] == 0xFF
        assert diag[:10] == struct.pack("<BBII", 0x15, 1, entry, HEAP)
    if base is CURRENT:
        link.receive(FILE_BUSINESS)
        assert link.files == 1 and len(link.messages) == 2
    print(f"Strix OS {base.version}: business 0xF0 with a full registry, two QUERYs, IDENT, DIAG and message handoff passed")
    return link, link.word(context)


def check_sensors(link, context):
    start = int(link.spec["module_va"], 16)
    build.write_fw_header(build.resolve_all(apply_patches.stock_ap_from_cache(link.base), link.base), link.base)
    blob, funcs = build.compile_blob(str(Path(build.HERE) / "patches_main.c"), start, link.base)
    assert blob == link.ap[start - build.BASE:start - build.BASE + len(blob)], "requires matching clang output"
    transport = []

    def handle(u, address, size, name):
        transport.append(address)
        link.service(u, address, size, name)

    for address in (0x1062DF38, 0x1062DFFC, 0x1062E22C, 0x1097F500):
        link.u.hook_add(UC_HOOK_CODE, handle, "runtime", begin=address, end=address)
    link.stub(0x1081A158, "memset")
    sensors = 0x19721938
    link.u.mem_write(sensors - 8, struct.pack("<Q", 2**33))

    def invoke(action, user):
        link.run(start + funcs["cfw_sensor_" + action], STOP, context, user)

    invoke("acquire", 2)
    invoke("acquire", 4)
    assert link.word(sensors) == 1 and link.word(sensors + 4) == 2
    assert link.word(sensors + 12) == start + funcs["cfw_sensor_cb"] + 1
    assert link.u.mem_read(sensors + 17, 1) == bytes([1])
    sample = struct.pack("<QI9f", 10000, 0, 9.8, 0, 0, 0, 0, 0, 11, 13, 35)
    link.u.mem_write(0x20001000, sample + bytes(24))
    link.run(0x106308D0, STOP, 3, 0x20001000)
    assert link.word(sensors + 20) == 0
    context_bytes = link.heap - context
    compass_raw = struct.pack("<9h", 9800, 0, 0, 0, 0, 0, 1100, 1300, 3500)
    assert compass_raw not in link.u.mem_read(context, context_bytes)
    link.run(start + funcs["cfw_compass_control"], STOP, context, 2)
    link.run(0x106308D0, STOP, 3, 0x20001000)
    assert compass_raw in link.u.mem_read(context, context_bytes)
    link.run(start + funcs["cfw_compass_control"], STOP, context, 0)
    invoke("release", 4)
    assert link.u.mem_read(sensors + 17, 1) == bytes([1])
    invoke("release", 2)
    assert link.u.mem_read(sensors + 17, 3) == bytes([0, 0, 1])
    assert transport.count(0x1062DF38) == transport.count(0x1062DFFC) == 1
    print(f"Strix OS {link.base.version}: sensor registration, dispatch, compass samples and release passed")


if __name__ == "__main__":
    link, context = check_link(CURRENT)
    if "--sensors" in sys.argv:
        check_sensors(link, context)
    check_link(LEGACY)
