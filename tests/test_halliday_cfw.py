import ftplib
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest
from unittest import mock

from glassly_flasher.devices import halliday_cfw as cfw
from glassly_flasher.devices import halliday_ftp as ftp
from glassly_flasher.devices import halliday_hook as hook
from glassly_flasher.devices.base import FlashError
from glassly_flasher.devices.halliday_link import require_build

KEY = "1:00000000-0000-0000-0000-00000000000a"
NEWER = "1:00000000-0000-0000-0000-00000000000b"


def mmkv_record(record):
    text = json.dumps(record).encode()
    inner = bytes([len(text) | 0x80, len(text) >> 7]) + text
    return b"\x10device_bond_keys" + bytes([len(inner) | 0x80, len(inner) >> 7]) + inner


def romfs_entry(name, kind, following, spec, data=b""):
    padded = name.encode() + b"\0" * (16 - len(name) % 16)
    return struct.pack(">IIII", following | kind, spec, len(data), 0) + padded + data + b"\0" * (-len(data) % 16)


AP_SIZE = 6126500
ROMFS_2279 = 0x2803F8


def synthetic_ap(rcs, root=ROMFS_2279):
    """A build 2279 sized AP image whose ROMFS at root holds /init.d/rcS, with a stray ROMFS magic in front of it."""
    image = bytearray(hook.BOOT_MAGIC + b"\xa5" * (AP_SIZE - 4))
    image[0x1000:0x1010] = b"-rom1fs-\0\0\0\0\0\0\0\0"
    volume = b"-rom1fs-" + struct.pack(">II", 4096, 0) + b"NSHInitVol\0\0\0\0\0\0"
    directory = 32
    script = directory + 32
    image[root:root + 32] = volume
    image[root + directory:root + script] = romfs_entry("init.d", 1, 0, script)
    entry = romfs_entry("rcS", 2, 0, 0, rcs)
    image[root + script:root + script + len(entry)] = entry
    for offset, text in ((0x184D24, b"Halliday Glasses"), (0x17B0CC, b"Waiting for Halliday AI's response..."),
                         (0x17B292, b"Halliday AI is listening..."), (0x17EFC8, b"Halliday Al is listening..."),
                         (0x17EF20, b"Press and hold the Action Button to activate Halliday AI."),
                         (0x1818AE, b"Weather isn\xe2\x80\x99t available.\nTry again later or select a \n"
                                    b"location in the Halliday app.")):
        image[offset - 1:offset + len(text) + 1] = b"\0" + text + b"\0"
    return bytes(image) + b"\xff" * 4096


def accept(test, ap):
    """Make the synthetic stock image the one build the hook accepts."""
    build = hook.Build(2279, "1.2.0.202610232100", AP_SIZE, hashlib.sha256(ap[:AP_SIZE]).hexdigest())
    patcher = mock.patch.object(hook, "BUILDS", (build,))
    patcher.start()
    test.addCleanup(patcher.stop)


class FakeFileSystem:
    def __init__(self, ap, damage_writes=0, drop_writes=0):
        self.ap = bytearray(ap)
        self.damage_writes = damage_writes
        self.drop_writes = drop_writes
        self.writes = []
        self.deleted = []
        self.files = {}

    def read_twice(self, path, size):
        assert path == "/dev/ap"
        return bytes(self.ap[:size])

    def write_at(self, path, offset, data):
        assert path == "/dev/ap"
        self.writes.append((offset, bytes(data)))
        if self.drop_writes:
            self.drop_writes -= 1
            raise FlashError("The glasses refused the write to /dev/ap after 2048 of 8192 bytes (550 Data send error !).")
        written = bytearray(data)
        if self.damage_writes:
            self.damage_writes -= 1
            written[0] ^= 0xFF
        self.ap[offset:offset + len(written)] = written

    def delete(self, path):
        self.deleted.append(path)

    def write_file(self, path, data):
        self.files[path] = bytes(data)


