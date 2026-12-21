"""Run the stock screen-power code of both Strix OS bases with a page open.

The screen controller, framebuffer power request, display exec, LCDC update and
panel driver are the stock instructions of the patched AP. Every function
outside those ranges returns at once from a stub."""
import struct
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import (
    UC_CPU_ARM_MAX, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP,
)

PATCHES = Path(__file__).resolve().parents[1] / "patches"
sys.path.insert(0, str(PATCHES))
import apply_patches
import build
from bases import CURRENT, LEGACY


@dataclass(frozen=True)
class Stock:
    code: tuple
    data_file: int
    screen_on: int
    auto_off: int
    exec: int
    set_power: int
    wake_display: int
    sem_take: int
    sem_try: int
    sem_post: int
    memset: int
    open: int
    errno: int
    lcdc_ready: int
    lcdc_busy: int
    ready_flags: tuple
    screen_state: int
    fb: int
    fb_requested: int
    fb_refresh: int
    fb_count: int
    panel: int


STOCK = {
    CURRENT.version: Stock(
        code=((0x1060FBEC, 0x1060FC40), (0x108420E4, 0x10842110), (0x108437A0, 0x108437FC),
              (0x10843410, 0x10843524), (0x10842ED4, 0x10842F62), (0x10843548, 0x1084361C), (0x10842E98, 0x10842ED4),
              (0x1062176C, 0x106218FC), (0x10620CF4, 0x10620D48), (0x10620DC8, 0x1062107A),
              (0x1061EE18, 0x1061F944), (0x106211C0, 0x10621248), (0x10621D7C, 0x10621D90),
              (0x10849278, 0x10849284), (0x10849338, 0x10849370)),
        data_file=0x40E20, screen_on=0x1060FBEC, auto_off=0x10843548, exec=0x10620DC8,
        set_power=0x1062176C, wake_display=0x10842D4C, sem_take=0x10819778, sem_try=0x1081A400,
        sem_post=0x10819F98, memset=0x1081A158, open=0x1093225C, errno=0x104A87E4, lcdc_ready=0x106205CC, lcdc_busy=0x1061E67C,
        ready_flags=(0x19644E79, 0x19D8B0F4, 0x1970E24D), screen_state=0x19D8B0F8, fb=0x1824A8C0,
        fb_requested=0x2E5, fb_refresh=0x298, fb_count=0x1E4, panel=0x19D8C4FC),
    LEGACY.version: Stock(
        code=((0x10747E00, 0x10747E6C), (0x10759338, 0x1075936C), (0x1075A7BC, 0x1075A82C),
              (0x1075A448, 0x1075A570), (0x10759F5C, 0x1075A004), (0x1075A570, 0x1075A644), (0x10759F20, 0x10759F5C),
              (0x1075656C, 0x107566FC), (0x10755BC0, 0x10755C2C), (0x10755C2C, 0x10755EE4),
              (0x10754034, 0x10754A08), (0x10755FC0, 0x10756048), (0x10756B58, 0x10756B68),
              (0x10823BE0, 0x10823BF0), (0x10823C90, 0x10823CD4)),
        data_file=0x3D838, screen_on=0x10747E00, auto_off=0x1075A570, exec=0x10755C2C,
        set_power=0x1075656C, wake_display=0x10759DD4, sem_take=0x10941758, sem_try=0x10941650,
        sem_post=0x10940A48, memset=0x10940FD0, open=0x10863524, errno=0x105CEE28, lcdc_ready=0x107556FC, lcdc_busy=0x10753908,
        ready_flags=(0x1977BA78, 0x1980F5FC, 0x1980F58D), screen_state=0x1980F600, fb=0x1832D5C8,
        fb_requested=0x21D, fb_refresh=0x1CC, fb_count=0x1C4, panel=0x19C7A4B0),
}

FIELDS = ("ctx_size", "disp_own", "disp_dirty", "disp_clear", "disp_pan_pending", "eyes", "page_open")
STACK, CTX, DRIVER, MONITOR, ERRNO, STOP = 0x202F0000, 0x20010000, 0x20040000, 0x20041000, 0x20042000, 0x202FFFF0
FBIO_PAN, FBIO_POWER = 0x2818, 0x102
TIMED_OUT, REFUSED = -110, -16


