#!/usr/bin/env python3
"""Run the linked GLASSLYCFW RV32 blob under Unicorn with mocked stock calls.

Executes the actual machine code from a build_runtime.py output directory:
the router gate, glassly_command, the UI-task jobs, the scene pump and the
flush gate. Every stock entry point the runtime binds is a hooked `ret` that a
Python mock answers: the heap is a real arena, gui_post_async queues the job
for a separate UI-task stack, the critical section, display mutex, panel,
clock and LVGL timer are mocks too. The repacked OTA application is mapped directly: built-in text calls the stock font's
get_glyph_dsc, which runs for real over the stock font tables.

Strict like the device (Unicorn itself would accept all of these):
  - instructions outside RV32IMC trap (the NIMO core has no A extension),
  - misaligned halfword/word loads and stores trap,
  - every data access must fall in a region the runtime owns: its RAM block
    and breadcrumbs, the few stock flags it reads or refreshes, a live heap
    allocation, the current task's stack, the request payload and the stock
    font tables (read-only);
    anything else, including a freed allocation, is an access fault.
A trap raises DeviceFault: on the glasses it is a reset. The run also records
the peak stack depth per task and every multi-byte read of packet bytes.

The hardware step list (tests/hardware/steps-<revision>.json) replays in
order with the payloads the Mac harness sends and a constrained heap (measured on 1.1.5.1,
estimated on 1.1.6.4). This checks the compiled code
and the gates' register contracts, not the stock firmware or a device. Run
with the Unicorn venv (~/dev/glassly-memomind-one-cfw/.tools/rv32-tests-venv).
"""
import argparse
import functools
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
import zlib

import unicorn as u
from unicorn import riscv_const as r

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import nimo_ota  # noqa: E402
import runtime_scan  # noqa: E402
import scene_packets  # noqa: E402

TOOLS = ROOT / ".tools/riscv-toolchain/xpack-riscv-none-elf-gcc-15.2.0-1/bin"
LOAD = 0x041B4020
RAM, RAM_SIZE = 0x02000000, 0x00100000
HEAP, HEAP_SIZE = 0x03000000, 0x00200000
SCRATCH = 0x03E00000
PAYLOAD_AREA = (SCRATCH, SCRATCH + 0x10000)
PAYLOAD = SCRATCH + 0x1004
UI_STACK = (0x03E78000, 0x03E80000)
UI_TOP = UI_STACK[1] - 576
ROUTER_STACK = (0x03EF0000, 0x03F00000)
STACK_TOP = ROUTER_STACK[1]
RETURN = 0x05000000
FAKE_FLUSH = 0x05001000
MUTEX, SCREEN, TIMER, LIGHT_TIMER, POWER_TIMER = 0x02090000, 0x02090100, 0x02090200, 0x02090300, 0x02090500
SETTINGS, HEAD_UP_DISPLAY = 0x02090400, 39
LIGHT_RELAY = 0x7E2D
W, H, STRIDE = 540, 280, 270
FB_BYTES = 0x12750
HW_LARGEST_GAP = 194_520 - 190_020
STAGES = ["idle", "router", "posted", "dispatch", "render", "present", "reply", "done", "tick"]
RESULTS = []
EVIDENCE = {}


class Debug1151:
    IMAGE = "ota-1.1.5.1-20261027111705-8e6f7a-vendor-app.bin"
    IMU_OFFSET = 556
    UI_FRAME = 128
    UI_SAVES = ((120, 8), (116, 9), (108, 19))
    FONT = 0x0431EE44
    FONT_TABLES = (0x0431B0B8, 0x0431EEE4)
    LIT, BLANK, LEFT, DISPLAY_ON = 0x02011A3A, 0x02012A38, 0x02011B18, 0x02011FA6
    PANEL_UP, PANEL_BRIGHTNESS = 0x020121BE, 0x0201198E
    ROUTER_UNROUTED, ROUTER_EPILOGUE = 0x0426E036, 0x0426E112
    KICK_REJOIN, KICK_TAIL = 0x041F7044, 0x041F705C
    KICK_FLAG = 0x02011FA5
    UI_DISPATCH_REJOIN = 0x04208DDA
    ANCS_WHITELIST_REJOIN = 0x042767D8
    ANCS_INTAKE_RETURN = 0x0427400E
    GP = 0x02011B20
    FB = 0x0202F064
    FB_BACK, FB_FRONT = 0x020120FB, 0x0201198A
    STOCK = {
        "peer_ui": 0x041FC078, "send_response": 0x0426E2D6, "is_master": 0x041FC24E, "gui_post_async": 0x04206CF2,
        "malloc": 0x041FA772, "free": 0x041FA784, "heap_free": 0x042F7AEA, "heap_largest": 0x042F7A38,
        "now_ms": 0x041FA73C, "display_mutex": 0x041FC706, "os_lock": 0x0200ED06, "os_unlock": 0x0200ED7E,
        "panel_flush": 0x04200DB2, "set_brightness": 0x041FEC90, "repaint_all": 0x041FE71A,
        "cancel_auto_off": 0x04268164, "lv_screen_active": 0x0424143C, "lv_obj_invalidate": 0x04233F3A,
        "lv_timer_create": 0x0423F7F8, "lv_timer_delete": 0x0423F89E,
        "critical_enter": 0x041FA74E, "critical_exit": 0x041FA760, "ancs_intake": 0x0428C846,
        "head_callback": 0x041FAECA, "still_reset": 0x04277B18, "imu_copy": 0x0422C3A4,
        "light_read": 0x041FF79C, "light_power": 0x041FAF7E, "display_wake": 0x04269DE2,
    }
    LIGHT_POWERED, LIGHT_WANTED, LIGHT_FACTORY = 0x0201221F, 0x02012A77, 0x02012E5A
    HW_HEAP_FREE = 194_520


class Release1164:
    IMAGE = "ota-1.1.6.4-20261211221840-db4148.bin"
    IMU_OFFSET = 564
    UI_FRAME = 416
    UI_SAVES = ((408, 8), (404, 9))
    FONT = 0x04363574
    FONT_TABLES = (0x0435F7E8, 0x04363614)
    LIT, BLANK, LEFT, DISPLAY_ON = 0x02012154, 0x02013554, 0x02012258, 0x0201288A
    PANEL_UP, PANEL_BRIGHTNESS = 0x02012BA2, 0x020120AA
    ROUTER_UNROUTED, ROUTER_EPILOGUE = 0x0428C5B4, 0x0428C68C
    KICK_REJOIN, KICK_TAIL = 0x042059E0, 0x042059F8
    KICK_FLAG = 0x02012889
    UI_DISPATCH_REJOIN = 0x0421C386
    ANCS_WHITELIST_REJOIN = 0x0429EAFA
    ANCS_INTAKE_RETURN = 0x0429C33C
    GP = 0x02012128
    FB = 0x020358C4
    FB_BACK, FB_FRONT = 0x02012A77, 0x020120A6
    STOCK = {
        "peer_ui": 0x0420C0C6, "send_response": 0x0428C88C, "is_master": 0x0420C296, "gui_post_async": 0x042198BC,
        "malloc": 0x04209522, "free": 0x04209534, "heap_free": 0x0433B49A, "heap_largest": 0x0433B3E8,
        "now_ms": 0x042094EC, "display_mutex": 0x0420C8D2, "os_lock": 0x0420C91E, "os_unlock": 0x0420C946,
        "panel_flush": 0x042126AA, "set_brightness": 0x0420FB50, "repaint_all": 0x0420F470,
        "cancel_auto_off": 0x042843E0, "lv_screen_active": 0x0426275C, "lv_obj_invalidate": 0x04253F8E,
        "lv_timer_create": 0x04260B18, "lv_timer_delete": 0x04260BBE,
        "critical_enter": 0x042094FE, "critical_exit": 0x04209510, "ancs_intake": 0x042D0B7C,
        "head_callback": 0x0420A128, "still_reset": 0x042A02F8, "imu_copy": 0x0424B214,
        "light_read": 0x0420AA80, "light_power": 0x0420A930, "display_wake": 0x04286138,
        "settings": 0x041F4A6A, "display_off": 0x04204F2A, "app_post": 0x041FFE70, "app_event": 0x041DACE6,
    }
    POWER_STATE = 0x0200FB00
    LIGHT_POWERED, LIGHT_WANTED, LIGHT_FACTORY = 0x02012C07, 0x02013593, 0x02013AAE
    HW_HEAP_FREE = 194_520 - 67_664


class DeviceFault(Exception):
    """What the core would trap on; the glasses reset."""


def check(condition, message):
    if not condition:
        raise AssertionError(message)


@functools.lru_cache(maxsize=1)
def stock_body():
    path = ROOT / "captures/firmware" / hw.IMAGE
    check(path.is_file(), f"{path} is required: built-in text runs the stock glyph code over its font tables")
    _, streams = nimo_ota.unpack_ota(path.read_bytes())
    app = next(s for s in streams if s["info"].get("partition_type") == 0x20)
    return bytes(app["raw"][32:])


@functools.lru_cache(maxsize=1)
def application(build):
    report = json.loads((build / "build.json").read_text())
    image = image_path.read_bytes()
    check(nimo_ota.sha(image) == report["output_sha256"], "OTA differs from build report")
    _, streams = nimo_ota.unpack_ota(image)
    return next(s["raw"][32:] for s in streams if s["info"].get("partition_type") == 0x20)


def readelf(build):
    path = build / "symbols.txt"
    if path.is_file():
        return path.read_text()
    return subprocess.run([str(TOOLS / "riscv-none-elf-readelf"), "-sW", str(build / "runtime.elf")],
                          check=True, capture_output=True, text=True).stdout