class BondKeyTests(unittest.TestCase):
    def test_latest_appended_record_wins(self):
        store = b"\0\0\0\0junk" + mmkv_record({"u|SN:1": KEY}) + b"other" + mmkv_record({"u|SN:1": NEWER, "u|M1": NEWER})
        self.assertEqual(cfw.bond_keys(store), {"u|SN:1": NEWER, "u|M1": NEWER})

    def test_without_a_saved_key_the_glassly_key_is_used(self):
        with tempfile.TemporaryDirectory() as root, mock.patch.object(cfw, "folder", return_value=Path(root)):
            self.assertEqual(cfw.bond_key(), "1:8c1b155c-fb6b-4083-b732-cbc4374f6ad2")
            cfw.save_bond_keys({"u|SN:1": KEY})
            self.assertEqual(cfw.bond_key(), KEY)

    def test_store_without_a_bond_key_is_refused(self):
        with self.assertRaises(FlashError):
            cfw.bond_keys(b"\0" * 64 + mmkv_record({"u|SN:1": "not-a-key"}))


class HookImageTests(unittest.TestCase):
    def setUp(self):
        self.ap = synthetic_ap(hook.STOCK_RCS)
        accept(self, self.ap)

    def test_hooked_script_keeps_the_stock_length_and_loads_the_module_after_bluetooth(self):
        script = hook.hooked_rcs()
        self.assertEqual(len(script), 324)
        self.assertLess(script.index(b"bluetoothd &"), script.index(b"sh /data/glassly.sh &"))
        self.assertIn(b"if [ ! -f /data/glassly.off ]", script)
        self.assertIn(b"uname -a > /data/glassly.boot", script)

    def test_hooked_script_of_build_2279_is_the_one_seen_running_on_glasses(self):
        self.assertEqual(hashlib.sha256(hook.hooked_rcs()).hexdigest(), "cd905c3fcfd7156e56505cdc6754479056a4de2956ce6dee2b2b5df2126f9a8e")
        self.assertEqual(hashlib.sha256(hook.hooked_rcs(start=hook.FIRST_START)).hexdigest(), "8beea18f03faf500c2c48b80c52671d8ccf5f5992b03cf7f15374154cbbd73aa")

    def test_hook_joins_the_startup_script_of_another_build(self):
        script = (b"set +e\nuname -a > /dev/log\nif [ $wifi.rftest.mode != 1 ]\nthen\necho \"testmode: \" $TESTMODE\n"
                  b"bluetoothd &\nsensord &\nif [ \"$ADBDMODE\" == \"true\" ]\nthen\n"
                  b"echo \"Start adbd and conn with background, for development glasses only, in this build\"\nadbd &\nfi\nfi\n")
        hooked = hook.hooked_rcs(script)
        self.assertEqual(len(hooked), len(script))
        self.assertEqual(hooked.rstrip(b"# \n") + b"\n",
                         b"set +e\nuname -a > /dev/log\nif [ $wifi.rftest.mode != 1 ]\nthen\nbluetoothd &\nsensord &\n"
                         b"if [ \"$ADBDMODE\" == \"true\" ]\nthen\nadbd &\nfi\nuname -a > /data/glassly.boot\n"
                         b"if [ ! -f /data/glassly.off ]\nthen\nsh /data/glassly.sh &\nfi\nfi\n")

    def test_scripts_the_hook_cannot_extend_are_refused(self):
        room = b"echo \"" + b"-" * 200 + b"\"\n"
        for script in (b"uname -a\n" + room + b"bluetoothd &\n", b"set +e\n" + room, b"set +e\n" + room + b"bluetoothd &",
                       b"set +e\nbluetoothd &\n", b"set +e\n" + room + b"while true\ndo\nbluetoothd &\ndone\n",
                       b"set +e\n" + room + b"if [ a ]\nthen\nbluetoothd &\nfi\nsleep 1\n", hook.hooked_rcs()):
            with self.assertRaises(FlashError):
                hook.hooked_rcs(script)

    def test_image_changes_only_the_script_and_the_ui_strings(self):
        image = hook.cfw_image(self.ap)
        start, size = hook.find_file(self.ap, "init.d/rcS")
        changed = [i for i in range(len(self.ap)) if image[i] != self.ap[i]]
        texts = {0x184D24: b"Glassly G2 (CFW)", 0x17B0CC: b"Awaiting the Glassly AI's response...",
                 0x17B292: b"Glassly is listening now...", 0x17EFC8: b"Glassly is listening now...",
                 0x17EF20: b"Press and hold the Action Button to wake your Glassly AI.",
                 0x1818AE: b"Weather isn\xe2\x80\x99t available.\nTry again later or select a \n"
                           b"location in your Glassly app."}
        for offset, text in texts.items():
            self.assertEqual(image[offset - 1:offset + len(text) + 1], b"\0" + text + b"\0")
        self.assertTrue(all(start <= i < start + size or any(o <= i < o + len(text) for o, text in texts.items())
                            for i in changed))
        self.assertEqual(hook.changed_sectors(self.ap, image), [0x17A000, 0x17E000, 0x180000, 0x184000, 0x280000])
        self.assertTrue(hook.hooked(image))
        self.assertFalse(hook.hooked(self.ap))
        self.assertEqual(hook.about_label(image), "Glassly G2 (CFW)")
        self.assertEqual(hook.about_label(self.ap), "Halliday Glasses")

    def test_modified_images_are_refused(self):
        with self.assertRaises(FlashError):
            hook.cfw_image(b"\0" + self.ap[1:])

    def test_startup_volume_is_found_wherever_the_build_keeps_it(self):
        moved = synthetic_ap(hook.STOCK_RCS, root=0x290000)
        accept(self, moved)
        image = hook.cfw_image(moved)
        self.assertEqual(hook.changed_sectors(moved, image), [0x17A000, 0x17E000, 0x180000, 0x184000, 0x290000])
        self.assertTrue(hook.hooked(image))

    def test_two_volumes_holding_the_startup_script_are_refused(self):
        start, size = hook.find_file(self.ap, "init.d/rcS")
        twice = bytearray(self.ap)
        twice[0x300000:0x300000 + 0x200] = self.ap[ROMFS_2279:ROMFS_2279 + 0x200]
        with self.assertRaises(FlashError):
            hook.find_file(bytes(twice), "init.d/rcS")

    def test_a_string_the_build_does_not_hold_once_is_left_alone(self):
        ap = bytearray(self.ap)
        ap[0x184D24:0x184D34] = b"Halliday Gl4sses"
        ap[0x200000:0x200000 + 29] = b"\0Halliday AI is listening...\0"
        accept(self, bytes(ap))
        image = hook.cfw_image(bytes(ap))
        self.assertEqual(image[0x184D24:0x184D34], b"Halliday Gl4sses")
        self.assertEqual(image[0x17B292:0x17B292 + 27], b"Halliday AI is listening...")
        self.assertEqual(image[0x17B0CC:0x17B0CC + 37], b"Awaiting the Glassly AI's response...")
        self.assertIsNone(hook.about_label(image))

    def test_glasses_on_a_build_outside_the_table_are_refused(self):
        require_build({"build_no": 2279, "firmware": "1.2.0.202610232100"})
        with self.assertRaises(FlashError):
            require_build({"build_no": 2280, "firmware": "1.2.1.202612010000"})