def context_layout(base):
    source = '#include "cfw.h"\n#include <stddef.h>\nconst unsigned layout[] = {sizeof(customCfwContext), CFW_CTX_MAGIC, FBD_FIELDS};\n'
    source = source.replace("FBD_FIELDS", ", ".join(f"offsetof(customCfwContext, {f})" for f in FIELDS))
    with tempfile.TemporaryDirectory() as d:
        c, o = Path(d) / "layout.c", Path(d) / "layout.o"
        c.write_text(source)
        subprocess.run([build.CLANG, *build.CFLAGS, "-I", build.generated_dir(base), "-c", str(c), "-o", str(o)], check=True)
        data, sections = build._parse_elf(str(o))
        rodata = next(s for s in sections if build._is_rodata(s) and s["size"])
        words = struct.unpack_from(f"<{2 + len(FIELDS)}I", data, rodata["offset"])
    return words[0], words[1], dict(zip(FIELDS, words[2:]))


class Glasses:
    def __init__(self, base, ap, funcs, module_va, layout):
        self.base, self.stock, self.funcs, self.module_va = base, STOCK[base.version], funcs, module_va
        self.size, self.magic, self.field = layout
        self.timeouts = self.presented = self.now = 0
        self.asked = self.posted = False
        self.panel_log, self.power_log = [], []
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.ctl_set_cpu_model(UC_CPU_ARM_MAX)
        for address, size in ((build.BASE, 0xA10000), (0x18000000, 0x2000000), (0x20000000, 0x300000)):
            u.mem_map(address, size)
        u.mem_write(build.BASE, ap)
        u.mem_write(0x18000000, ap[self.stock.data_file:self.stock.data_file + 0x250000])
        u.reg_write(UC_ARM_REG_C1_C0_2, 0xF << 20)
        u.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        names = {a["address"] & ~1: a["alias"] for a in build.resolve_all(apply_patches.stock_ap_from_cache(base), base)}
        s = self.stock
        names.update({s.wake_display: "wake_display", s.sem_take: "sem_take", s.sem_try: "sem_try", s.sem_post: "sem_post",
                      s.memset: "memset", s.open: "open", s.errno: "errno", s.lcdc_ready: "lcdc_ready", s.lcdc_busy: "lcdc_ready"})
        self.names = names
        self.code = (*s.code, (module_va, module_va + 0x18000))
        for flag in s.ready_flags:
            u.mem_write(flag, b"\1")
        registry, layout_ = base.literals["rnlink_registry"][0], base.layout
        callback = base.literals["launcher_file_callback"][0] if base is CURRENT else (module_va + funcs["cfw_rx_data"]) | 1
        self.put(registry, callback)
        self.put(registry + layout_["RN_SUB"], CTX)
        u.mem_write(registry + layout_["RN_USED"], b"\1")
        u.mem_write(registry + layout_["RN_BUSINESS"], b"\x12" if base is CURRENT else b"\xf0")
        self.put(CTX, self.magic)
        self.put(CTX + self.field["ctx_size"], self.size)
        self.ctx(eyes=3, page_open=1)
        self.put(DRIVER, 7)
        u.hook_add(UC_HOOK_CODE, self.step)

    def put(self, address, value):
        self.u.mem_write(address, struct.pack("<I", value))

    def word(self, address):
        return struct.unpack("<I", self.u.mem_read(address, 4))[0]

    def byte(self, address):
        return self.u.mem_read(address, 1)[0]

    def ctx(self, **values):
        for name, value in values.items():
            self.u.mem_write(CTX + self.field[name], bytes([value]))

    def state(self, name):
        return self.byte(CTX + self.field[name])

    @property
    def panel(self):
        return self.byte(self.stock.panel)

    @property
    def requested(self):
        return self.byte(self.stock.fb + self.stock.fb_requested)

    @property
    def screen(self):
        return self.byte(self.stock.screen_state)

    def lit(self, on):
        self.u.mem_write(self.stock.panel, bytes([on]))
        self.u.mem_write(self.stock.screen_state, bytes([on]))
        self.u.mem_write(self.stock.fb + self.stock.fb_requested, bytes([on]))

    def fold(self, folded):
        self.u.mem_write(MONITOR + 0x0E, bytes([folded]))

    def step(self, u, address, size, _):
        if address == STOP or any(lo <= address < hi for lo, hi in self.code):
            return
        read, write = u.reg_read, u.reg_write
        a, b, c, lr = (read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_LR))
        if address == STOP - 0x10:
            write(UC_ARM_REG_R0, 0 if self.posted else TIMED_OUT & 0xFFFFFFFF)
            self.timeouts += not self.posted
            write(UC_ARM_REG_PC, self.resume)
            return
        name, result = self.names.get(address), 0
        if name == "memset":
            u.mem_write(a, bytes([b & 255]) * c)
            result = a
        elif name == "os_get_tick_count":
            self.now += 1
            result = self.now
        elif name == "wake_display":
            self.asked = True
        elif name == "sem_try":
            result = 0xFFFFFFFF
        elif name == "sem_post":
            self.posted = True
        elif name == "sem_take":
            if self.asked:
                self.asked = self.posted = False
                self.resume = lr
                write(UC_ARM_REG_LR, (STOP - 0x10) | 1)
                write(UC_ARM_REG_PC, self.stock.exec | 1)
                return
            self.timeouts += 1
            result = TIMED_OUT & 0xFFFFFFFF
        elif name in ("open", "lcdc_ready"):
            result = 7
        elif name == "ioctl" and b == FBIO_POWER:
            self.power_log.append(c)
            write(UC_ARM_REG_R0, c)
            write(UC_ARM_REG_PC, self.stock.set_power | 1)
            return
        elif name == "ioctl" and b == FBIO_PAN:
            self.put(self.stock.fb + self.stock.fb_count, 1)
            u.mem_write(self.stock.fb + 0x90, b"\2")
            self.asked = True
        elif name == "lcdc_update_self":
            self.presented += 1
            self.put(self.stock.fb + self.stock.fb_count, 0)
        elif name == "errno":
            result = ERRNO
        elif name in ("lv_display_get_default", "lv_display_get_driver_data"):
            result = DRIVER
        elif name in ("monitor_manager_instance", "monitor_manager_input"):
            result = MONITOR
        elif name == "display_is_screen_on":
            result = self.screen
        write(UC_ARM_REG_R0, result)
        write(UC_ARM_REG_PC, lr)

    def call(self, target, *args):
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.u.reg_write(register, value & 0xFFFFFFFF)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, STOP | 1)
        before = self.panel
        self.u.emu_start(target | 1, STOP, count=20_000_000)
        assert self.u.reg_read(UC_ARM_REG_PC) == STOP and self.u.reg_read(UC_ARM_REG_SP) == STACK
        if self.panel != before:
            self.panel_log.append(self.panel)
        return struct.unpack("<i", struct.pack("<I", self.u.reg_read(UC_ARM_REG_R0)))[0]

    def module(self, name, *args):
        return self.call(self.module_va + self.funcs[name], CTX, *args)

    def present(self):
        self.module("cfw_page_present")
        if self.asked:
            self.asked = False
            self.call(self.stock.exec)