class Machine:
    def __init__(self, build, left=True, heap_free=400 * 1024, largest_gap=0, payload=PAYLOAD,
                 crumbs=None, isa_traps=True):
        report = json.loads((build / "build.json").read_text())
        self.report = report
        self.master = True
        self.peer = []
        self.peer_error = 0
        self.revision = report["revision"]
        self.symbols = {k: int(v, 16) for k, v in report["symbols"].items()}
        self.ram_block = tuple(int(v, 16) for v in report["ram_block"])
        self.crumbs = tuple(int(v, 16) for v in report.get("crumbs", ["0x0", "0x0"]))
        blob = (build / "runtime.bin").read_bytes()
        origin = int(report["runtime_origin"], 16)
        self.blob = (origin, origin + len(blob))
        self.uc = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV32)
        body = application(build)
        body_page = LOAD & ~0xFFF
        end_page = (LOAD + len(body) + 0xFFF) & ~0xFFF
        check(body[origin - LOAD:origin - LOAD + len(blob)] == blob, "runtime differs from OTA")
        self.uc.mem_map(body_page, end_page - body_page, u.UC_PROT_READ | u.UC_PROT_EXEC)
        self.uc.mem_write(LOAD, body)
        stops = [hw.ROUTER_UNROUTED, hw.ROUTER_EPILOGUE, hw.KICK_REJOIN, hw.KICK_TAIL, hw.UI_DISPATCH_REJOIN, hw.ANCS_WHITELIST_REJOIN,
                 hw.ANCS_INTAKE_RETURN]
        self.hook_returns = [int(h["returns"], 16) for h in report["hooks"] if h["name"] == "head-up-display-setting"]
        stops += self.hook_returns
        pages = sorted({a & ~0xFFF for a in [*hw.STOCK.values(), *stops]} - {RAM & ~0xFFF})
        for page in pages:
            if not RAM <= page < RAM + RAM_SIZE and not body_page <= page < end_page:
                self.uc.mem_map(page, 0x1000, u.UC_PROT_READ | u.UC_PROT_EXEC)
        self.uc.mem_map(RAM, RAM_SIZE, u.UC_PROT_READ | u.UC_PROT_WRITE | u.UC_PROT_EXEC)
        self.uc.mem_map(HEAP, HEAP_SIZE, u.UC_PROT_READ | u.UC_PROT_WRITE)
        self.uc.mem_map(SCRATCH, STACK_TOP - SCRATCH, u.UC_PROT_READ | u.UC_PROT_WRITE)
        self.uc.mem_map(RETURN, 0x2000, u.UC_PROT_READ | u.UC_PROT_EXEC)
        ret = struct.pack("<I", 0x00008067)
        self.by_address = {}
        for name, address in hw.STOCK.items():
            self.uc.mem_write(address, ret)
            self.by_address[address] = name
        for address in (RETURN, FAKE_FLUSH, *stops):
            self.uc.mem_write(address, ret)
        self.uc.mem_write(hw.FB, bytes([0x3C]) * FB_BYTES + bytes([0x5A]) * FB_BYTES)
        self.uc.mem_write(hw.FB_FRONT, b"\x00")
        self.uc.mem_write(hw.FB_BACK, b"\x01")
        self.uc.mem_write(hw.LEFT, bytes([1 if left else 0]))
        self.uc.mem_write(hw.DISPLAY_ON, b"\x01")
        self.uc.mem_write(hw.PANEL_UP, b"\x01")
        self.uc.mem_write(hw.PANEL_BRIGHTNESS, struct.pack("<H", 4))
        self.uc.mem_write(hw.BLANK, struct.pack("<I", 5))
        if crumbs is not None:
            self.uc.mem_write(self.crumbs[0], crumbs)
        self.replies, self.queue, self.flushes, self.calls = [], [], [], []
        self.flush_ms, self.flush_times = 0, []
        self.stock_args = []
        self.left, self.light_timer_fn, self.light_period, self.lux, self.light_error = left, None, 0, 0, 0
        self.allocations, self.freed, self.lock_depth, self.now = {}, [], 0, 5000
        self.wakes, self.display_offs, self.power_timer_fn = 0, 0, None
        self.heap_next, self.heap_base_free, self.largest_gap = HEAP + 4, heap_free, largest_gap
        self.timer_fn, self.fake_flush_calls, self.stopped_at = None, [], None
        self.in_light_tick = False
        self.critical, self.payload, self.payload_len, self.jobs = 0, payload, 0, {}
        self.context, self.depth, self.wide_packet_reads = "router", {}, {}
        self.fault_hook = None
        self.allowed = [
            (self.ram_block[0], self.ram_block[1], True), (self.crumbs[0], self.crumbs[1], True),
            (hw.LIT, hw.LIT + 1, True), (hw.BLANK, hw.BLANK + 4, True), (hw.LEFT, hw.LEFT + 1, False),
            (hw.DISPLAY_ON, hw.DISPLAY_ON + 1, False), (hw.PANEL_UP, hw.PANEL_UP + 1, False),
            (hw.PANEL_BRIGHTNESS, hw.PANEL_BRIGHTNESS + 2, False), (hw.KICK_FLAG, hw.KICK_FLAG + 1, False),
            (hw.FB_BACK, hw.FB_BACK + 1, True), (hw.FB_FRONT, hw.FB_FRONT + 1, True),
            (hw.LIGHT_POWERED, hw.LIGHT_POWERED + 1, False), (hw.LIGHT_WANTED, hw.LIGHT_WANTED + 1, False),
            (hw.LIGHT_FACTORY, hw.LIGHT_FACTORY + 1, False),
            (hw.FB, hw.FB + FB_BYTES, True), (hw.FB + FB_BYTES, hw.FB + 2 * FB_BYTES, False),
            (SETTINGS + HEAD_UP_DISPLAY, SETTINGS + HEAD_UP_DISPLAY + 1, False)]
        if self.revision >= 21:
            self.allowed.append((hw.POWER_STATE, hw.POWER_STATE + 4, False))
            self.uc.mem_write(hw.POWER_STATE, struct.pack("<I", 1))
        self.tick_ms = 10
        for address in [*hw.STOCK.values(), RETURN, FAKE_FLUSH, *stops]:
            self.uc.hook_add(u.UC_HOOK_CODE, self.stub, begin=address, end=address)
        funcs = runtime_scan.parse_listing((build / "runtime.asm").read_text(),
                                           runtime_scan.code_ranges(readelf(build)))
        self.isa = runtime_scan.isa_violations(funcs)
        for row in self.isa if isa_traps else []:
            a = int(row["address"], 16)
            self.uc.hook_add(u.UC_HOOK_CODE, self.illegal, user_data=row, begin=a, end=a)
        self.uc.hook_add(u.UC_HOOK_MEM_READ | u.UC_HOOK_MEM_WRITE, self.access)
        self.uc.hook_add(u.UC_HOOK_BLOCK, self.block)
        self.uc.hook_add(u.UC_HOOK_MEM_INVALID, self.invalid)

    def reg(self, x):
        return self.uc.reg_read(getattr(r, f"UC_RISCV_REG_X{x}"))

    def set(self, x, value):
        self.uc.reg_write(getattr(r, f"UC_RISCV_REG_X{x}"), value & 0xFFFFFFFF)

    def u8(self, address):
        return self.uc.mem_read(address, 1)[0]

    def u32(self, address):
        return struct.unpack("<I", self.uc.mem_read(address, 4))[0]

    def pc(self):
        return self.uc.reg_read(r.UC_RISCV_REG_PC)

    def where(self, pc=None):
        pc = self.pc() if pc is None else pc
        best = max(((a, n) for n, a in self.symbols.items() if a <= pc), default=(0, "?"))
        return f"{pc:#x} <{best[1]}+{pc - best[0]:#x}>"

    def fault(self, kind, detail):
        raise DeviceFault(f"{kind}: {detail} at {self.where()} ({self.context} task)")

    def illegal(self, uc, address, size, row):
        self.fault("illegal instruction", f"{row['insn']} (not RV32IMC)")

    def invalid(self, uc, access, address, size, value, data):
        self.fault("access fault", f"unmapped access {access} at {address:#x}+{size}")

    def block(self, uc, address, size, data):
        sp = self.reg(2)
        if sp < self.min_sp:
            self.min_sp = sp

    def stack_window(self):
        return UI_STACK if self.context == "ui" else ROUTER_STACK

    def access(self, uc, access, address, size, value, data):
        write = access == u.UC_MEM_WRITE
        what = f"{'store' if write else 'load'} of {size} B at {address:#x}"
        if size > 1 and address % size:
            self.fault("misaligned", what)
        end = address + size
        if RAM <= address < RAM + RAM_SIZE:
            for lo, hi, writable in self.allowed:
                if lo <= address and end <= hi and (writable or not write):
                    return
            self.fault("stock RAM", what)
        elif HEAP <= address < HEAP + HEAP_SIZE:
            for start, length in self.allocations.items():
                if start <= address and end <= start + length:
                    if not write and size > 1:
                        for lo, hi in self.jobs.values():
                            if lo <= address < hi:
                                self.wide_packet_reads[self.where()] = size
                    return
            freed = any(s <= address < s + n for s, n in self.freed)
            self.fault("heap", f"{what} outside a live allocation{' (freed)' if freed else ''}")
        elif PAYLOAD_AREA[0] <= address < PAYLOAD_AREA[1]:
            if write:
                self.fault("payload", f"{what}: the request buffer is the router's")
            if size > 1 and self.payload <= address < self.payload + self.payload_len:
                self.wide_packet_reads[self.where()] = size
        elif SCRATCH <= address < STACK_TOP:
            lo, hi = self.stack_window()
            if not (lo <= address and end <= hi):
                self.fault("stack", f"{what} outside the {self.context} task's stack")
            if address < self.min_sp:
                self.min_sp = address
        elif not ((self.blob[0] <= address < self.blob[1] or hw.FONT_TABLES[0] <= address and end <= hw.FONT_TABLES[1])
                  and not write):
            self.fault("access fault", what)

    def heap_free(self):
        return max(0, self.heap_base_free - sum(n + 8 for n in self.allocations.values()))

    def stub(self, uc, address, size, data):
        if address in (RETURN, hw.ROUTER_UNROUTED, hw.ROUTER_EPILOGUE, hw.KICK_REJOIN, hw.KICK_TAIL, hw.UI_DISPATCH_REJOIN):
            self.stopped_at = address
            uc.emu_stop()
            return
        if address == FAKE_FLUSH:
            self.fake_flush_calls.append([self.reg(x) for x in (10, 11, 12, 13, 14)])
            self.set(10, 0x55)
            return
        name = self.by_address.get(address)
        if name is None:
            return
        a = [self.reg(x) for x in (10, 11, 12, 13, 14)]
        self.calls.append(name)
        if self.critical and name != "critical_exit":
            self.fault("critical section", f"{name} called with interrupts masked")
        if self.fault_hook:
            self.fault_hook(self, name, a)
        result = 0
        if name == "send_response":
            check(a[3] <= 590, f"reply of {a[3]} B overflows build_response")
            self.replies.append((a[0], a[1], bytes(self.uc.mem_read(a[2], a[3]))))
        elif name == "peer_ui":
            check(a[2] <= 512, "peer UI payload overflow")
            if not self.peer_error:
                self.peer.append((a[0], bytes(self.uc.mem_read(a[1], a[2]))))
            result = self.peer_error
        elif name == "is_master":
            result = int(self.master)
        elif name == "gui_post_async":
            self.queue.append((a[0], a[1]))
            if a[0] == self.symbols.get("nimo_ui_scene") and a[1] in self.allocations:
                length = self.u32(a[1])
                start = a[1] + self.allocations[a[1]] - length
                self.jobs[a[1]] = (start, start + length)
            result = 1
        elif name == "malloc":
            size = a[0]
            if size and size + 8 <= self.heap_free() - self.largest_gap and \
                    self.heap_next + size + 8 <= HEAP + HEAP_SIZE:
                result = self.heap_next
                self.allocations[result] = size
                self.uc.mem_write(result, b"\xa5" * size)
                self.heap_next = (result + size + 8 + 7) // 8 * 8 + 4
        elif name == "free":
            check(a[0] in self.allocations, f"free of {a[0]:#x} not allocated")
            self.uc.mem_write(a[0], b"\xdd" * self.allocations[a[0]])
            self.freed.append((a[0], self.allocations.pop(a[0])))
            self.jobs.pop(a[0], None)
        elif name == "heap_free":
            result = self.heap_free()
        elif name == "heap_largest":
            result = max(0, self.heap_free() - self.largest_gap)
        elif name == "now_ms":
            result = self.now
        elif name == "display_mutex":
            result = MUTEX
        elif name == "os_lock":
            check(a[0] == MUTEX and self.lock_depth == 0, "display mutex nested or wrong")
            self.lock_depth = 1
        elif name == "os_unlock":
            check(a[0] == MUTEX and self.lock_depth == 1, "display mutex not held")
            self.lock_depth = 0
        elif name == "panel_flush":
            check(self.lock_depth == 1 and a[1] == 0 and a[3] == W, "flush outside the mutex or bad x/w")
            check(0 < a[4] and a[2] + a[4] <= H, f"flush rows {a[2]}+{a[4]}")
            rows = bytes(self.uc.mem_read(a[0] + a[2] * STRIDE, a[4] * STRIDE))
            if self.u8(hw.PANEL_UP):
                self.flushes.append((a[2], a[4], a[0], rows))
                self.flush_times.append(self.now)
            self.now += self.flush_ms
        elif name == "set_brightness":
            if a[0] <= 32:
                self.uc.mem_write(hw.PANEL_BRIGHTNESS, struct.pack("<H", a[0]))
            else:
                result = 1
        elif name == "lv_screen_active":
            result = SCREEN
        elif name == "lv_obj_invalidate":
            check(a[0] == SCREEN, "invalidate of a non-screen object")
        elif name == "lv_timer_create" and a[0] == self.symbols.get("light_tick"):
            check(self.context == "ui" and self.light_timer_fn is None and 200 <= a[1] <= 5000 and a[2] == 0,
                  f"light timer off the UI task, duplicate or period {a[1]}")
            self.light_timer_fn, self.light_period = a[0], a[1]
            result = LIGHT_TIMER
        elif name == "lv_timer_create" and a[0] == self.symbols.get("watch_power_off"):
            check(self.context == "ui" and self.power_timer_fn is None and a[1] == 50 and a[2] == 0,
                  f"power-off timer off the UI task, duplicate or period {a[1]}")
            self.power_timer_fn = a[0]
            result = POWER_TIMER
        elif name == "lv_timer_create":
            check(a[1] in (10, 100) and self.timer_fn is None, "pump timer period or duplicate")
            self.timer_fn = a[0]
            result = TIMER
        elif name == "lv_timer_delete" and a[0] == LIGHT_TIMER:
            check(self.context == "ui" and self.light_timer_fn is not None and not self.in_light_tick,
                  "light timer deleted off the UI task, twice or from its own callback")
            self.light_timer_fn = None
        elif name == "lv_timer_delete" and a[0] == POWER_TIMER:
            check(self.context == "ui" and self.power_timer_fn is not None, "power-off timer deleted twice or off the UI task")
            self.power_timer_fn = None
        elif name == "lv_timer_delete":
            check(a[0] == TIMER, "deleting an unknown timer")
            self.timer_fn = None
        elif name == "light_read":
            lo, hi = self.stack_window()
            check(a[0] % 2 == 0 and lo <= a[0] < hi, f"lux pointer {a[0]:#x} is not an aligned stack slot")
            if self.u8(hw.LIGHT_POWERED) and not self.light_error:
                self.uc.mem_write(a[0], struct.pack("<H", self.lux))
            else:
                result = 1
        elif name == "light_power":
            if self.left and self.light_error:
                result = 0xFFFFFFFF
            elif self.left:
                self.uc.mem_write(hw.LIGHT_POWERED, bytes([1 if a[0] else 0]))
            self.stock_args.append((name, a[0], 0))
        elif name == "display_wake":
            check(self.context == "ui" and self.lock_depth == 0, "display wake off the UI task or under the display mutex")
            self.uc.mem_write(hw.DISPLAY_ON, b"\x01")
            self.wakes += 1
        elif name == "display_off":
            check(self.context == "ui" and self.lock_depth == 0, "display off off the UI task or under the display mutex")
            self.uc.mem_write(hw.DISPLAY_ON, b"\0")
            self.display_offs += 1
        elif name == "app_post":
            check(a[0] == 1 and a[2] == 0 and a[3] == 0, f"app message {a[:4]}")
            self.stock_args.append((name, a[0], a[1]))
        elif name == "app_event":
            self.stock_args.append((name, a[0], 0))
        elif name in ("head_callback", "imu_copy"):
            self.stock_args.append((name, a[0], a[1]))
        elif name == "settings":
            result = SETTINGS
        elif name == "critical_enter":
            self.critical += 1
        elif name == "critical_exit":
            check(self.critical > 0, "critical section exit without enter (stock asserts)")
            self.critical -= 1
        self.set(10, result)

    def call(self, function, *args, regs=None, until=RETURN, context="router", label=None):
        for i, value in enumerate(args):
            self.set(10 + i, value)
        for x, value in (regs or {}).items():
            self.set(x, value)
        top = UI_TOP if context == "ui" else STACK_TOP
        self.context, self.min_sp = context, top
        self.set(1, RETURN)
        self.set(2, top)
        self.stopped_at = None
        self.uc.emu_start(function, until, count=50_000_000)
        pc = self.pc()
        if pc in (RETURN, hw.ROUTER_UNROUTED, hw.ROUTER_EPILOGUE, hw.KICK_REJOIN, hw.KICK_TAIL, hw.UI_DISPATCH_REJOIN,
                  hw.ANCS_WHITELIST_REJOIN, hw.ANCS_INTAKE_RETURN, *self.hook_returns):
            self.stopped_at = pc
        check(self.stopped_at is not None, f"call to {function:#x} did not return (pc {pc:#x})")
        check(self.critical == 0, "returned inside a critical section")
        label = label or next((n for n, a in self.symbols.items() if a == function), hex(function))
        used = top - self.min_sp
        self.depth[f"{context}:{label}"] = max(self.depth.get(f"{context}:{label}", 0), used)
        return self.reg(10)

    def run_ui(self):
        while self.queue:
            fn, arg = self.queue.pop(0)
            self.call(fn, arg, context="ui")

    def command(self, key, payload=b"", run_ui=True, silent=False):
        """One 0x7E request through the router. silent: the caller reads no reply (on the glasses the
        stock send_response drops a slave's; this mock records every call)."""
        self.payload_len = len(payload)
        self.uc.mem_write(self.payload, payload or b"\0")
        before = len(self.replies)
        check(self.call(self.symbols["glassly_command"], 0x7E, key, self.payload, len(payload)) == 1, "not handled")
        self.payload_len = 0
        if run_ui:
            self.run_ui()
        replies = [rep for rep in self.replies[before:] if rep[1] == key]
        if silent:
            return None
        check(replies, f"no reply to key {key:#x}")
        return replies[0]

    def tick(self):
        self.now += self.tick_ms
        if self.timer_fn:
            self.call(self.timer_fn, TIMER, context="ui", label="pump")

    def hold(self, seconds):
        for _ in range(int(seconds * 1000 / self.tick_ms)):
            self.tick()
        self.run_ui()

    def light_tick(self, lux=None):
        """The light sampler's LVGL timer firing once on the UI task, then the UI queue."""
        check(self.light_timer_fn is not None, "no light timer to fire")
        if lux is not None:
            self.lux = lux
        self.now += self.light_period
        before = len(self.replies)
        self.in_light_tick = True
        self.call(self.light_timer_fn, LIGHT_TIMER, context="ui", label="light")
        self.in_light_tick = False
        self.run_ui()
        return self.replies[before:]

    def head(self, up):
        """The accelerometer drain's detector result reaching the head gate."""
        before = len(self.replies)
        self.call(self.symbols["glassly_head_gate"], regs={10: int(up)}, label="head")
        check(self.stopped_at == RETURN, "head gate returns to the drain")
        self.run_ui()
        return self.replies[before:]

    def imu(self, count):
        """One FIFO drain: count stock 7 x int16 records and the drain's saved count."""
        records = b"".join(struct.pack("<7h", 100 * i, -50 * i, 8196, 1, 2, 3, 4) for i in range(count))
        self.uc.mem_write(PAYLOAD, records)
        frame = PAYLOAD + 0x800
        self.uc.mem_write(frame - hw.IMU_OFFSET, struct.pack("<H", count))
        before = len(self.replies)
        self.call(self.symbols["glassly_imu_gate"], regs={10: PAYLOAD, 11: count, 8: frame}, label="imu")
        check(self.stopped_at == RETURN and self.reg(11) == count, "IMU gate replays the count reload")
        self.run_ui()
        return self.replies[before:]

    def touch(self, message, param):
        """The stock UI dispatcher receiving a touch message: the input gate's view."""
        self.uc.mem_write(self.payload, param)
        self.payload_len = len(param)
        before = len(self.replies)
        self.call(self.symbols["glassly_input_gate"], message, self.payload, len(param), context="ui",
                  until=hw.UI_DISPATCH_REJOIN)
        self.payload_len = 0
        return self.stopped_at, self.replies[before:]

    def status(self):
        return json.loads(self.command(0x04)[2][1:].decode())

    def crumb_bytes(self):
        return bytes(self.uc.mem_read(self.crumbs[0], self.crumbs[1] - self.crumbs[0]))