class HookWriteTests(unittest.TestCase):
    def setUp(self):
        self.ap = synthetic_ap(hook.STOCK_RCS)
        accept(self, self.ap)
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.backup = Path(temporary.name)
        (self.backup / "ap.bin").write_bytes(self.ap)
        (self.backup / "manifest.json").write_text(json.dumps({
            "complete": True, "ap": "stock-2279", "device": {"sn": "SN1"},
            "partitions": {"ap": {"sha256": hashlib.sha256(self.ap).hexdigest()}}}))
        self.info = {"sn": "SN1", "battery": 80}

    def test_install_writes_every_changed_sector_and_clears_the_old_marker(self):
        device = FakeFileSystem(self.ap)
        result = cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(result["sectors"], ["0x17a000", "0x17e000", "0x180000", "0x184000", "0x280000"])
        self.assertEqual(device.deleted, ["/data/glassly.boot"])
        self.assertEqual([offset for offset, _data in device.writes], [0x17A000, 0x17E000, 0x180000, 0x184000, 0x280000])
        self.assertTrue(hook.hooked(bytes(device.ap)))
        self.assertEqual(bytes(device.ap[0x184D24:0x184D34]), b"Glassly G2 (CFW)")

    def test_install_on_glasses_that_only_have_the_hook_writes_the_text_sectors(self):
        device = FakeFileSystem(self.ap)
        start, size = hook.find_file(self.ap, "init.d/rcS")
        device.ap[start:start + size] = hook.hooked_rcs()
        result = cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(result["sectors"], ["0x17a000", "0x17e000", "0x180000", "0x184000"])
        self.assertEqual(bytes(device.ap[0x184D24:0x184D34]), b"Glassly G2 (CFW)")

    def test_app_install_leaves_the_command_loop_off(self):
        device = FakeFileSystem(self.ap)
        cfw.install_hook(self.backup, development=False)(device, self.info)
        self.assertNotIn("/data/glassly.dev", device.files)
        self.assertEqual(device.files["/data/glassly.o"], cfw.module_bytes())

    def test_bundled_module_is_the_project_build(self):
        self.assertEqual(cfw.module_bytes(), cfw.MODULE_FILE.read_bytes())

    def test_install_puts_the_command_loop_and_its_switch_on_the_data_volume(self):
        device = FakeFileSystem(self.ap)
        cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(device.files["/data/glassly.dev"], b"1\n")
        self.assertEqual(device.files["/data/glassly.sh"], (
            b"set +e\nsh /data/glassly.load &\nwhile [ -f /data/glassly.dev ]\ndo\nif [ -f /tmp/glassly.cmd ]\nthen\n"
            b"mv /tmp/glassly.cmd /tmp/glassly.run\nsh /tmp/glassly.run &\nfi\n"
            b"sleep 1\ndone\n"))
        self.assertNotIn("/data/glassly.watch", device.files)

    def test_module_carries_only_the_relocation_kind_the_loader_has_applied(self):
        data = cfw.MODULE_FILE.read_bytes()
        shoff, = struct.unpack_from("<I", data, 32)
        shentsize, shnum = struct.unpack_from("<HH", data, 46)
        kinds = set()
        for i in range(shnum):
            _, kind, _, _, offset, size, _, _, _, entsize = struct.unpack_from("<10I", data, shoff + i * shentsize)
            if kind == 9:
                kinds |= {struct.unpack_from("<I", data, at + 4)[0] & 0xFF for at in range(offset, offset + size, entsize)}
        self.assertEqual(kinds, {2})

    def test_a_call_between_two_functions_of_the_module_is_applied_and_leaves_the_table(self):
        sys.path.insert(0, str(cfw.MODULE_FILE.parent))
        try:
            import resolve_calls
        finally:
            sys.path.pop(0)
        # BL with the -4 the assembler leaves for a call that is still to be relocated.
        self.assertEqual(resolve_calls.branch_offset(0xF7FF, 0xFFFE), -4)
        # 0x1000 bytes forward: imm10 is 1 and J1, J2 are set (I1 = I2 = 0), as the ARMv7-M manual encodes BL.
        self.assertEqual(resolve_calls.with_offset(0xF7FF, 0xFFFE, 0x1000), (0xF001, 0xF800))
        self.assertEqual(resolve_calls.branch_offset(0xF001, 0xF800), 0x1000)
        self.assertEqual(resolve_calls.with_offset(0xF000, 0xF800, -8), (0xF7FF, 0xFFFC))

    def test_module_checks_every_firmware_address_it_uses(self):
        module = cfw.MODULE_FILE.parent
        source = (module / "glassly.c").read_text()
        used = {int(a, 16) for a in re.findall(r"FN\(.*, (0x[0-9a-f]+)\)", source)}
        used |= {int(a, 16) for a in re.findall(r"\(\(const char \*\)(0x[0-9a-f]+)u\)", source)}
        used.add(int(re.search(r"#define HEAD_STATE_LITERAL (0x[0-9a-f]+)u", source)[1], 16))
        marked = {int(a, 16) for a in re.findall(r"\{(0x[0-9a-f]+)u, \d+,", (module / "firmware_marks.h").read_text())}
        self.assertEqual(len(used), 26)
        self.assertEqual(marked, used)

    def test_install_stores_the_module_and_the_script_that_loads_it_after_a_delay(self):
        device = FakeFileSystem(self.ap)
        cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(device.files["/data/glassly.load"], b"set +e\nsleep 45\ninsmod /data/glassly.o glassly\n")
        self.assertEqual(device.files["/data/glassly.o"][:4], b"\x7fELF")
        self.assertEqual(device.files["/data/glassly.o"], cfw.MODULE_FILE.read_bytes())

    def test_install_replaces_the_first_hook_that_loaded_a_module(self):
        device = FakeFileSystem(self.ap)
        start, size = hook.find_file(self.ap, "init.d/rcS")
        device.ap[start:start + size] = hook.hooked_rcs(start=hook.FIRST_START)
        result = cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(result["sectors"], ["0x17a000", "0x17e000", "0x180000", "0x184000", "0x280000"])
        self.assertIn(b"sh /data/glassly.sh &", bytes(device.ap[start:start + size]))
        self.assertNotIn(b"insmod", bytes(device.ap[start:start + size]))

    def test_install_on_fully_installed_glasses_writes_nothing(self):
        device = FakeFileSystem(self.ap)
        cfw.install_hook(self.backup)(device, self.info)
        device.writes.clear()
        self.assertEqual(cfw.install_hook(self.backup)(device, self.info)["sectors"], [])
        self.assertEqual(device.writes, [])

    def test_failed_readback_writes_the_previous_sector_back(self):
        device = FakeFileSystem(self.ap, damage_writes=1)
        with self.assertRaisesRegex(FlashError, "0x17a000 did not read back correctly.*written back and verified"):
            cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual([offset for offset, _data in device.writes], [0x17A000, 0x17A000])
        self.assertEqual(bytes(device.ap), self.ap)

    def test_dropped_write_rereads_and_reports_an_unchanged_ap(self):
        device = FakeFileSystem(self.ap, drop_writes=1)
        with self.assertRaisesRegex(FlashError, "did not take the sector at AP 0x17a000"):
            cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(len(device.writes), 1)
        self.assertEqual(bytes(device.ap), self.ap)

    def test_install_refuses_when_the_ap_changed_since_the_backup(self):
        device = FakeFileSystem(self.ap[:100] + b"\0" + self.ap[101:])
        with self.assertRaisesRegex(FlashError, "changed since that backup"):
            cfw.install_hook(self.backup)(device, self.info)
        self.assertEqual(device.writes, [])

    def test_install_refuses_a_low_battery(self):
        device = FakeFileSystem(self.ap)
        with self.assertRaisesRegex(FlashError, "Charge"):
            cfw.install_hook(self.backup)(device, {"sn": "SN1", "battery": 20})
        self.assertEqual(device.writes, [])

    def test_backup_of_other_glasses_is_refused(self):
        with self.assertRaisesRegex(FlashError, "not a complete backup"):
            cfw.install_hook(self.backup)(FakeFileSystem(self.ap), {"sn": "SN2", "battery": 80})

    def test_unhook_restores_the_backup_exactly(self):
        device = FakeFileSystem(self.ap)
        cfw.install_hook(self.backup)(device, self.info)
        result = cfw.remove_hook(self.backup)(device, self.info)
        self.assertTrue(result["changed"])
        self.assertEqual(bytes(device.ap), self.ap)

    def test_unhook_leaves_an_unexpected_image_alone(self):
        device = FakeFileSystem(self.ap[:100] + b"\0" + self.ap[101:])
        with self.assertRaisesRegex(FlashError, "differs from both"):
            cfw.remove_hook(self.backup)(device, self.info)
        self.assertEqual(device.writes, [])

    def test_writes_need_the_developer_override(self):
        with mock.patch.dict("os.environ", {}, clear=True), self.assertRaises(FlashError):
            cfw.developer_only()
        with mock.patch.dict("os.environ", {"GLASSLY_FLASHER_DEVELOPER": "1"}):
            cfw.developer_only()


class StockBackupTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        patcher = mock.patch.object(cfw, "folder", return_value=self.root)
        patcher.start()
        self.addCleanup(patcher.stop)

    def saved(self, name, serial, ap, complete=True, created="20261201T000000Z"):
        (self.root / name).mkdir()
        (self.root / name / "manifest.json").write_text(json.dumps(
            {"complete": complete, "ap": ap, "device": {"sn": serial}, "created_utc": created}))
        return self.root / name

    def test_newest_complete_stock_backup_of_the_same_glasses_is_chosen(self):
        self.saved("old", "SN1", "stock-2279", created="20261201T000000Z")
        newest = self.saved("new", "SN1", "stock-2279", created="20261205T000000Z")
        self.saved("hooked", "SN1", "hooked", created="20261210T000000Z")
        self.saved("partial", "SN1", "stock-2279", complete=False, created="20261211T000000Z")
        self.saved("other", "SN2", "stock-2279", created="20261212T000000Z")
        self.assertEqual(cfw.stock_backup("SN1"), newest)

    def test_glasses_without_a_stock_backup_are_refused(self):
        self.saved("hooked", "SN1", "hooked")
        with self.assertRaisesRegex(FlashError, "no way back"):
            cfw.stock_backup("SN1")


class FakeGlasses:
    """A hooked pair whose module answers frame files the way revision 3 does."""

    def __init__(self, ap, running=True, draws=True, module=None):
        self.ap = ap
        self.draws = draws
        self.files = {"/data/glassly.boot": b"NuttX 2279\n", "/data/glassly.sh": cfw.AGENT,
                      "/data/glassly.load": cfw.LOAD, "/data/glassly.o": module or cfw.module_bytes()}
        if running:
            self.files[cfw.STATUS] = b"up\n"
        self.fb = bytearray(cfw.SCREEN_WIDTH * cfw.SCREEN_HEIGHT * 3 * 2)

    def devices(self):
        return {"ap": len(self.ap)}

    def names(self, directory):
        return {path.rsplit("/", 1)[1] for path in self.files if path.rsplit("/", 1)[0] == directory}

    def read(self, path, limit):
        data = self.ap if path == "/dev/ap" else bytes(self.fb) if path == "/dev/fb0" else self.files[path]
        return data[:limit]

    def write_file(self, path, data):
        self.files[path] = bytes(data)
        if path != cfw.FRAME_FILE or cfw.STATUS not in self.files:
            return
        sequence, _total, _wake, flags = struct.unpack_from("<IIBB", data, 4)
        if self.draws and not flags & 1:
            x, y, w, h = cfw.TEST_BOX
            page = cfw.SCREEN_WIDTH * cfw.SCREEN_HEIGHT * 3
            for row in range(y, y + h):
                at = page + ((cfw.CANVAS_Y + row) * cfw.SCREEN_WIDTH + cfw.CANVAS_X + x) * 3 + 1
                self.fb[at:at + w * 3:3] = b"\xff" * w
        self.files[cfw.STATUS] = f"seq={sequence} pan=0 wake=6 tries=1 errno=0\n".encode()