def built(base):
    stock = apply_patches.stock_ap_from_cache(base)
    spec = apply_patches.load_spec(base)
    ap = apply_patches.apply(stock, spec)
    module_va = int(spec["module_va"], 16)
    build.write_fw_header(build.resolve_all(stock, base), base)
    blob, funcs = build.compile_blob(str(PATCHES / "patches_main.c"), module_va, base)
    assert blob == ap[module_va - build.BASE:module_va - build.BASE + len(blob)], "requires matching clang output"
    return ap, funcs, module_va, context_layout(base)


def check(base):
    image = built(base)

    g = Glasses(base, *image)
    g.lit(0)
    assert g.module("cfw_disp_wake") == 1
    assert (g.panel, g.screen, g.requested, g.timeouts) == (1, 1, 1, 0)

    g = Glasses(base, *image)
    g.lit(0)
    g.ctx(disp_own=1)
    g.call(g.stock.screen_on, 1)
    assert (g.panel, g.screen, g.requested, g.timeouts) == (1, 1, 1, 0)
    assert g.state("disp_dirty") == g.state("disp_clear") == 1 and g.presented == 0
    g.present()
    assert g.presented == 1 and not g.state("disp_dirty") and not g.state("disp_pan_pending")

    g.call(g.stock.auto_off)
    assert (g.panel, g.screen, g.requested, g.timeouts) == (1, 1, 0, 0) and g.presented == 2
    g.module("cfw_disp_keep_power")
    assert g.requested == 1 and g.power_log[-1] == 1
    g.present()
    assert g.presented == 3 and g.panel == 1

    g.fold(1)
    g.call(g.stock.auto_off)
    assert (g.panel, g.screen, g.requested, g.timeouts) == (0, 0, 0, 0)
    g.present()
    assert (g.panel, g.presented) == (0, 3) and g.state("disp_dirty") == 1
    g.fold(0)
    g.call(g.stock.screen_on, 1)
    g.present()
    assert (g.panel, g.screen, g.presented, g.timeouts) == (1, 1, 4, 0)

    g.fold(1)
    g.call(g.stock.auto_off)
    g.fold(0)
    g.now += 5000
    g.present()
    assert (g.panel, g.screen, g.timeouts) == (1, 1, 0) and g.presented == 5
    print(f"Strix OS {base.version}: page on a dark panel, screen timeout, fold and unfold passed")


if __name__ == "__main__":
    for base in (CURRENT, LEGACY):
        check(base)
