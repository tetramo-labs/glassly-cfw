"""Runs the built glassly.o on an emulated Cortex-M33 against a stock AP image, with the firmware calls it makes
answered here: the last check before the object goes onto glasses.

    python3 emulate.py AP_IMAGE

AP_IMAGE is the ap.bin fingerprints.py takes. Needs the unicorn package. The object is loaded the way the glasses'
loader does it (allocated sections, R_ARM_ABS32 only), its start function creates the task, and the task is fed a
frame file and scene files; the page it draws and the status JSON it sends are compared with what they must hold.

The files in app_scene/ were written by the Glassly app's iOS driver code (HallidayG2Scene and MemoMindOneRenderer,
2026-12-10) for four frames in a row: a label, a rounded rectangle outline at x 20, a filled circle of level 9
centred on (330, 250) and a line; the rectangle gliding to x 400 under host frame number 6; another label; a
blank frame. They show that the module runs what the phone really sends, text images and transitions included.
"""
import re
import struct
import sys
from pathlib import Path

import unicorn as u
from unicorn import arm_const as r

import frame
import scene

HERE = Path(__file__).resolve().parent
CODE, RODATA = 0x10190000, 0x17EEC7FC
MODULE, STACK, HEAP, PAGE, SCRATCH = 0x20000000, 0x30000000, 0x40000000, 0x50000000, 0x60000000
HEAP_BYTES = 8 << 20
PAGE_W, PAGE_H = 688, 660
RETURN = 0x70000000
# The posture state byte glassly.c reads; it lies in RAM the image's read-only data is mapped next to.
HEAD_STATE = 0x1823A1BC
FRAME, LOCK = "/data2/upload/g.fr", "/data2/pngplayer.lock"


def functions():
    source = (HERE / "glassly.c").read_text()
    return {int(address, 16): name for name, address in re.findall(r"#define (os_\w+) FN\(.*, (0x[0-9a-f]+)\)", source)}