class SelfTestTests(unittest.TestCase):
    def setUp(self):
        stock = synthetic_ap(hook.STOCK_RCS)
        accept(self, stock)
        self.ap = hook.cfw_image(stock)
        self.info = {"sn": "SN1", "battery": 80, "build_no": 2279, "firmware": "1.2.0.202610232100"}
        quiet = mock.patch("sys.stderr")
        quiet.start()
        self.addCleanup(quiet.stop)

    def failed(self, glasses):
        return cfw.self_test(sequence=0x123456)(glasses, self.info)["failed"]

    def test_a_working_install_passes_every_check(self):
        glasses = FakeGlasses(self.ap)
        result = cfw.self_test(sequence=0x123456)(glasses, self.info)
        self.assertTrue(result["passed"], result)
        self.assertEqual(len(result["checks"]), 11)
        self.assertEqual(glasses.files[cfw.STATUS], b"seq=1193047 pan=0 wake=6 tries=1 errno=0\n")

    def test_a_module_that_is_not_running_skips_the_drawing(self):
        self.assertEqual(self.failed(FakeGlasses(self.ap, running=False)), ["Module running"])

    def test_a_module_that_does_not_draw_fails_the_panel_check(self):
        self.assertEqual(self.failed(FakeGlasses(self.ap, draws=False)), ["Panel shows the scene"])

    def test_another_module_revision_fails(self):
        self.assertEqual(self.failed(FakeGlasses(self.ap, module=b"\x7fELF old")), ["Module file"])

    def test_stock_glasses_fail_the_hook_checks(self):
        stock = synthetic_ap(hook.STOCK_RCS)
        self.assertEqual(self.failed(FakeGlasses(stock))[:2], ["Startup hook", "Glassly strings"])

    def test_the_test_scene_is_what_the_module_tools_write(self):
        sys.path.insert(0, str(cfw.MODULE_FILE.parent))
        try:
            import scene
        finally:
            sys.path.pop(0)
        box = (1, 1, scene.record(scene.RECT_FILL, 15, 0, *cfw.TEST_BOX))
        expected = scene.scene_file([scene.reset(0x4E35, 1), scene.show(0x4E35, 2, [box])], 9)
        self.assertEqual(cfw.scene_file(cfw.test_scene(0x4E35), 9), expected)
        self.assertEqual(cfw.scene_file([], 10, wake=0, flags=1), scene.scene_file([], 10, wake=0, flags=scene.RELEASE))


