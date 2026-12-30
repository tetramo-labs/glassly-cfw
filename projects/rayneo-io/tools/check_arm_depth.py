"""Follow the phone's height and depth setting through the patched 1.0.8.13 AP.

The launcher's JSON handler, the framebuffer driver, the display exec, the module's
hook and the LCDC update are the stock and compiled instructions. Only loggers,
storage, locks, the heap, the panel's registers and one function with an
instruction Unicorn lacks (csneg) are stubs."""
import json
import struct

from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2

from check_arm_display import CURRENT, DRIVER, Glasses, STOP, built

HANDLE_SETTING, JSON_INIT, FB_IOCTL = 0x10596020, 0x106F37D8, 0x106218FC
FB, FB_ROW, FB_BASE_COLUMNS, FB_PANEL = 0x1824A8C0, 0x2D4, 0x2D0, 0x29C
LCDC_COLUMNS = CURRENT.literals["LCDC_STATE"][0] + CURRENT.layout["LCDC_COL_OFFSETS"]
LV_DISPLAY_READY = 0x19644E79
FACTORY_READY, FACTORY_PARAMS = 0x196BE3AE, 0x196BE3B0
EYES, MARGIN = (0x20290040, 0x2027B5C0), 16
STRING, HEAP = 0x20050000, 0x20060000
RAM_CODE, RAM_CODE_FILE, RAM_CODE_SIZE = 0x100000, 0x6BF0, 0x14000
STUBS = {
    0x105374C4: "log", 0x104AD574: "log", 0x104D1950: "log", 0x10537464: "log", 0x10794C40: "log",
    0x104B0374: "malloc", 0x104B0360: "free", 0x106F5508: "preference_write", 0x105A97E4: "prompter_active",
    0x10591880: "display_monitor", 0x1058A4E4: "report", 0x10588FCC: "status_manager", 0x10842894: "notify",
    0x1093192A: "ioctl", 0x10842D4C: "wake_display", 0x10819958: "lock", 0x1081A0D0: "unlock",
    0x1061E154: "lcdc_wait", 0x108492AC: "lcdc", 0x104824D4: "eye_source", 0x1061FE38: "lcdc",
    0x1061B470: "lcdc", 0x1061B4A0: "lcdc", 0x1061B4BC: "lcdc", 0x1061E690: "lcdc", 0x1061E5C8: "lcdc",
    0x104B3AD4: "delay", 0x10482410: "lcdc", 0x10482478: "lcdc", 0x1045551C: "lcdc", 0x1061ED78: "clear",
    0x1000B8: "memset", 0x1000A0: "memcpy", 0x1000CE: "memcpy", 0x106206DC: "split_shift", 0x106205CC: "lcdc_ready", 0x1061E67C: "lcdc_ready", 0x1081A308: "lcdc",
}


class Wearer(Glasses):
    def __init__(self, *image):
        self.whole_ap = False
        super().__init__(CURRENT, *image)
        self.u.mem_map(RAM_CODE, 0x40000)
        self.u.mem_write(RAM_CODE, image[0][RAM_CODE_FILE:RAM_CODE_FILE + RAM_CODE_SIZE])
        self.brk, self.sources = HEAP, []
        self.lit(1)
        self.ctx(disp_own=1)
        self.u.mem_write(LV_DISPLAY_READY, b"\1")
        self.u.mem_write(FB + FB_BASE_COLUMNS, bytes([8, 8, 0, 0]))
        self.put(FB + FB_PANEL, 0)
        self.whole_ap = True
        self.call(JSON_INIT, 0)

    def step(self, u, address, size, data):
        if not self.whole_ap or address >= STOP - 0x10:
            return super().step(u, address, size, data)
        stub = STUBS.get(address)
        if stub is None:
            return
        read, write = u.reg_read, u.reg_write
        a, b, c, lr = (read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_LR))
        result = 0
        if stub == "malloc":
            result, self.brk = self.brk, self.brk + ((a + 15) & ~7)
        elif stub == "memset":
            u.mem_write(a, bytes([b & 255]) * c)
            result = a
        elif stub == "memcpy":
            u.mem_write(a, bytes(u.mem_read(b, c)))
            result = a
        elif stub == "display_monitor" or stub == "status_manager":
            result = DRIVER
        elif stub == "lcdc_ready":
            result = 7
        elif stub == "wake_display":
            self.asked = True
        elif stub == "ioctl":
            write(UC_ARM_REG_R0, FB)
            write(UC_ARM_REG_PC, FB_IOCTL | 1)
            return
        elif stub == "split_shift":
            total = a - (a >> 31 << 32)
            columns = max(-8, min(8, int(total / 4) * 4))
            u.mem_write(b, struct.pack("b", total - columns))
            u.mem_write(c, struct.pack("b", columns))
        elif stub == "eye_source":
            self.sources.append(b)
        write(UC_ARM_REG_R0, result)
        write(UC_ARM_REG_PC, lr)

    def setting(self, command):
        text = json.dumps(command).encode() + b"\0"
        self.u.mem_write(STRING + 16, text)
        self.u.mem_write(STRING, struct.pack("<III", (len(text) + 16) & ~15 | 1, len(text) - 1, STRING + 16))
        self.asked, self.sources = False, []
        self.call(HANDLE_SETTING, DRIVER, STRING)
        redraw, self.asked = self.asked, False
        if redraw:
            self.call(self.stock.exec)
        return redraw

    def shifts(self):
        return tuple(eye + MARGIN - source for eye, source in zip(EYES, self.sources))

    def height(self):
        return self.byte(FB + FB_ROW)

    def columns(self):
        return tuple(self.u.mem_read(LCDC_COLUMNS, 2))

def display_config(height, distance):
    data = json.dumps({"height": height, "distance": distance})
    return {"cmd": "display_config", "payload": {"value": 0, "mode": 0, "data": data}}


def check():
    image = built(CURRENT)

    g = Wearer(*image)
    assert not g.setting({"cmd": "display_config", "payload": {"height": 6, "distance": 3}}) and g.height() == 0

    g = Wearer(*image)
    for level, row in enumerate((60, 48, 36, 24, 12, 0), 1):
        assert g.setting(display_config(level, 2)) and len(g.sources) == 2
        assert (g.height(), g.shifts()) == (row, (0, 0)), (level, g.height(), g.shifts())

    seen = {}
    for distance in (1, 2, 3):
        g = Wearer(*image)
        g.setting(display_config(3, 2 if distance != 2 else 1))
        assert g.setting(display_config(3, distance)) and len(g.sources) == 2
        seen[distance] = (g.columns(), g.shifts())
    assert seen == {1: ((16, 0), (4, -4)), 2: ((8, 8), (0, 0)), 3: ((8, 8), (-4, 4))}, seen

    seen = {}
    for distance in (1, 2, 3):
        g = Wearer(*image)
        g.u.mem_write(FACTORY_READY, b"\1")
        g.u.mem_write(FACTORY_PARAMS, b"".join(
            struct.pack("<bbxxi", left, right, depth) for left, right, depth in ((14, -14, 1500), (2, -2, 3000), (-6, 6, 5000))))
        g.setting(display_config(3, 2 if distance != 2 else 1))
        assert g.setting(display_config(3, distance))
        seen[distance] = (g.columns(), g.shifts())
    assert seen == {1: ((16, 0), (3, -3)), 2: ((8, 8), (1, -1)), 3: ((4, 12), (-1, 1))}, seen
    print("Strix OS 1.0.8.13: six heights and three depths reach both eyes, with and without factory depth data")


if __name__ == "__main__":
    check()