class Glasses:
    def __init__(self, image, module):
        self.mu = u.Uc(u.UC_ARCH_ARM, u.UC_MODE_THUMB | u.UC_MODE_MCLASS)
        mu = self.mu
        mu.ctl_set_cpu_model(u.arm_const.UC_CPU_ARM_CORTEX_M33)
        size = (len(image) + 0xFFF) & ~0xFFF
        mu.mem_map(CODE, size)
        mu.mem_write(CODE, image)
        mu.mem_map(RODATA & ~0xFFF, size + 0x1000)
        mu.mem_write(RODATA, image)
        mu.mem_write(HEAD_STATE, b"\0")
        for base, length in ((STACK, 0x10000), (HEAP, HEAP_BYTES), (PAGE, 0x400000), (SCRATCH, 0x1000), (RETURN, 0x1000)):
            mu.mem_map(base, length)
        self.files = {}
        self.open_files = {}
        self.blocks = {}
        self.heap_top = HEAP
        self.clock_ms = 1000
        self.sleeps = 0
        self.pans = 0
        self.pan_result = 0
        self.task = None
        self.sent = []
        self.json = {}
        self.calls = functions()
        self.load(module)
        mu.hook_add(u.UC_HOOK_CODE, self.firmware, begin=CODE, end=CODE + len(image))

    def load(self, data):
        """Places the allocated sections one after another and applies R_ARM_ABS32, as the loader on the glasses does."""
        mu = self.mu
        shoff, = struct.unpack_from("<I", data, 32)
        shentsize, shnum = struct.unpack_from("<HH", data, 46)
        sections = [struct.unpack_from("<10I", data, shoff + i * shentsize) for i in range(shnum)]
        mu.mem_map(MODULE, 0x40000)
        address, base = MODULE, {}
        for index, (_, kind, flags, _, offset, size, *_rest) in enumerate(sections):
            if flags & 2 and size:
                address = (address + 3) & ~3
                base[index] = address
                if kind != 8:
                    mu.mem_write(address, data[offset:offset + size])
                address += size
        for _, kind, _, _, offset, size, link, info, _, entsize in sections:
            if kind != 9 or info not in base:
                continue
            for at in range(offset, offset + size, entsize):
                where, r_info = struct.unpack_from("<II", data, at)
                if r_info & 0xFF != 2:
                    raise SystemExit(f"The object still has a relocation of type {r_info & 0xFF}; build.sh resolves all but type 2.")
                value, _, _, _, shndx = struct.unpack_from("<IIBBH", data, sections[link][4] + (r_info >> 8) * 16 + 4)
                place = base[info] + where
                word, = struct.unpack("<I", mu.mem_read(place, 4))
                mu.mem_write(place, struct.pack("<I", (word + value + base[shndx]) & 0xFFFFFFFF))
        init = next(i for i, s in enumerate(sections) if s[1] == 14)
        self.start, = struct.unpack("<I", mu.mem_read(base[init], 4))

    def text(self, address):
        out = bytearray()
        while (byte := self.mu.mem_read(address + len(out), 1)[0]):
            out.append(byte)
        return out.decode()

    def firmware(self, mu, address, _size, _user):
        name = self.calls.get(address)
        if name is None:
            raise SystemExit(f"The module ran firmware code at {address:#x} that glassly.c does not name.")
        a = [mu.reg_read(x) for x in (r.UC_ARM_REG_R0, r.UC_ARM_REG_R1, r.UC_ARM_REG_R2, r.UC_ARM_REG_R3)]
        result = getattr(self, name)(*a)
        if result is not None:
            mu.reg_write(r.UC_ARM_REG_R0, result & 0xFFFFFFFF)
        mu.reg_write(r.UC_ARM_REG_PC, mu.reg_read(r.UC_ARM_REG_LR) | 1)

    def os_open(self, path, flags, *_):
        name = self.text(path)
        if flags & 4:
            self.files[name] = bytearray()
        if name != "/dev/fb0" and name not in self.files:
            return -1
        fd = 3 + len(self.open_files)
        while fd in self.open_files:
            fd += 1
        self.open_files[fd] = [name, 0]
        return fd

    def os_close(self, fd, *_):
        del self.open_files[fd]
        return 0

    def os_read(self, fd, to, count, *_):
        name, at = self.open_files[fd]
        chunk = bytes(self.files[name][at:at + min(count, 4096)])
        self.mu.mem_write(to, chunk)
        self.open_files[fd][1] += len(chunk)
        return len(chunk)

    def os_write(self, fd, source, count, *_):
        self.files[self.open_files[fd][0]] += self.mu.mem_read(source, count)
        return count

    def os_unlink(self, path, *_):
        return 0 if self.files.pop(self.text(path), None) is not None else -1

    def os_ioctl(self, _fd, request, argument, *_):
        if request == 0x2801:
            self.mu.mem_write(argument, struct.pack("<BBHHBB", 12, 0, PAGE_W, PAGE_H, 1, 0))
        elif request == 0x2802:
            self.mu.mem_write(argument, struct.pack("<IIHBBIIII", PAGE, PAGE_W * 3 * PAGE_H * 2, PAGE_W * 3, 0, 24, PAGE_W, PAGE_H * 2, 0, 0))
        elif request == 0x2818:
            self.pans += 1
            return self.pan_result
        else:
            raise SystemExit(f"The module sent ioctl {request:#x}, which glassly.c does not name.")
        return 0

    def os_mmap(self, *_):
        return PAGE

    def os_malloc(self, size, *_):
        address = (self.heap_top + 7) & ~7
        if address + size > HEAP + HEAP_BYTES:
            return 0
        self.heap_top = address + size
        self.blocks[address] = size
        return address

    def os_free(self, address, *_):
        if address not in self.blocks:
            raise SystemExit(f"The module freed {address:#x}, which it was never given.")
        del self.blocks[address]

    def os_mallinfo(self, to, *_):
        used = sum(self.blocks.values())
        self.mu.mem_write(to, struct.pack("<7i", HEAP_BYTES, 1, len(self.blocks), HEAP_BYTES - used, used, HEAP_BYTES - used, 0))
        return to

    def os_clock_gettime(self, clock, to, *_):
        if clock != 1:
            raise SystemExit(f"The module read clock {clock}; only the monotonic clock is traced.")
        self.mu.mem_write(to, struct.pack("<qii", self.clock_ms // 1000, self.clock_ms % 1000 * 1000000, 0))
        return 0

    def os_getpid(self, *_):
        return 7

    def os_usleep(self, microseconds, *_):
        self.clock_ms += max(1, microseconds // 1000)
        self.sleeps += 1
        if self.sleeps >= self.stop_at:
            self.mu.emu_stop()
        return 0

    def os_task_create(self, name, priority, stack, entry):
        self.task = (self.text(name), priority, stack, entry)
        return 8

    def os_lcd_control(self, *_):
        return 0

    def os_bus_publish(self, *_):
        return 0

    def os_battery(self, *_):
        return 80

    def os_display_on(self, *_):
        return 0

    def os_errno(self, *_):
        self.mu.mem_write(SCRATCH, struct.pack("<i", 28))
        return SCRATCH

    def os_json_object(self, *_):
        self.json = {}
        return SCRATCH + 0x100

    def os_json_string(self, _object, name, value, *_):
        self.json[self.text(name)] = self.text(value)
        return SCRATCH + 0x200

    def os_json_delete(self, *_):
        return None

    def os_link_send(self, link, business, command, _object):
        self.sent.append((self.text(link), business, command, dict(self.json)))

    def run(self, entry, until_sleeps=None):
        mu = self.mu
        self.stop_at = self.sleeps + until_sleeps if until_sleeps else 1 << 60
        if entry is not None:
            mu.reg_write(r.UC_ARM_REG_SP, STACK + self.stack_bytes)
            mu.reg_write(r.UC_ARM_REG_LR, RETURN | 1)
            mu.reg_write(r.UC_ARM_REG_R0, 0)
            mu.reg_write(r.UC_ARM_REG_R1, 0)
            start = entry
        else:
            start = mu.reg_read(r.UC_ARM_REG_PC) | 1
        mu.emu_start(start, RETURN, count=400_000_000)

    def green(self, x, y):
        return self.mu.mem_read(PAGE + (90 + y) * PAGE_W * 3 + (24 + x) * 3 + 1, 1)[0]

    def drop(self, data, sleeps=8):
        self.files[FRAME] = bytearray(data)
        del self.sent[:]
        self.run(None, sleeps)
        return [m[3] for m in self.sent if "frame" in m[3]]


def check(condition, what):
    if not condition:
        raise SystemExit(f"FAIL: {what}")


def main():
    image = Path(sys.argv[1]).read_bytes()
    glasses = Glasses(image, (HERE / "glassly.o").read_bytes())
    glasses.stack_bytes = 0x1000
    glasses.run(glasses.start)
    check(glasses.task is not None, "the start function created no task on the image the module was traced for")
    name, priority, stack, entry = glasses.task
    check((name, priority) == ("glassly", 100) and entry & 1, "the task is 'glassly' at priority 100 with a Thumb entry")
    glasses.stack_bytes = stack
    glasses.run(entry, 3)
    check(bytes(glasses.files["/tmp/glassly.mod"]) == b"up\n", "the task wrote its start marker")

    glasses.run(None, 210)
    hello = [m for m in glasses.sent if "frame" not in m[3]][-1]
    check(hello[:3] == ("glasses", 1, 8), "the hello goes out on the glasses link as business 1 command 8")
    check(hello[3]["glassly"] == "3" and hello[3]["scene"] == "640x480" and hello[3]["head"] == "0", f"hello fields: {hello[3]}")
    check(0 < int(hello[3]["heap"]) <= HEAP_BYTES >> 10, "the hello carries the free heap in KiB")

    pixels = frame.test_pixels()
    status = glasses.drop(frame.encode(pixels, 7, wake=6, flags=4))
    check(status == [{"glassly": "3", "head": "0", "frame": "7", "pan": "0"}], f"a frame file is answered: {status}")
    check(glasses.green(0, 0) == pixels[0] and glasses.green(639, 479) == pixels[-1] and glasses.green(320, 100) == 0, "the frame is on the page")
    check(bytes(glasses.files[LOCK]) == b"7\n", "the lock holds the task's pid")

    epoch = 0x4E35
    white = (1, 1, scene.record(scene.RECT_FILL, 15, 0, 100, 50, 40, 20))
    gray = (2, 1, scene.record(scene.RECT_FILL, 5, 0, 120, 60, 40, 20))
    status = glasses.drop(scene.scene_file([scene.reset(epoch, 1), scene.show(epoch, 2, [white, gray])], 21))
    check(len(status) == 1 and status[0]["frame"] == "21" and status[0]["pan"] == "0", f"a scene file is answered: {status}")
    check(status[0]["done"] == "2" and status[0]["rc"] == "0", f"both messages ran: {status}")
    check(status[0]["reply"].startswith("26020000354e"), f"the reply is the SHOW's, applied in the phone's epoch: {status}")
    check(glasses.green(0, 0) == 0 and glasses.green(639, 479) == 0, "the frame under the scene is gone")
    check([glasses.green(*p) for p in ((100, 50), (119, 59), (139, 50), (120, 60), (159, 79))] == [255, 255, 255, 85, 85], "both rectangles are drawn, the gray one on top")
    check([glasses.green(*p) for p in ((99, 50), (100, 49), (140, 59), (160, 79))] == [0, 0, 0, 0], "nothing is drawn around them")

    pans = glasses.pans
    move = scene.show(epoch, 3, [white, gray], flags=scene.PRESENT | scene.TAG, ops=scene.glide(1, 200, 0, 10))
    glasses.files[FRAME] = bytearray(scene.scene_file([move], 22))
    del glasses.sent[:]
    glasses.run(None, 80)
    check(any(m[3].get("settled") == "3" for m in glasses.sent), f"the glide's end is reported with its tag: {[m[3] for m in glasses.sent]}")
    check(glasses.pans - pans >= 8, "the glide was shown frame by frame")
    check([glasses.green(*p) for p in ((300, 50), (339, 69), (299, 50), (340, 50), (100, 50))] == [255, 255, 0, 0, 0], "the white rectangle ends 200 px to the right")

    status = glasses.drop(scene.scene_file([scene.show(epoch + 1, 4, [white])], 23))
    check(status[0]["done"] == "0" and status[0]["rc"] == "3" and status[0]["reply"].startswith("26040001354e"), f"another epoch is answered STALE: {status}")

    glasses.pan_result = -1
    status = glasses.drop(scene.scene_file([scene.show(epoch, 5, [gray])], 24), sleeps=30)
    check(status[0]["pan"] == "-1" and status[0]["done"] == "1", f"a refused pan is reported: {status}")
    glasses.pan_result = 0

    held = len(glasses.blocks)
    status = glasses.drop(frame.encode(pixels, 25, wake=6, flags=4))
    check(status[0]["pan"] == "0" and glasses.green(0, 0) == pixels[0], "a frame file takes the page back")
    check(len(glasses.blocks) < held and not glasses.blocks, f"the scene's memory went back to the heap: {len(glasses.blocks)} blocks left")

    status = glasses.drop(scene.scene_file([scene.reset(epoch, 6), scene.show(epoch, 7, [white])], 26))
    check(status[0]["done"] == "2" and glasses.green(100, 50) == 255 and glasses.green(0, 0) == 0, "the scene starts again after a frame")
    del glasses.files[LOCK]
    glasses.run(None, 40)
    check(not glasses.blocks, "a lost lock gives the scene's memory back")

    app = sorted((HERE / "app_scene").glob("*.gls"))
    status = glasses.drop(app[0].read_bytes())
    check(status[0]["done"] == "3" and status[0]["rc"] == "0" and status[0]["pan"] == "0", f"the app's first frame runs: reset, text image, show: {status}")
    check(glasses.green(330, 250) == 153 and glasses.green(120, 100) == 255 and glasses.green(120, 140) == 0, "the app's circle and rectangle outline are drawn")
    check(any(glasses.green(x, 36) for x in range(22, 140)), "the app's label is drawn from its image")
    glasses.files[FRAME] = bytearray(app[1].read_bytes())
    del glasses.sent[:]
    glasses.run(None, 80)
    check(any(m[3].get("settled") == "6" for m in glasses.sent), f"the app's glide ends with the host frame number: {[m[3] for m in glasses.sent]}")
    check(glasses.green(500, 100) == 255 and glasses.green(120, 100) == 0, "the rectangle ends at x 400")
    status = glasses.drop(app[2].read_bytes())
    check(status[0]["done"] == "2" and status[0]["rc"] == "0", f"the app's new label runs: {status}")
    status = glasses.drop(app[3].read_bytes())
    check(status[0]["done"] == "1" and status[0]["rc"] == "0" and glasses.green(330, 250) == 0 and glasses.green(500, 100) == 0, f"the app's hide blanks the page: {status}")
    print("OK")


if __name__ == "__main__":
    main()