class FakeUpload:
    def __init__(self, path, refuse_after):
        self.path, self.refuse_after = path, refuse_after
        self.received = bytearray()
        self.sends = []
        self.refused = False

    def send(self, data):
        if self.refuse_after is not None and len(self.received) >= self.refuse_after:
            self.refused = True
            raise ConnectionResetError(54, "Connection reset by peer")
        self.sends.append(len(data))
        self.received.extend(data)
        return len(data)

    def close(self):
        pass


class FakeFtp:
    """Keeps a REST offset for later transfers, as the build 2279 server does."""

    def __init__(self, files, listing=(), refuse_after=None, agent=None):
        self.files = files
        self.agent = agent
        self.refuse_after = refuse_after
        self.listing = list(listing)
        self.reads = 0
        self.restart = 0

    def connect(self, host, port, timeout):
        return "220 NuttX FTP Server"

    def login(self, user, password):
        assert user == "fs"

    def voidcmd(self, command):
        return "200 OK"

    def retrlines(self, command, callback):
        directory = command.split(" ", 1)[1].rstrip("/") + "/"
        for line in self.listing:
            callback(line)
        for path in self.files:
            if path.startswith(directory) and not self.listing:
                callback("-rw-rw-rw- 1 0 0 1 Jan 01 00:00 " + path[len(directory):])
        return "226 Transfer complete"

    def retrbinary(self, command, callback, blocksize):
        self.reads += 1
        data = self.files[command.split(" ", 1)[1]]
        data = data(self.reads) if callable(data) else data
        callback(data[self.restart:])
        return "226 Transfer complete"

    def transfercmd(self, command, rest=None):
        self.restart = rest if rest is not None else self.restart
        self.upload = FakeUpload(command.split(" ", 1)[1], self.refuse_after)
        return self.upload

    def voidresp(self):
        upload = self.upload
        if upload.refused:
            raise ftplib.error_perm("550 Data send error !")
        current = bytearray(self.files.get(upload.path, b""))
        current[self.restart:self.restart + len(upload.received)] = upload.received
        self.files[upload.path] = bytes(current)
        return "226 Transfer complete"

    def delete(self, path):
        if path not in self.files:
            raise ftplib.error_perm("550 Can not delete file !")
        del self.files[path]

    def storbinary(self, command, source):
        self.files[command.split(" ", 1)[1]] = source.read()
        return "226 Transfer complete"

    def rename(self, old, new):
        self.files[new] = self.files.pop(old)
        if new == "/tmp/glassly.cmd" and self.agent:
            self.files.update(self.agent(self.files.pop(new)))

    def quit(self):
        return "221 Bye"

    def close(self):
        pass


