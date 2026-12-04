import hashlib
import json
import struct
import unittest
from unittest import mock

from glassly_flasher.devices import halliday_cfw as cfw
from glassly_flasher.devices import halliday_ftp as ftp
from glassly_flasher.devices import halliday_hook as hook
from glassly_flasher.devices.base import FlashError

KEY = "1:00000000-0000-0000-0000-00000000000a"
NEWER = "1:00000000-0000-0000-0000-00000000000b"


def mmkv_record(record):
    text = json.dumps(record).encode()
    inner = bytes([len(text) | 0x80, len(text) >> 7]) + text
    return b"\x10device_bond_keys" + bytes([len(inner) | 0x80, len(inner) >> 7]) + inner


def romfs_entry(name, kind, following, spec, data=b""):
    padded = name.encode() + b"\0" * (16 - len(name) % 16)
    return struct.pack(">IIII", following | kind, spec, len(data), 0) + padded + data + b"\0" * (-len(data) % 16)


def synthetic_ap(rcs):
    """A stock-sized AP image whose ROMFS at the build 2279 offset holds /init.d/rcS."""
    image = bytearray(hook.BOOT_MAGIC + b"\xa5" * (hook.STOCK_AP_SIZE - 4))
    root = hook.ROMFS_OFFSET
    volume = b"-rom1fs-" + struct.pack(">II", 4096, 0) + b"NSHInitVol\0\0\0\0\0\0"
    directory = 32
    script = directory + 32
    image[root:root + 32] = volume
    image[root + directory:root + script] = romfs_entry("init.d", 1, 0, script)
    entry = romfs_entry("rcS", 2, 0, 0, rcs)
    image[root + script:root + script + len(entry)] = entry
    return bytes(image) + b"\xff" * 4096


class BondKeyTests(unittest.TestCase):
    def test_latest_appended_record_wins(self):
        store = b"\0\0\0\0junk" + mmkv_record({"u|SN:1": KEY}) + b"other" + mmkv_record({"u|SN:1": NEWER, "u|M1": NEWER})
        self.assertEqual(cfw.bond_keys(store), {"u|SN:1": NEWER, "u|M1": NEWER})

    def test_store_without_a_bond_key_is_refused(self):
        with self.assertRaises(FlashError):
            cfw.bond_keys(b"\0" * 64 + mmkv_record({"u|SN:1": "not-a-key"}))


class HookImageTests(unittest.TestCase):
    def setUp(self):
        self.ap = synthetic_ap(hook.STOCK_RCS)
        digest = hashlib.sha256(self.ap[:hook.STOCK_AP_SIZE]).hexdigest()
        patcher = mock.patch.object(hook, "STOCK_AP_SHA256", digest)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_hooked_script_keeps_the_stock_length_and_loads_the_module_after_bluetooth(self):
        script = hook.hooked_rcs()
        self.assertEqual(len(script), 324)
        self.assertLess(script.index(b"bluetoothd &"), script.index(b"insmod /data/glassly.o glassly"))
        self.assertIn(b"if [ ! -f /data/glassly.off ]", script)
        self.assertIn(b"uname -a > /data/glassly.boot", script)

    def test_hook_changes_only_the_script_inside_one_sector(self):
        sector, before, after = hook.hook_sector(self.ap)
        start, size = hook.find_file(self.ap, "init.d/rcS")
        self.assertEqual(sector % hook.SECTOR_SIZE, 0)
        self.assertEqual(before, self.ap[sector:sector + hook.SECTOR_SIZE])
        changed = [i for i in range(hook.SECTOR_SIZE) if before[i] != after[i]]
        self.assertTrue(changed)
        self.assertTrue(all(start <= sector + i < start + size for i in changed))
        hooked = self.ap[:sector] + after + self.ap[sector + len(after):]
        self.assertTrue(hook.hooked(hooked))
        self.assertFalse(hook.hooked(self.ap))

    def test_modified_images_are_refused(self):
        with self.assertRaises(FlashError):
            hook.hook_sector(b"\0" + self.ap[1:])


class FakeFtp:
    def __init__(self, files, listing=()):
        self.files = files
        self.listing = list(listing)
        self.reads = 0

    def connect(self, host, port, timeout):
        return "220 NuttX FTP Server"

    def login(self, user, password):
        assert user == "fs"

    def voidcmd(self, command):
        return "200 OK"

    def retrlines(self, command, callback):
        for line in self.listing:
            callback(line)
        return "226 Transfer complete"

    def retrbinary(self, command, callback, blocksize):
        self.reads += 1
        data = self.files[command.split(" ", 1)[1]]
        callback(data(self.reads) if callable(data) else data)
        return "226 Transfer complete"

    def quit(self):
        return "221 Bye"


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



if __name__ == "__main__":
    unittest.main()