def pixel(rows, row0, x, y):
    byte = rows[(y - row0) * STRIDE + x // 2]
    return byte & 15 if x & 1 else byte >> 4


def test(name):
    def wrap(fn):
        def run(build):
            fn(build)
            RESULTS.append(name)
            print(f"passed: {name}")
        run.__name__ = fn.__name__
        return run
    return wrap


def subset(expected, actual):
    if isinstance(expected, dict):
        return isinstance(actual, dict) and all(k in actual and subset(v, actual[k]) for k, v in expected.items())
    return expected == actual


def step_payload(step):
    if "payload_file" not in step:
        return bytes.fromhex(step.get("payload_hex", ""))
    name = Path(step["payload_file"]).name
    generated = scene_packets.demo() if name == "demo-geometry.bin" else \
        {**scene_packets.retained(), **scene_packets.cues(), **scene_packets.text()}[name]
    path = ROOT / step["payload_file"]
    if path.is_file():
        check(path.read_bytes() == generated, f"{path} differs from scripts/scene_packets.py")
    return generated


def run_steps(m, steps, upto=None, log=None):
    """Replays hardware steps in order; returns {step: reply}."""
    out = {}
    for step in steps:
        if upto is not None and step["step"] > upto:
            break
        check(step["cmd"] == "7e", "only 0x7E steps replay here")
        key = int(step["key"], 16)
        if step.get("emulate_head") is not None:
            sent = m.head(step["emulate_head"]["up"])
            matching = [rep for rep in sent if rep[1] == key]
            check(matching, f"step {step['step']}: no head notification")
            cmd, rkey, data = matching[0]
        elif step.get("emulate_imu") is not None:
            sent = m.imu(step["emulate_imu"]["count"])
            matching = [rep for rep in sent if rep[1] == key]
            check(matching, f"step {step['step']}: no IMU notification")
            cmd, rkey, data = matching[0]
        elif step.get("await"):
            touch = step["emulate_input"]
            stopped, sent = m.touch(touch["id"], bytes.fromhex(touch["param_hex"]))
            matching = [rep for rep in sent if rep[1] == key]
            check(stopped == RETURN and matching, f"step {step['step']}: the touch reached the stock dispatcher")
            cmd, rkey, data = matching[0]
        else:
            cmd, rkey, data = m.command(key, step_payload(step))
        out[step["step"]] = data
        where = f"step {step['step']} ({step['title']})"
        if "expect_status" in step:
            check(data[0] == step["expect_status"], f"{where}: status {data[0]}")
        expected = step.get("expect_reply_hex")
        if expected is not None and not (key == 0x25 and expected[-2:] != data.hex()[-2:]):
            check(data.hex() == expected, f"{where}: reply {data.hex()}")
        if "expect_reply_prefix_hex" in step:
            check(data.hex().startswith(step["expect_reply_prefix_hex"]), f"{where}: reply {data.hex()}")
        if "expect_json" in step:
            actual = json.loads(data[1:].decode())
            check(subset(step["expect_json"], actual), f"{where}: JSON {actual}")
        if log is not None:
            log.append({"step": step["step"], "reply": data[1:].decode() if data[1:2] == b"{" else data.hex(),
                        "heap_free": m.heap_free()})
        m.hold(step.get("hold_seconds", 0))
    return out


def steps_file(revision):
    return json.loads((ROOT / "tests/hardware" / f"steps-{revision}.json").read_text())


@test("identity, echo and the 1200-byte checksum from the router handler")
def test_plain(build):
    m = Machine(build)
    cmd, key, data = m.command(0x01)
    identity = json.loads(data[1:].decode())
    check(identity["base"] == hw.IMAGE.split("-")[1], identity)
    check(data[0] == 0 and identity["version"] == f"GLASSLYCFW/{m.revision}" and identity["eye"] == "left", identity)
    check(m.command(0x02, b"abc")[2] == b"\0abc", "echo")
    chunk = bytes((i * 7 + 3) & 255 for i in range(1200))
    reply = m.command(0x03, chunk)[2]
    check(reply == b"\0" + struct.pack("<II", 1200, zlib.crc32(chunk)), f"checksum {reply.hex()}")
    status = json.loads(m.command(0x04)[2][1:].decode())
    check(status["owned"] == 0 and status["commands"] == 4, status)


@test("router gate: 0x7E leaves through the epilogue, others replay the hooked bytes")
def test_router_gate(build):
    m = Machine(build)
    gate = m.symbols["glassly_router_gate"]
    m.uc.mem_write(PAYLOAD, b"\0")
    saved = {x: 0x1000 + x for x in (8, 19, 22, 23, 24, 25, 26, 27)}
    m.call(gate, regs={9: 0x7E, 18: 0x01, 21: PAYLOAD, 20: 0, **saved}, until=hw.ROUTER_EPILOGUE)
    check(m.stopped_at == hw.ROUTER_EPILOGUE and m.replies and m.replies[-1][1] == 1, "handled path")
    m.call(gate, regs={9: 0x05, 18: 0x33, 21: PAYLOAD, 20: 7, **saved}, until=hw.ROUTER_UNROUTED)
    check(m.stopped_at == hw.ROUTER_UNROUTED, "unrouted path")
    if m.revision >= 17:
        check(m.reg(12) == m.reg(11) == 0x043BC000, "replayed both lui instructions")
    else:
        check(m.reg(12) == 0x04378000 and m.reg(14) == 0x33 and m.reg(15) == 7, "replayed lui and moves")
    check(m.reg(9) == 0x05 and m.reg(18) == 0x33 and m.reg(20) == 7 and m.reg(21) == PAYLOAD, "cmd/key/len/payload kept")
    check(all(m.reg(x) == v for x, v in saved.items()), "callee-saved registers changed")


@test("flush gate: stock path tail-calls the panel op, owned path skips it, a dark canvas leaves the auto-off alone")
def test_flush_gate(build):
    m = Machine(build)
    gate = m.symbols["glassly_flush_gate"]
    ops = SCRATCH + 0x100
    m.uc.mem_write(ops + 16, struct.pack("<I", FAKE_FLUSH))
    saved = {x: 0x2000 + x for x in (8, 9, 18, 20, 21, 22, 23, 24, 25, 26, 27)}
    if m.revision >= 17:
        saved[20] = 540
    rows, s3 = (saved[9], 0x77) if m.revision >= 17 else (saved[18], 0)
    regs = {10: hw.FB, 11: 0, 12: 12, 13: 0 if m.revision >= 17 else 540, 15: ops, 19: 0x77, **saved}
    m.call(gate, regs=regs)
    check(m.fake_flush_calls == [[hw.FB, 0, 12, 540, rows]], f"stock flush args {m.fake_flush_calls}")
    check(m.reg(10) == 0x55 and m.reg(19) == s3 and m.u32(m.ram_block[0] + 12) == 0, "stock result and s3 replay")
    m.uc.mem_write(m.ram_block[0] + 8, b"\x01")
    m.uc.mem_write(hw.LIT, b"\x00")
    m.uc.mem_write(hw.BLANK, struct.pack("<I", 2))
    m.call(gate, regs=regs)
    check(len(m.fake_flush_calls) == 1 and m.reg(10) == 0 and m.reg(19) == s3 and m.reg(14) == rows,
          "owned path wrote the panel or broke the replay")
    check(m.u32(m.ram_block[0] + 12) == 1 and m.u8(hw.LIT) == 1 and m.u32(hw.BLANK) == 0, "owned path bookkeeping")
    check(all(m.reg(x) == v for x, v in saved.items()) and m.reg(2) == STACK_TOP, "callee-saved registers changed")
    m.uc.mem_write(m.ram_block[0] + 0x7F, b"\x01")
    m.uc.mem_write(hw.LIT, b"\x00")
    m.uc.mem_write(hw.BLANK, struct.pack("<I", 2))
    m.call(gate, regs=regs)
    check(len(m.fake_flush_calls) == 1 and m.reg(10) == 0 and m.u32(m.ram_block[0] + 12) == 2, "dark owned path")
    check(m.u8(hw.LIT) == 0 and m.u32(hw.BLANK) == 2, "a dark canvas leaves the auto-off flags to the stock tick")
    check(all(m.reg(x) == v for x, v in saved.items()) and m.reg(2) == STACK_TOP, "callee-saved registers changed (dark)")


@test("kick gate: stock path replays the hooked bytes, owned path skips the commit")
def test_kick_gate(build):
    m = Machine(build)
    gate = m.symbols["glassly_kick_gate"]
    saved = {x: 0x3000 + x for x in (8, 9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27)}
    args = {10: 0xA0, 11: 0xA1, 12: 0xA2, 3: hw.GP, **saved}
    m.uc.mem_write(hw.KICK_FLAG, b"\x01")
    m.call(gate, regs=args, until=hw.KICK_REJOIN)
    check(m.stopped_at == hw.KICK_REJOIN and m.reg(2) == STACK_TOP - 32 and m.reg(15) == 1, "flag set: frame and rejoin")
    m.uc.mem_write(hw.KICK_FLAG, b"\x00")
    m.call(gate, regs=args, until=hw.KICK_TAIL)
    check(m.stopped_at == hw.KICK_TAIL and m.reg(2) == STACK_TOP and m.reg(15) == 0, "flag clear: tail call, no frame")
    check(all(m.reg(x) == v for x, v in saved.items()) and m.reg(10) == 0xA0 and m.reg(3) == hw.GP,
          "stock path changed an argument or a callee-saved register")
    m.uc.mem_write(m.ram_block[0] + 8, b"\x01")
    m.call(gate, regs=args)
    check(m.stopped_at == RETURN and m.reg(10) == 0 and m.reg(2) == STACK_TOP and m.u32(m.ram_block[0] + 12) == 1,
          "owned path: return 0 to the caller, count the skip")
    check(all(m.reg(x) == v for x, v in saved.items()), "owned path changed a callee-saved register")


@test("input gate: touches while owned go to the phone, auto brightness waits after a 0x23 level")
def test_input_gate(build):
    m = Machine(build)
    saved = {x: 0x4000 + x for x in (8, 9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27)}
    tap = bytes.fromhex("0101030005000000")
    m.uc.mem_write(PAYLOAD, tap)

    def gate(message, owned):
        m.uc.mem_write(m.ram_block[0] + 8, bytes([owned]))
        before = len(m.replies)
        m.call(m.symbols["glassly_input_gate"], regs={10: message, 11: PAYLOAD, 12: len(tap), **saved},
               context="ui", until=hw.UI_DISPATCH_REJOIN)
        return m.stopped_at, m.replies[before:]

    stopped, sent = gate(0x88, 0)
    check(stopped == hw.UI_DISPATCH_REJOIN and not sent, "not owned: the dispatcher gets the tap")
    check(m.reg(2) == UI_TOP - hw.UI_FRAME and (m.reg(10), m.reg(11), m.reg(12)) == (0x88, PAYLOAD, 8),
          "replayed frame or changed arguments")
    for slot, x in hw.UI_SAVES:
        check(m.u32(UI_TOP - hw.UI_FRAME + slot) == saved[x], f"replayed save of x{x} at {slot}(sp)")
    for message in (0x86, 0x87):
        stopped, sent = gate(message, 1)
        check(stopped == RETURN and not sent, f"owned: stock head message {message:#x} is only swallowed")
    for message in (0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x98, 0x99):
        stopped, sent = gate(message, 1)
        check(stopped == RETURN and sent == [(0x7E, 0x26, bytes([0, message, 8]) + tap)],
              f"owned: message {message:#x} forwarded {sent}")
        check(m.reg(2) == UI_TOP and all(m.reg(x) == v for x, v in saved.items()), "callee-saved registers")
    for message in (0x8D, 0x97, 0x9A, 0xA7, 0xBB, 0x24):
        stopped, sent = gate(message, 1)
        check(stopped == hw.UI_DISPATCH_REJOIN and not sent, f"owned: message {message:#x} is not a touch")
    check(m.u32(m.ram_block[0] + 0x84) == 7, "inputs counter")
    skips = m.u32(m.ram_block[0] + 12)
    stopped, sent = gate(0xA8, 1)
    check(stopped == hw.UI_DISPATCH_REJOIN and not sent, "auto brightness before a 0x23 level")
    m.uc.mem_write(m.ram_block[0] + 0x89, b"\x01")
    stopped, sent = gate(0xA8, 1)
    check(stopped == RETURN and not sent and m.u32(m.ram_block[0] + 12) == skips + 1, "auto brightness held off")
    stopped, sent = gate(0xA8, 0)
    check(stopped == hw.UI_DISPATCH_REJOIN, "auto brightness while not owned")


def demo_session(build, left):
    m = Machine(build, left)
    acquire = m.command(0x21)[2]
    check(acquire == bytes([0, 0, 1, 1 if left else 2]), f"acquire reply {acquire.hex()}")
    check(m.u8(m.ram_block[0] + 8) == 1 and m.timer_fn and m.flushes[-1][:2] == (0, 280), "acquire state")
    check(set(m.flushes[-1][3]) == {0}, "acquire presents black")
    check(m.u8(hw.LIT) == 0 and m.u8(m.ram_block[0] + 0x7F) == 1, "a black canvas leaves the stock auto-off to run")
    demos = scene_packets.retained()
    reply = m.command(0x20, scene_packets.demo())[2]
    check(reply == b"\0" and m.flushes[-1][:2] == (0, 280) and pixel(m.flushes[-1][3], 0, 3, 140) == 15, "mode-36 demo")
    reply = m.command(0x20, demos["scene-retained.bin"])[2]
    check(reply[0] == 0 and reply[1] == 38 and reply[4] == 0, f"geometry reply {reply.hex()}")
    row0, nrows, fb, rows = m.flushes[-1]
    check((row0, nrows) == (0, 280) and pixel(rows, 0, 270, 100) == 11 and pixel(rows, 0, 9, 140) == 15,
          "geometry frame pixels")
    presents = len(m.flushes)
    for _ in range(400):
        m.tick()
        if m.replies[-1][1] == 0x24:
            break
    check(m.replies[-1] == (0x7E, 0x24, bytes([0, 3, 0])), f"settled notice {m.replies[-1]}")
    check(len(m.flushes) > presents and all(f[0] >= 30 and f[0] + f[1] <= 100 for f in m.flushes[presents:]),
          "glide presents only the box rows")
    frame = bytearray(m.uc.mem_read(fb, STRIDE * H))
    check(pixel(frame, 0, 460, 60) == 15 and pixel(frame, 0, 60, 60) == 0, "glide end position")
    m.command(0x20, demos["scene-eyes.bin"])
    frame = bytes(m.uc.mem_read(fb, STRIDE * H))
    check(pixel(frame, 0, 80, 210) == (15 if left else 0) and pixel(frame, 0, W - 85, 210) == (0 if left else 15),
          "eye objects")
    presents = len(m.flushes)
    m.command(0x20, demos["scene-show-right.bin"])
    check((len(m.flushes) == presents) == left, "right-eye SHOW reaches only the right arm")
    presents = len(m.flushes)
    m.command(0x20, demos["scene-show-left.bin"])
    check((len(m.flushes) > presents) == left, "left-eye SHOW reaches only the left arm")
    check(m.command(0x23, b"\x08")[2] == b"\0\0", "brightness")
    check(fb == hw.FB, f"canvas {fb:#x} is not the stock buffer the back index leaves free")
    check(m.u8(hw.FB_FRONT) == 1 and m.u8(hw.FB_BACK) == 1, "front index pinned to the back buffer")
    canvas = m.command(0x25)[2]
    check(canvas == b"\0" + struct.pack("<I", zlib.crc32(bytes(m.uc.mem_read(hw.FB, FB_BYTES)))) +
          bytes([1 if left else 2]), f"canvas checksum {canvas.hex()}")
    check(m.command(0x22)[2] == b"\0", "release")
    check(m.u8(m.ram_block[0] + 8) == 0 and m.timer_fn is None and not m.allocations, "release frees everything")
    check(m.u8(hw.FB_FRONT) == 0 and m.u8(hw.FB_BACK) == 1 and
          m.uc.mem_read(hw.FB, FB_BYTES) == m.uc.mem_read(hw.FB + FB_BYTES, FB_BYTES), "release gives the buffer back")
    check(m.calls.count("repaint_all") == 1 and m.calls.count("lv_obj_invalidate") == 1, "stock repaint")
    return m


def font_advances():
    """Whole-pixel advances of the stock face's ASCII, degree sign and bullet,
    read from its tables as get_glyph_dsc rounds them (no kerning)."""
    body = stock_body()

    def u16(a):
        return struct.unpack_from("<H", body, a - LOAD)[0]

    def u32(a):
        return struct.unpack_from("<I", body, a - LOAD)[0]
    dsc = u32(hw.FONT + 24)
    glyphs, cmaps = u32(dsc + 4), u32(dsc + 8)
    check((u32(cmaps), u16(cmaps + 4), u16(cmaps + 6), u32(cmaps + 20)) == (0x20, 95, 1, 2), "ASCII cmap")
    sparse = cmaps + 24
    check((u32(sparse), u16(sparse + 6), u32(sparse + 20)) == (0xB0, 96, 3), "sparse cmap")
    check([u16(u32(sparse + 8) + 2 * i) for i in range(2)] == [0, 0x2022 - 0xB0], "degree sign and bullet")

    def advance(gid):
        return ((u32(glyphs + 8 * gid) >> 20) + 8) >> 4
    out = {chr(cp): advance(cp - 0x1F) for cp in range(0x20, 0x7F)}
    out.update({"\u00b0": advance(96), "\u2022": advance(97)})
    return out


@test("built-in text: TEXT_INLINE and mode 15 in the stock face through its own get_glyph_dsc; refusals draw nothing")
def test_text(build):
    m = Machine(build, False)
    m.command(0x21)
    check(m.command(0x20, scene_packets.reset(1))[2][0] == 0, "reset")
    packets = scene_packets.text()
    reply = m.command(0x20, packets["scene-text.bin"])[2]
    check(reply.hex().startswith("00260a0000354e"), f"text scene reply {reply.hex()}")
    frame = bytes(m.uc.mem_read(hw.FB, FB_BYTES))
    advances = font_advances()

    def lit(x0, x1, y0, y1):
        return [pixel(frame, 0, x, y) for y in range(y0, y1) for x in range(x0, x1) if pixel(frame, 0, x, y)]
    widths = {}
    for _, record in scene_packets.TEXT[1:]:
        _, _, options, _, x, y, w, h, n = struct.unpack_from("<BBBBhhhhB", record)
        text = record[13:13 + n].decode()
        width = sum(advances[c] for c in text)
        widths[text] = width
        ink = lit(x, x + width + 1, y, y + 18)
        check(ink and max(ink) == options & 15, f"{text!r}: ink levels {sorted(set(ink))}")
        check(not lit(x + width + 2, 520, y, y + 18), f"{text!r}: ink right of its {width} px advance")
        check(not lit(15, 520, y + 18, y + 30), f"{text!r}: ink below its 18 px line")
    flushes = len(m.flushes)
    check(m.command(0x20, packets["text-line.bin"])[2] == b"\0", "mode-15 reply")
    row0, nrows = m.flushes[-1][:2]
    check(len(m.flushes) == flushes + 1 and 200 <= row0 and row0 + nrows <= 218, f"mode-15 rows {row0}+{nrows}")
    frame = bytes(m.uc.mem_read(hw.FB, FB_BYTES))
    check(m.command(0x20, packets["text-refused.bin"])[2] == b"\x01", "refused text reply")
    check(len(m.flushes) == flushes + 1 and bytes(m.uc.mem_read(hw.FB, FB_BYTES)) == frame, "refused text drew")
    status = m.status()
    check(status["rejected"] == 1 and status["scenes"] == 3, status)
    check(m.command(0x22)[2] == b"\0" and not m.allocations, "release")
    EVIDENCE["text"] = {"advances": advances, "line_widths": widths, "stack_depth": m.depth}


@test("notification gates: the whitelist and the intake follow the relay lease")
def test_ancs_gates(build):
    m = Machine(build)
    saved = {x: 0x4000 + x for x in (8, 9, 18, 19, 20, 21)}
    appid, strings, intake = PAYLOAD, PAYLOAD + 0x100, PAYLOAD + 0x400
    m.uc.mem_write(appid, b"com.example.chat\0")
    fields = [b"com.example.chat", b"Title", b"", b"x" * 200, b"20261114T153000"]
    pointers, at = [], strings
    for text in fields:
        m.uc.mem_write(at, text + b"\0")
        pointers.append(at)
        at += len(text) + 1
    m.uc.mem_write(intake, struct.pack("<10I", 0x11223344, 7, 0, pointers[0], pointers[1], pointers[2], pointers[3],
                                       0, 0, pointers[4]))

    def whitelist(until):
        m.call(m.symbols["glassly_ancs_whitelist_gate"], regs={10: appid, **saved}, until=until)
        return m.stopped_at

    check(whitelist(hw.ANCS_WHITELIST_REJOIN) == hw.ANCS_WHITELIST_REJOIN and m.reg(10) == appid, "no lease: stock check runs")
    check(m.reg(2) == STACK_TOP - 16 and m.u32(STACK_TOP - 16 + 8) == saved[8] and m.u32(STACK_TOP - 16 + 4) == saved[9]
          and m.u32(STACK_TOP - 16 + 12) == RETURN, "replayed whitelist prologue")

    def intake_gate():
        before = len(m.replies), m.calls.count("ancs_intake")
        m.call(m.symbols["glassly_ancs_intake_gate"], regs={10: intake, **saved})
        check(m.stopped_at == RETURN and m.reg(12) == 0x1CA and m.reg(2) == STACK_TOP, "intake gate returns to its caller")
        check(all(m.reg(x) == v for x, v in saved.items()), "callee-saved registers through the intake gate")
        return m.replies[before[0]:], m.calls.count("ancs_intake") - before[1]

    sent, stock = intake_gate()
    check(not sent and stock == 1, "no lease: the stock intake runs")
    status = m.command(0x27, b"\x01")[2]
    check(status[:7] == bytes([0, 0x41, 0x4E, 1, 4, 1, 1]) and status[7:9] == b"\x01\x00", f"lease status {status.hex()}")
    check(whitelist(RETURN) == RETURN and m.reg(10) == 1 and m.reg(2) == STACK_TOP, "leased: every app allowed")
    sent, stock = intake_gate()
    check(stock == 0 and len(sent) == 1 + 7 + 2 and all(r[:2] == (0x7E, 0x28) for r in sent), f"leased: {len(sent)} records")
    check(sent[0][2] == bytes([0, 0x41, 0x4E, 1, 1, 0, 0, 7, 0]) + struct.pack("<I", 0x11223344), "SOURCE record")
    check(sent[1][2][9:14] == bytes([0, 16, 0, 0, 0]) and sent[1][2][14:] == b"com.example.chat", "app id attribute")
    check(sent[4][2][9:14] == bytes([3, 200, 0, 0, 0]) and len(sent[4][2]) == 14 + 128, "first message chunk")
    check(sent[5][2][11:14] == bytes([0, 128, 0]) and len(sent[5][2]) == 14 + 72, "second message chunk")
    check(sent[6][2][9:14] == bytes([4, 0, 0, 0, 0]) and len(sent[6][2]) == 14, "empty message-size attribute")
    check(sent[7][2][9:14] == bytes([5, 15, 0, 0, 0]) and sent[7][2][14:] == b"20261114T153000", "date attribute")
    check(max(len(r[2]) for r in sent) <= 590, "records fit build_response")
    status = m.command(0x27, b"\x03")[2]
    check(status[5] == 1 and status[7:11] == bytes([1, 0, 10, 0]), f"status counters {status.hex()}")
    m.now += 90_001
    sent, stock = intake_gate()
    check(not sent and stock == 1, "expired lease: the stock intake runs again")
    check(m.command(0x27, b"\x04")[2] == b"\x05" and m.command(0x27, b"\x01\x01")[2] == b"\x01", "refused ops")


@test("v11 idle input lease and ANCS peer forwarding")
def test_v11_input_peer(build):
    m = Machine(build)
    check(m.command(0x29, b"\x01")[2] == b"\0", "input lease")
    before = len(m.replies)
    m.call(m.symbols["glassly_input_gate"], regs={10: 0x86, 11: 0, 12: 0})
    check(m.stopped_at == RETURN and len(m.replies) == before, "stock head-up kept from the screens while idle")
    m.now += 90001
    m.call(m.symbols["glassly_input_gate"], regs={10: 0x87, 11: 0, 12: 0}, until=hw.UI_DISPATCH_REJOIN)
    check(m.stopped_at == hw.UI_DISPATCH_REJOIN, "expired input returns to stock")
    m.command(0x27, b"\x01")
    intake = PAYLOAD + 0x400
    m.uc.mem_write(intake, struct.pack("<10I", 123, 7, 0, 0, 0, 0, 0, 0, 0, 0))
    m.master = False
    m.call(m.symbols["glassly_ancs_intake_gate"], regs={10: intake})
    check(len(m.peer) == 9, "slave forwards every record")
    m.master = True
    for msg, payload in m.peer:
        m.uc.mem_write(PAYLOAD, payload)
        m.call(m.symbols["glassly_input_gate"], regs={10: msg, 11: PAYLOAD, 12: len(payload)})
        check(m.stopped_at == RETURN and m.replies[-1][2] == payload, "master relays peer record")
    m.master = False
    m.peer_error = -7
    before = m.calls.count("ancs_intake")
    m.call(m.symbols["glassly_ancs_intake_gate"], regs={10: intake})
    check(m.calls.count("ancs_intake") == before + 1, "peer failure falls back to stock")


@test("v12 head detector and IMU batch gates")
def test_v12_head_imu(build):
    m = Machine(build)
    saved = {x: 0x4000 + x for x in (9, 18, 19, 20, 21)}
    m.call(m.symbols["glassly_head_gate"], regs={10: 1, **saved})
    check(m.stopped_at == RETURN and m.reg(2) == STACK_TOP and not m.queue, "no lease: nothing posted")
    check(all(m.reg(x) == v for x, v in saved.items()), "callee-saved registers through the head gate")
    check(m.stock_args[-1][:2] == ("head_callback", 1) and m.calls[-1] == "still_reset",
          "stock head callback with the flag, then the stillness reset")
    check(m.command(0x29, b"\x01")[2] == b"\0", "input lease")
    check([r[2] for r in m.head(1) if r[1] == 0x26] == [b"\0\x86\0"], "head-up forwarded")
    check([r[2] for r in m.head(0) if r[1] == 0x26] == [b"\0\x87\0"], "head-down forwarded")
    before = len(m.replies)
    m.call(m.symbols["glassly_input_gate"], regs={10: 0x86, 11: 0, 12: 0})
    check(m.stopped_at == RETURN and len(m.replies) == before, "stock head copies are only swallowed")
    check(not [r for r in m.imu(5) if r[1] == 0x2B] and m.stock_args[-1][0] == "imu_copy", "no IMU lease: stock copy only")
    status = m.command(0x2A, b"\x01")[2]
    check(status[:2] == b"\0\x01" and len(status) == 7, f"IMU lease {status.hex()}")
    resets = m.calls.count("still_reset")
    sent = [r[2] for r in m.imu(12) if r[1] == 0x2B]
    check(len(sent) == 1 and sent[0][:5] == bytes([0, 1, 0, 0, 12]) and len(sent[0]) == 9 + 12 * 6, "IMU batch")
    check(struct.unpack_from("<3h", sent[0], 9 + 11 * 6) == (1100, -550, 8196), "accelerometer samples")
    check(m.calls.count("still_reset") == resets + 1, "stillness reset while leased")
    sent = [r[2] for r in m.imu(40) + m.imu(40) if r[1] == 0x2B]
    check([s[4] for s in sent] == [40, 40], "each drain empties the ring")
    check(m.command(0x2A, b"\x00")[2][:2] == b"\0\0", "IMU lease off")
    check(not [r for r in m.imu(3) if r[1] == 0x2B], "no samples after the lease")
    check(m.command(0x2A, b"\x02")[2] == b"\x01", "bad IMU op")


@test("v13 light lease: the left arm samples from its timer, the master sends, power is restored")
def test_v13_light(build):
    start = lambda ms: b"\x01" + struct.pack("<H", ms)
    m = Machine(build, left=True)
    m.master = False
    m.command(0x2C, start(500), silent=True)
    check(m.light_timer_fn == m.symbols["light_tick"] and m.light_period == 500, "500 ms sampler on the left arm")
    check(not m.light_tick(321) and m.u8(hw.LIGHT_POWERED) == 1 and not m.peer, "first tick powers the sensor, reads nothing")
    m.uc.mem_write(hw.PANEL_BRIGHTNESS, struct.pack("<H", 12))
    check(not m.light_tick(321) and len(m.peer) == 1, "second tick hands one reading to the master")
    message, record = m.peer[0]
    check(message == LIGHT_RELAY and record == b"\0\x01\0\x01" + struct.pack("<HIB", 321, m.now, 12),
          f"light record {record.hex()}")
    m.uc.mem_write(hw.LIGHT_WANTED, b"\x01")
    m.light_tick(40000)
    check(m.peer[-1][1][1:6] == b"\x02\0\x03" + struct.pack("<H", 40000), "sample 2: forced and stock auto flags")
    m.light_error = 1
    m.light_tick()
    m.light_error, m.peer_error = 0, -7
    m.light_tick()
    m.peer_error = 0
    check(len(m.peer) == 2, "a failed read or hand-over sends nothing")
    m.command(0x2C, start(50), silent=True)
    check(m.light_period == 200, "interval held to 200 ms")
    m.command(0x2C, start(9000), silent=True)
    check(m.light_period == 5000, "interval held to 5000 ms")
    m.now += 90001
    m.light_tick()
    check(m.light_timer_fn is None and m.u8(hw.LIGHT_POWERED) == 1, "expired lease: timer gone, sensor left to the stock")
    m.uc.mem_write(hw.LIGHT_WANTED, b"\0")
    m.uc.mem_write(hw.LIGHT_POWERED, b"\0")
    m.command(0x2C, start(500), silent=True)
    m.light_tick()
    check(m.u8(hw.LIGHT_POWERED) == 1, "sensor forced on again")
    m.command(0x2C, b"\0", silent=True)
    check(m.light_timer_fn is None and m.u8(hw.LIGHT_POWERED) == 0 and m.stock_args[-1] == ("light_power", 0, 0),
          "dropped lease powers the forced sensor off")
    depth = m.depth["ui:light"]
    check(depth <= 256, f"light tick used {depth} B of UI stack")
    r = Machine(build, left=False)
    reply = r.command(0x2C, start(500))[2]
    check(reply == b"\0\x01\0" + struct.pack("<HHH", 500, 0, 0) and r.light_timer_fn is None and not r.queue,
          f"light lease on the right arm {reply.hex()}")
    r.uc.mem_write(PAYLOAD, record)
    before = len(r.replies)
    r.call(r.symbols["glassly_input_gate"], regs={10: LIGHT_RELAY, 11: PAYLOAD, 12: len(record)}, context="ui")
    check(r.stopped_at == RETURN and r.replies[before:] == [(0x7E, 0x2D, record)], "master sends the reading as 0x2D")
    r.call(r.symbols["glassly_input_gate"], regs={10: LIGHT_RELAY, 11: PAYLOAD, 12: len(record) - 1}, context="ui")
    check(r.stopped_at == RETURN and len(r.replies) == before + 1, "a short record is dropped, never shown to the stock")
    check(r.command(0x2C, start(500))[2][5:7] == b"\x01\0", "one reading counted")
    check(r.command(0x2C, b"\0")[2][:2] == b"\0\0", "lease off")
    r.call(r.symbols["glassly_input_gate"], regs={10: LIGHT_RELAY, 11: PAYLOAD, 12: len(record)}, context="ui")
    check(r.stopped_at == RETURN and len(r.replies) == before + 3, "no lease: the reading is dropped")
    check(r.command(0x2C, b"\x02")[2] == b"\x01" and r.command(0x2C, b"\x01\xf4")[2] == b"\x01", "bad requests")
    lm = Machine(build, left=True)
    check(lm.command(0x2C, start(1000))[2][:3] == b"\0\x01\x01", "left master has the sensor")
    lm.uc.mem_write(hw.LIGHT_POWERED, b"\x01")
    sent = lm.light_tick(7)
    check([rep[:2] for rep in sent] == [(0x7E, 0x2D)] and sent[0][2][3:6] == b"\0\x07\0" and not lm.peer,
          "left master sends directly without forcing")
    EVIDENCE["light"] = {"ui_stack_bytes": depth}


@test("left arm: acquire, demo scenes, pump, per-eye SHOW, brightness, release")
def test_left(build):
    m = demo_session(build, True)
    EVIDENCE["demo_stack_depth"] = m.depth
    EVIDENCE["demo_wide_packet_reads"] = m.wide_packet_reads


@test("right arm: acquire, demo scenes, pump, per-eye SHOW, brightness, release")
def test_right(build):
    demo_session(build, False)


@test("v19: stock reads its head-up display setting as off while the display is owned")
def test_head_up_gate(build):
    m = Machine(build)
    hook = next(h for h in m.report["hooks"] if h["name"] == "head-up-display-setting")
    site, rejoin = int(hook["address"], 16), int(hook["returns"], 16)
    check(int(hook["target_address"], 16) == m.symbols["glassly_head_up_gate"], "hook reaches the head-up gate")
    saved = {x: 0x4000 + x for x in (8, 9, 18, 19, 20)}

    def stock_reads(setting, start=m.symbols["glassly_head_up_gate"], until=RETURN):
        m.uc.mem_write(SETTINGS + HEAD_UP_DISPLAY, bytes([setting]))
        m.set(15, 0xAA)
        m.call(start, regs=saved, until=until)
        check(m.pc() == until and m.reg(2) == STACK_TOP, "head-up gate returns with the stack as it found it")
        check(all(m.reg(x) == v for x, v in saved.items()), "callee-saved registers through the head-up gate")
        check(m.reg(10) == SETTINGS and m.calls[-1] == "settings", "the stock settings call is replayed")
        return m.reg(15)

    check(stock_reads(1) == 1 and stock_reads(0) == 0, "not owned: the stock setting passes through")
    check(stock_reads(1, site, rejoin) == 1, "not owned: the patched site rejoins stock with the setting")
    check(m.command(0x21)[2][:2] == b"\0\0", "acquire")
    check(stock_reads(1) == 0 and stock_reads(1, site, rejoin) == 0, "owned: stock takes its setting-off path")
    check(stock_reads(0) == 0, "owned: a setting that is already off stays off")
    check(m.command(0x22)[2][:1] == b"\0", "release")
    check(stock_reads(1) == 1, "released: the stock setting passes through again")


PUMP_MS = 10
EVERY_SLOT = [40, 70, 100, 140, 170, 200, 240, 270, 300, 330, 370, 400, 430, 470, 500,
              530, 570, 600, 630, 660, 700, 730, 760, 800, 830, 860, 900, 930, 960, 990]
EVERY_SLOT_THREE_QUARTERS_BUSY = [34, 68, 102, 136, 170, 204, 238, 272, 306, 330, 364, 398, 432, 466, 500,
                                  534, 568, 602, 636, 660, 694, 728, 762, 796, 830, 864, 898, 932, 966, 990]
NEXT_SLOT_AFTER_EACH_WRITE = [40, 100, 140, 200, 240, 300, 370, 430, 470, 530, 570, 630, 700, 760, 800, 860, 900, 960]
EVERY_OTHER_SLOT = [40, 100, 170, 240, 300, 370, 430, 500, 570, 630, 700, 760, 830, 900, 960]


def glide_frame_times(build, flush_ms, until_ms):
    m = Machine(build, False)
    check(m.command(0x21)[2][:2] == b"\0\0", "acquire")
    m.flush_ms = flush_ms
    started = m.now
    reply = m.command(0x20, scene_packets.retained()["scene-retained.bin"])[2]
    check(reply[0] == 0 and reply[4] == 0 and m.now == started + flush_ms, f"retained scene reply {reply.hex()}")
    shown = len(m.flush_times)
    pump_due = started + PUMP_MS
    while True:
        m.now = max(m.now, pump_due)
        if m.now - started >= until_ms:
            break
        pump_due = m.now + PUMP_MS
        m.call(m.timer_fn, TIMER, context="ui", label="pump")
    return m, [at - started for at in m.flush_times[shown:]]


@test("v20: glide frames keep the 33 ms phase of their SHOW through a 10 ms pump, and a panel write over three quarters of a period waits for the next slot")
def test_frame_phase(build):
    schedules = {0: EVERY_SLOT, 8: EVERY_SLOT, 24: EVERY_SLOT_THREE_QUARTERS_BUSY, 30: NEXT_SLOT_AFTER_EACH_WRITE,
                 40: EVERY_OTHER_SLOT}
    for flush_ms, expected in schedules.items():
        _, frames = glide_frame_times(build, flush_ms, 1000)
        check(frames == expected, f"{flush_ms} ms panel write: frames at {frames}")
    m, frames = glide_frame_times(build, 8, 2100)
    check(len(frames) == 60 and frames[-1] == 1980, f"the 60-frame glide took {len(frames)} frames, last at {frames[-1]}")
    check(m.replies[-1] == (0x7E, 0x24, bytes([0, 3, 0])), f"settled notice {m.replies[-1]}")
    frame = bytes(m.uc.mem_read(hw.FB, STRIDE * H))
    check(pixel(frame, 0, 460, 60) == 15 and pixel(frame, 0, 60, 60) == 0, "glide end position")
    EVIDENCE["frame_phase"] = {"pump_ms": PUMP_MS, "period_ms": 33, "frames_in_first_second": {str(flush_ms): len(expected) for flush_ms, expected in schedules.items()}}


ARMS_OPENED, ARMS_CLOSED, POWER_OFF_EVENT, POWER_OFF_RELAY = 13, 14, 1001, 0x7E2F


@test("v21: power off answers, tells the other arm, runs the stock arm-close and power-off steps once, keeps the display off and gives up after 30 s")
def test_power_off(build):
    for left in (False, True):
        m = Machine(build, left)
        m.master = not left
        check(m.command(0x2F, b"OFX")[2] == b"\x01" and m.command(0x2F)[2] == b"\x01" and not m.stock_args, "needs OFF")
        check(m.command(0x21)[2][:2] == b"\0\0", "acquire")
        check(m.command(0x2F, b"OFF")[2] == b"\0", "power off reply")
        started = [("app_post", 1, ARMS_CLOSED), ("app_event", POWER_OFF_EVENT, 0)]
        check(m.stock_args == started, f"stock steps {m.stock_args}")
        check(m.peer == ([(POWER_OFF_RELAY, b"OFF")] if m.master else []), f"relay {m.peer}")
        watch = m.power_timer_fn
        m.call(watch, POWER_TIMER, context="ui", label="watch_power_off")
        check(m.display_offs == 1 and m.u8(hw.DISPLAY_ON) == 0, "display off")
        m.uc.mem_write(hw.DISPLAY_ON, b"\x01")
        m.call(watch, POWER_TIMER, context="ui", label="watch_power_off")
        check(m.display_offs == 2 and m.u8(hw.DISPLAY_ON) == 0, "a stock wake is undone")
        m.now += 10_000
        m.call(watch, POWER_TIMER, context="ui", label="watch_power_off")
        check(m.stock_args == started + [("app_event", POWER_OFF_EVENT, 0)], "asked again while the stock state is on")
        m.uc.mem_write(hw.POWER_STATE, struct.pack("<I", 0))
        m.now += 10_000
        m.call(watch, POWER_TIMER, context="ui", label="watch_power_off")
        check(len(m.stock_args) == 3, "not asked again once the stock state left on")
        m.now += 10_000
        m.call(watch, POWER_TIMER, context="ui", label="watch_power_off")
        m.run_ui()
        check(m.power_timer_fn is None and m.stock_args[-1] == ("app_post", 1, ARMS_OPENED), "gives up after 30 s")

    other = Machine(build, True)
    other.master = False
    other.uc.mem_write(SCRATCH + 0x3000, b"OFF")
    other.call(other.symbols["glassly_input"], POWER_OFF_RELAY, SCRATCH + 0x3000, 3, context="ui")
    check(other.power_timer_fn is not None and not other.replies and not other.peer, "the relay alone starts it")


@test("v14: a black canvas lets the display go off, content wakes it, the lease renews and runs out")
def test_dark_and_lease(build):
    m = Machine(build, False)
    check(m.command(0x21)[2][:2] == b"\0\0", "acquire")
    dark = m.ram_block[0] + 0x7F
    m.uc.mem_write(hw.LIT, b"\x01")
    m.tick()
    check(m.u8(dark) == 1 and m.u8(hw.LIT) == 0 and m.wakes == 0, "black canvas: lit flag left clear for the stock auto-off")
    m.uc.mem_write(hw.DISPLAY_ON, b"\x00")
    flushes = len(m.flushes)
    check(m.command(0x20, scene_packets.demo())[2] == b"\0", "demo frame")
    check(m.wakes == 1 and m.u8(hw.DISPLAY_ON) == 1 and m.u8(dark) == 0 and m.u8(hw.LIT) == 1, "content woke the display")
    check(len(m.flushes) == flushes + 1 and m.flushes[-1][:2] == (0, 280), "the woken panel got the frame")
    m.hold(60)
    renew = m.command(0x21, b"\x01")[2]
    check(renew == bytes([0, 0xFF, 1, 2]) and len(m.flushes) == flushes + 1, f"renew redraws nothing: {renew.hex()}")
    m.hold(60)
    check(m.u8(m.ram_block[0] + 8) == 1, "renewed lease still held 120 s after acquire")
    m.hold(31)
    check(m.u8(m.ram_block[0] + 8) == 0 and m.timer_fn is None and not m.allocations, "lease ran out and released")
    check(any(rep[1] == 0x22 for rep in m.replies), "release reported to the phone")


@test("v15: one eye's panel off blanks it and keeps every frame from it, back on wakes and redraws it")
def test_eye_panel(build):
    for left in (True, False):
        m = Machine(build, left)
        mine, other = (1, 2) if left else (2, 1)
        dark = m.ram_block[0] + 0x7F
        check(m.command(0x21)[2][:2] == b"\0\0", "acquire")
        check(m.command(0x20, scene_packets.demo())[2] == b"\0", "demo frame")
        flushes = len(m.flushes)
        reply = m.command(0x2E, bytes([other]))[2]
        check(reply == bytes([0, other, mine, 1]) and len(m.flushes) == flushes, f"other eye off: {reply.hex()}")
        check(m.command(0x2E, b"\x00")[2] == bytes([0, 0, mine, 1]) and len(m.flushes) == flushes, "both on")
        reply = m.command(0x2E, bytes([mine]))[2]
        check(reply == bytes([0, mine, mine, 1]), f"this eye off: {reply.hex()}")
        blanks = m.flushes[flushes:]
        check(len(blanks) == 14 and all(f[:2] == (i * 20, 20) and not any(f[3]) for i, f in enumerate(blanks)),
              "the panel is blanked in 20-row flushes")
        check(m.u8(dark) == 1, "the off panel counts as dark")
        m.uc.mem_write(hw.LIT, b"\x01")
        m.tick()
        check(m.u8(hw.LIT) == 0, "lit flag left clear for the stock auto-off")
        flushes = len(m.flushes)
        check(m.command(0x20, scene_packets.demo())[2] == b"\0", "demo frame while off")
        m.hold(1)
        check(len(m.flushes) == flushes and m.u8(hw.LIT) == 0, "nothing reaches the off panel")
        m.uc.mem_write(hw.DISPLAY_ON, b"\x00")
        check(m.command(0x2E, b"\x00")[2] == bytes([0, 0, mine, 1]), "back on")
        check(m.wakes == 1 and m.u8(dark) == 0, "content woke the display")
        check(len(m.flushes) == flushes + 1 and m.flushes[-1][:2] == (0, 280) and any(m.flushes[-1][3]),
              "the whole canvas reached the panel again")
        check(m.command(0x2E, b"\x03")[2] == b"\x01", "an eye past 2 is refused")
        check(m.command(0x22)[2] == b"\0" and not m.allocations, "release")


@test("both arms restore a static scene after staggered display and panel wake")
def test_panel_recovery(build):
    for left in (True, False):
        m = Machine(build, left)
        check(m.command(0x21)[2][:2] == b"\0\0", "acquire")
        check(m.command(0x20, scene_packets.demo())[2] == b"\0", "demo frame")
        frame = m.flushes[-1]
        if left:
            check(m.command(0x23, b"\x08")[2] == b"\0\0", "brightness")
        for asleep in (True, False):
            before = len(m.flushes)
            m.uc.mem_write(hw.PANEL_UP, b"\0")
            if asleep:
                m.uc.mem_write(hw.DISPLAY_ON, b"\0")
            m.tick()
            m.tick()
            check(m.wakes == 1 and len(m.flushes) == before, "wait for panel power")
            m.uc.mem_write(hw.PANEL_UP, b"\x01")
            m.tick()
            m.tick()
            check(len(m.flushes) == before + 1 and m.flushes[-1] == frame, "restore the entire frame once")
        m.command(0x2E, bytes([1 if left else 2]))
        m.uc.mem_write(hw.DISPLAY_ON, b"\0")
        before = len(m.flushes)
        m.tick()
        check(m.wakes == 1 and len(m.flushes) == before, "masked eye stays asleep")
        check(m.command(0x22)[2] == b"\0" and not m.allocations, "release")


@test("hardware steps through the first mode-36 frame with the constrained heap (the GLASSLYCFW/5 reset)")
def test_steps_to_geometry(build):
    m = Machine(build, heap_free=hw.HW_HEAP_FREE, largest_gap=HW_LARGEST_GAP)
    steps = [s for s in steps_file(m.revision)["steps"]]
    upto = next(s["step"] for s in steps if Path(s.get("payload_file", "")).name == "demo-geometry.bin")
    log = []
    replies = run_steps(m, steps, upto=upto, log=log)
    check(replies[upto] == b"\0", f"mode-36 reply {replies[upto].hex()}")
    check(m.flushes[-1][:2] == (0, 280) and pixel(m.flushes[-1][3], 0, 3, 140) == 15, "mode-36 frame on the panel")
    status = m.status()
    check(status["scenes"] == 1 and status["rejected"] == 0 and status["owned"] == 1, status)
    EVIDENCE["steps_to_geometry"] = {"replies": log, "stack_depth": m.depth, "wide_packet_reads": m.wide_packet_reads,
                                     "heap_free_after": m.heap_free()}


@test("whole hardware step list in order, every reply, with 400 KB and with the constrained heap")
def test_all_steps(build):
    for left in (True, False):
        m = Machine(build, left)
        log = []
        run_steps(m, steps_file(m.revision)["steps"], log=log)
        check(not m.allocations, "the release step leaves no allocation")
        if left:
            EVIDENCE["all_steps_400k"] = {"replies": log, "stack_depth": m.depth}
    for left in (True, False):
        m = Machine(build, left, heap_free=hw.HW_HEAP_FREE, largest_gap=HW_LARGEST_GAP)
        log = []
        run_steps(m, steps_file(m.revision)["steps"], log=log)
        check(not m.allocations, "the release step leaves no allocation")
        if not left:
            EVIDENCE["all_steps_glasses_heap"] = {"replies": log, "stack_depth": m.depth}


def canvas_checksums(build, tick_ms):
    """The right arm's key-25 replies over the step list, by step."""
    m = Machine(build, False, heap_free=hw.HW_HEAP_FREE, largest_gap=HW_LARGEST_GAP)
    m.tick_ms = tick_ms
    steps = [dict(s, expect_reply_hex=None) if s["key"] == "25" else s for s in steps_file(m.revision)["steps"]]
    replies = run_steps(m, steps)
    return {s["step"]: replies[s["step"]].hex() for s in steps if s["key"] == "25"}


@test("canvas checksums of the step list do not depend on the pump's tick")
def test_canvas_timing(build):
    revision = json.loads((build / "build.json").read_text())["revision"]
    expected = {s["step"]: s.get("expect_reply_hex") for s in steps_file(revision)["steps"] if s["key"] == "25"}
    for tick in (10, 7, 23):
        got = canvas_checksums(build, tick)
        check(got == expected, f"tick {tick} ms: canvas replies {got} differ from the step list {expected}")
    EVIDENCE["canvas_checksums"] = expected


@test("odd payload address: no multi-byte read of packet bytes")
def test_odd_payload(build):
    m = Machine(build, payload=PAYLOAD + 1)
    m.command(0x21)
    text = scene_packets.text()
    for packet in [scene_packets.demo(), *scene_packets.retained().values(), text["scene-text.bin"],
                   text["text-line.bin"]]:
        check(m.command(0x20, packet)[2][0] == 0, "scene message from an odd address")
    m.command(0x03, bytes(range(255)) * 3)
    m.command(0x02, b"odd")
    reads = {k: v for k, v in m.wide_packet_reads.items() if "mm_scene_memcpy" not in k}
    check(not reads, f"multi-byte packet reads {reads}")


def crumbs_json(status):
    return {"boot": status.get("boot"), "last_crash": status.get("last_crash")}


@test("breadcrumbs: power-on record, reset mid-render, previous boot reported")
def test_breadcrumbs(build):
    m0 = Machine(build)
    if not m0.crumbs[1]:
        raise AssertionError("build has no breadcrumb carve")
    noise = random.Random(6).randbytes(m0.crumbs[1] - m0.crumbs[0])
    m = Machine(build, crumbs=noise)
    status = m.status()
    check(status["boot"] == 1 and status["last_crash"] is None, crumbs_json(status))
    m.command(0x21)
    m.command(0x20, scene_packets.demo())
    m.hold(0.1)
    m = Machine(build, crumbs=m.crumb_bytes())
    status = m.status()
    check(status["boot"] == 2 and status["last_crash"] is None, crumbs_json(status))
    m.command(0x21)
    seq = m.status()["commands"] + 1

    def reset_in_render(machine, name, args):
        if name == "panel_flush" and machine.context == "ui":
            raise DeviceFault("simulated reset during the present")
    m.fault_hook = reset_in_render
    try:
        m.command(0x20, scene_packets.demo())
        raise AssertionError("the simulated reset did not happen")
    except DeviceFault:
        pass
    m = Machine(build, crumbs=m.crumb_bytes())
    status = m.status()
    crash = status["last_crash"]
    check(status["boot"] == 3 and crash == {"lane": "ui", "stage": "present", "seq": seq, "key": 0x20, "mode": 36,
                                             "len": len(scene_packets.demo()), "open": 2}, crumbs_json(status))
    m.fault_hook = lambda machine, name, args: (_ for _ in ()).throw(DeviceFault("reset")) \
        if name == "send_response" else None
    try:
        m.command(0x02, b"x")
    except DeviceFault:
        pass
    m = Machine(build, crumbs=m.crumb_bytes())
    status = m.status()
    check(status["last_crash"]["lane"] == "router" and status["last_crash"]["stage"] == "reply" and
          status["last_crash"]["key"] == 2 and status["boot"] == 4, crumbs_json(status))
    m.command(0x21)
    m.command(0x20, scene_packets.retained()["scene-retained.bin"])
    m.fault_hook = lambda machine, name, args: (_ for _ in ()).throw(DeviceFault("reset")) \
        if name == "panel_flush" and machine.calls.count("panel_flush") > 3 else None
    try:
        m.hold(1)
        raise AssertionError("no pump present")
    except DeviceFault:
        pass
    m = Machine(build, crumbs=m.crumb_bytes())
    status = m.status()
    check(status["last_crash"]["lane"] == "pump" and status["last_crash"]["stage"] == "present", crumbs_json(status))
    m = Machine(build, crumbs=m.crumb_bytes())
    m.status()
    block = m.ram_block[0]
    for offset in [0x0C, *range(0x20, 0x54, 4), 0x80, 0x84]:
        m.uc.mem_write(block + offset, b"\xff\xff\xff\xff")
    m.uc.mem_write(block + 0x1C, struct.pack("<I", 0xFFFFFFFE))
    m.uc.mem_write(block + 0x54, b"\x02")
    m.uc.mem_write(block + 0x58, b"\xff" * 8 + bytes([3, 255, 255, 0]) + bytes(8) + bytes([7, 0, 0, 0]) +
                   bytes(8) + bytes([7, 0, 0, 0]))
    m.uc.mem_write(hw.PANEL_BRIGHTNESS, b"\xff\xff")
    m.heap_base_free = 0xFFFFFFFF
    m.largest_gap = 0
    data = m.command(0x04)[2]
    widest = json.loads(data[1:].decode())
    check(len(data) < 560 and widest["last_crash"]["lane"] == "router" and widest["boot"] == 0xFFFFFFFF and
          widest["last_crash"]["len"] == 0xFFFFFFFF, f"{len(data)} {widest}")
    EVIDENCE["breadcrumbs"] = {"crash_status": crash, "widest_status_bytes": len(data)}


@test("1.1.6.4 RESET sizes the asset store without crowding out vector and undo allocations")
def test_store_sizes(build):
    for heap, kib in [(hw.HW_HEAP_FREE, 16), (145000, 32), (165000, 48), (194520, 64)]:
        m = Machine(build, heap_free=heap, largest_gap=HW_LARGEST_GAP)
        m.command(0x21)
        reply = m.command(0x20, scene_packets.reset(1))[2]
        check(reply[:2] == b"\x00\x29" and int.from_bytes(reply[-2:], "little") == kib, reply.hex())
        reply = m.command(0x20, scene_packets.retained()["scene-retained.bin"])[2]
        check(reply[4] == 0 and len(m.allocations) == 5, f"missing scene workspace at {heap} B")
        check(m.heap_free() >= 48 * 1024, f"stock reserve at {heap} B")
        m.command(0x22)
        check(not m.allocations, "store leaked on release")


@test("1.1.6.4 Hangul font: stock and compact callbacks agree for every mapped glyph")
def test_compact_font(build):
    font = 0x04455310
    glyph, draw, pixels = SCRATCH, SCRATCH + 128, SCRATCH + 256
    original, patched = stock_body(), application(build)
    check(original[0x043F9AD8 - LOAD:0x0443EA88 - LOAD] ==
          patched[0x043F9AD8 - LOAD:0x0443EA88 - LOAD], "Hangul cmaps or pixels changed")

    def callbacks(body):
        uc = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV32)
        uc.mem_map(LOAD & ~4095, 0x300000, u.UC_PROT_READ | u.UC_PROT_EXEC)
        uc.mem_write(LOAD, body)
        uc.mem_map(RETURN, 0x1000, u.UC_PROT_EXEC)
        uc.mem_map(SCRATCH, 0x2000, u.UC_PROT_READ | u.UC_PROT_WRITE)
        uc.mem_write(draw + 16, struct.pack("<I", pixels))
        for address in (0x04269328, 0x042693DC):
            uc.mem_write(address, struct.pack("<I", 0x8067))
        metrics, bitmap = struct.unpack_from("<II", body, font - LOAD)

        def call(address, *args):
            for i, value in enumerate(args):
                uc.reg_write(r.UC_RISCV_REG_X10 + i, value)
            uc.reg_write(r.UC_RISCV_REG_X1, RETURN)
            uc.reg_write(r.UC_RISCV_REG_X2, SCRATCH + 0x2000)
            uc.emu_start(address, RETURN, count=50000)
            check(uc.reg_read(r.UC_RISCV_REG_PC) == RETURN, "font callback did not return")
            return uc.reg_read(r.UC_RISCV_REG_X10)

        def render(cp):
            uc.mem_write(glyph, struct.pack("<I", font) + bytes(44))
            ok = call(metrics, font, glyph, cp, 0)
            if not ok:
                return None
            result = bytes(uc.mem_read(glyph, 32))
            uc.mem_write(glyph + 20, b"\x02")
            raw = call(bitmap, glyph, draw)
            uc.mem_write(glyph + 20, b"\x00")
            uc.mem_write(pixels, b"\x99" * 512)
            check(call(bitmap, glyph, draw) == draw, f"bitmap U+{cp:04X}")
            return result, raw, bytes(uc.mem_read(pixels, 512))
        return render

    stock, compact = callbacks(original), callbacks(patched)
    count = 0
    for offset in range(0x043F9AD8 - LOAD, 0x043F9F28 - LOAD, 24):
        start, length, _ = struct.unpack_from("<IHH", original, offset)
        for cp in range(start, start + length):
            expected = stock(cp)
            check(expected is not None and compact(cp) == expected, f"Hangul glyph U+{cp:04X}")
            count += 1
    check(count == 11536, "incomplete Hangul coverage")
    for cp in (0, 9, 32, 65, 0xD7A4, 0x10FFFF):
        check(compact(cp) == stock(cp), f"missing glyph U+{cp:04X}")
    EVIDENCE["hangul_glyphs"] = count


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path, required=True, help="build_runtime.py output (glasslycfw-N)")
    parser.add_argument("--image", type=Path, help="OTA built alongside this runtime")
    parser.add_argument("--report", type=Path)
    parser.add_argument("--expected", action="store_true",
                        help="write the right arm's canvas checksums into the step list and exit")
    args = parser.parse_args()
    global hw, image_path
    revision = json.loads((args.build / "build.json").read_text())["revision"]
    hw = Release1164 if revision >= 17 else Debug1151
    image_path = args.image or ROOT / "captures/firmware" / f"ota-{hw.IMAGE.split('-')[1]}-glasslycfw-{revision}.bin"
    if args.expected:
        path = ROOT / "tests/hardware" / f"steps-{revision}.json"
        doc = json.loads(path.read_text())
        got = canvas_checksums(args.build, 10)
        for step in doc["steps"]:
            if step["step"] in got:
                step["expect_reply_hex"] = got[step["step"]]
        path.write_text(json.dumps(doc, indent=2, ensure_ascii=False) + "\n")
        print(json.dumps(got, indent=2))
        return
    tests = [test_plain, test_router_gate, test_flush_gate, test_kick_gate, test_input_gate, test_ancs_gates, test_v11_input_peer, test_v12_head_imu, test_v13_light, test_text, test_left, test_right,
             test_dark_and_lease, test_eye_panel, test_steps_to_geometry, test_all_steps, test_canvas_timing, test_odd_payload, test_breadcrumbs]
    if revision >= 17:
        tests[:0] = [test_store_sizes, test_compact_font]
    if revision >= 18:
        tests.insert(0, test_panel_recovery)
    if revision >= 19:
        tests.insert(0, test_head_up_gate)
    if revision >= 20:
        tests.insert(0, test_frame_phase)
    if revision >= 21:
        tests.insert(0, test_power_off)
    for fn in tests:
        fn(args.build)
    report = {"format": "nimo-rv32-runtime-emulator-v2", "passed": RESULTS, "unicorn": u.__version__,
              "blob": str(args.build / "runtime.bin"), "hardware_tested": False,
              "strict": ["rv32imc", "aligned", "owned-regions", "task-stacks"], "evidence": EVIDENCE}
    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + "\n")
    print(f"PASS: {len(RESULTS)} RV32 emulator checks")


if __name__ == "__main__":
    main()