class FileSystemTests(unittest.TestCase):
    def test_partition_listing_keeps_known_regular_entries(self):
        sizes = ftp.listed_sizes([
            "-rw-rw-rw- 1 0 0 6815744 Jan 01 00:00 ap",
            "-rw-rw-rw- 1 0 0 8192 Jan 01 00:00 misc",
            "lrwxrwxrwx 1 0 0 5 Jan 01 00:00 boot -> ap",
            "-rw-rw-rw- 1 0 0 100 Jan 01 00:00 console",
        ])
        self.assertEqual(sizes, {"ap": 6815744, "misc": 8192})

    def test_read_twice_rejects_differing_reads(self):
        fake = FakeFtp({"/dev/misc": lambda count: bytes([count]) * 4})
        with self.assertRaisesRegex(FlashError, "differ"):
            ftp.FileSystem("secret", factory=lambda: fake).read_twice("/dev/misc", 4)

    def test_write_at_seeks_and_never_starts_at_zero(self):
        files = {"/dev/ap": b"\0" * 16}
        filesystem = ftp.FileSystem("secret", factory=lambda: FakeFtp(files))
        filesystem.write_at("/dev/ap", 8, b"\1\2")
        self.assertEqual(files["/dev/ap"], b"\0" * 8 + b"\1\2" + b"\0" * 6)
        self.assertEqual(filesystem.read("/dev/ap", 16), b"\0" * 8 + b"\1\2" + b"\0" * 6)
        with self.assertRaises(FlashError):
            filesystem.write_at("/dev/ap", 0, b"\1")

    def test_shell_hands_the_script_to_the_command_loop_and_returns_its_output(self):
        ran = []

        def agent(script):
            ran.append(script)
            return {"/tmp/glassly.out": b"ap 6815744\n", "/tmp/glassly.done": b"done\n"}

        files = {"/tmp/glassly.out": b"stale", "/tmp/glassly.done": b"done\n"}
        filesystem = ftp.FileSystem("secret", factory=lambda: FakeFtp(files, agent=agent))
        self.assertEqual(cfw.run_shell(filesystem, "ls -l /dev > /tmp/glassly.out"), {"output": "ap 6815744\n"})
        self.assertEqual(ran, [b"set +e\nls -l /dev > /tmp/glassly.out\necho done > /tmp/glassly.done\n"])

    def test_watchdog_stores_the_idle_restart_script_and_starts_it(self):
        ran = []

        def agent(script):
            ran.append(script)
            return {"/tmp/glassly.done": b"done\n"}

        files = {}
        filesystem = ftp.FileSystem("secret", factory=lambda: FakeFtp(files, agent=agent))
        self.assertEqual(cfw.watchdog(True)(filesystem, {}), {"watchdog": True, "restarts_after_idle_seconds": 300})
        self.assertEqual(files["/data/glassly.watch"], (
            b"set +e\nwhile [ -f /data/glassly.watch ]\ndo\nsleep 300\nif [ -f /tmp/glassly.keep ]\nthen\n"
            b"rm /tmp/glassly.keep\nelse\nif [ -f /data/glassly.watch ]\nthen\nreboot\nfi\nfi\ndone\n"))
        self.assertEqual(files["/tmp/glassly.keep"], b"1\n")
        self.assertEqual(ran, [b"set +e\nsh /data/glassly.watch &\necho done > /tmp/glassly.done\n"])
        self.assertEqual(files["/data/glassly.sh"], (
            b"set +e\nsh /data/glassly.watch &\nsh /data/glassly.load &\nwhile [ -f /data/glassly.dev ]\ndo\n"
            b"if [ -f /tmp/glassly.cmd ]\nthen\nmv /tmp/glassly.cmd /tmp/glassly.run\nsh /tmp/glassly.run &\nfi\n"
            b"sleep 1\ndone\n"))

    def test_watchdog_off_removes_the_script_and_stores_the_startup_script_that_never_starts_it(self):
        device = FakeFileSystem(b"")
        self.assertEqual(cfw.watchdog(False)(device, {}), {"watchdog": False})
        self.assertEqual(device.deleted, ["/data/glassly.watch"])
        self.assertEqual(device.files["/data/glassly.sh"], cfw.AGENT)
        self.assertNotIn(b"glassly.watch", cfw.AGENT)

    def test_shell_reports_glasses_that_never_run_the_script(self):
        filesystem = ftp.FileSystem("secret", factory=lambda: FakeFtp({}))
        with self.assertRaisesRegex(FlashError, "did not run the command"):
            cfw.run_shell(filesystem, "ps", timeout=0)

    def test_deleting_a_missing_file_moves_to_a_fresh_session(self):
        sessions = []

        def factory():
            sessions.append(FakeFtp({"/data/glassly.boot": b"x"}))
            return sessions[-1]

        filesystem = ftp.FileSystem("secret", factory=factory)
        filesystem.delete("/data/glassly.boot")
        self.assertEqual(len(sessions), 1)
        filesystem.delete("/data/glassly.boot")
        self.assertEqual(len(sessions), 2)

    def test_a_sector_goes_out_in_flash_page_pieces(self):
        fake = FakeFtp({"/dev/ap": b"\0" * 4096})
        ftp.FileSystem("secret", factory=lambda: fake).write_at("/dev/ap", 1024, b"\7" * 1300)
        self.assertEqual(fake.upload.sends, [512, 512, 276])
        self.assertEqual(fake.files["/dev/ap"], b"\0" * 1024 + b"\7" * 1300 + b"\0" * 1772)

    def test_refused_write_reports_the_server_reply_and_leaves_the_device(self):
        files = {"/dev/ap": b"\0" * 16}
        filesystem = ftp.FileSystem("secret", factory=lambda: FakeFtp(files, refuse_after=512))
        with self.assertRaisesRegex(FlashError, r"after 512 of 600 bytes \(550 Data send error !\)"):
            filesystem.write_at("/dev/ap", 8, b"\1" * 600)
        self.assertEqual(files["/dev/ap"], b"\0" * 16)


if __name__ == "__main__":
    unittest.main()
