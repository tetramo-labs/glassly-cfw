#!/usr/bin/env python3
import argparse
import json
import struct
import unittest
from pathlib import Path

import graphics_runtime_emulator_test as G
import scene_runtime_emulator_test as S
from raw_present_runtime_emulator_test import RawMachine, moved_show_packet

G.NATIVES.update({0x0425ec64: "display_lock", 0x0425ea86: "display_unlock",
                  0x042ae172: "panel_mask", 0x042adfd6: "brightness_level",
                  0x042acfea: "panel_brightness"})
LEVEL = 0x40c00000


class PanelMachine(RawMachine):
    def __init__(self):
        super().__init__()
        self.panel_calls, self.locked, self.refuse_lock = [], False, False

    def native(self, name, args):
        a0, a1 = args[:2]
        if name == "display_lock":
            assert not self.locked, "Display lock taken twice"
            if self.refuse_lock: return 0
            self.locked = True
            self.panel_calls.append(("lock",)); return 1
        if name == "display_unlock":
            assert self.locked, "Display lock released without being taken"
            self.locked = False
            self.panel_calls.append(("unlock",)); return 0
        if name == "panel_mask":
            assert self.locked and a0 <= 3
            enable = self.read(G.PANEL_ENABLE, 1)[0]
            self.native_write(G.PANEL_ENABLE, bytes([enable & ~0x30 | a0 << 4]))
            self.panel_calls.append(("mask", a0)); return 0
        if name == "brightness_level":
            assert self.locked
            self.uc.reg_write(G.r.UC_RISCV_REG_F10, LEVEL)
            self.panel_calls.append(("level",)); return 0
        if name == "panel_brightness":
            assert self.locked
            level = self.uc.reg_read(G.r.UC_RISCV_REG_F10) & 0xffffffff
            self.panel_calls.append(("brightness", level, a0, a1)); return 0
        return super().native(name, args)

    def panels(self, payload):
        self.sequence_number = (self.sequence_number+1) & 255
        start = len(self.sent)
        immediate, _ = self.service(0x7d, self.request(payload), self.sequence_number)
        if immediate is not None:
            return immediate
        job = self.queue.pop(0)
        raw = bytes([0, 63, 0, 0])+struct.pack("<HH", 0x474c, len(job))+job
        self.call("glassly_graphics_display", self.allocate(len(raw), "native-envelope", raw), display=True)
        replies = [value for _, value in self.sent[start:]]
        assert len(replies) == 1
        return replies[0]

    def enable(self):
        return self.read(G.PANEL_ENABLE, 1)[0]


def eye_show(flag):
    data = bytearray(moved_show_packet()); data[5] |= flag
    return bytes(data)


class PanelControlTests(unittest.TestCase):
    def test_one_panel_off_then_on_again(self):
        m = PanelMachine(); m.establish()
        self.assertEqual(m.panels(bytes([42, 2]))["result"], "ok")
        self.assertEqual(m.panel_calls, [("lock",), ("mask", 1), ("unlock",)], "right only is stock mask 1, nothing turned on")
        self.assertEqual(m.enable(), 0x10)
        before = len(m.submits())
        reply, _ = m.send_scene(eye_show(0x10)); self.assertEqual(reply[3], 0)
        self.assertEqual(len(m.submits()), before, "a SHOW for the eye whose panel is off reaches no panel")
        reply, _ = m.send_scene(S.show_packet()); self.assertEqual(reply[3], 0)
        self.assertEqual(m.panel_enables[before:], [0x10], "a both-eye SHOW reaches only the panel that is on")
        m.panel_calls.clear()
        self.assertEqual(m.panels(bytes([42, 3]))["result"], "ok")
        self.assertEqual(m.panel_calls, [("lock",), ("mask", 3), ("level",), ("brightness", LEVEL, 2, 1), ("unlock",)],
                         "the left panel comes back on with the current brightness")
        self.assertEqual(m.enable(), 0x30)
        before = len(m.submits())
        reply, _ = m.send_scene(moved_show_packet()); self.assertEqual(reply[3], 0)
        self.assertEqual(m.panel_enables[before:], [0x30])
        self.assertEqual(m.submits()[-1][2], (0, 0, 599, 349), "the panel that was off gets the whole raster")
        m.assert_clear()

    def test_switching_eyes_turns_one_off_and_the_other_on(self):
        m = PanelMachine(); m.establish()
        self.assertEqual(m.panels(bytes([42, 1]))["result"], "ok")
        self.assertEqual(m.enable(), 0x20)
        m.panel_calls.clear()
        self.assertEqual(m.panels(bytes([42, 2]))["result"], "ok")
        self.assertEqual(m.panel_calls, [("lock",), ("mask", 1), ("level",), ("brightness", LEVEL, 1, 1), ("unlock",)])
        self.assertEqual(m.enable(), 0x10)
        before = len(m.submits())
        reply, _ = m.send_scene(eye_show(0x20)); self.assertEqual(reply[3], 0)
        self.assertEqual(m.panel_enables[before:], [0x10])
        self.assertEqual(m.submits()[-1][2], (0, 0, 599, 349), "the right panel catches up on everything it missed")
        m.assert_clear()

    def test_a_sleeping_display_takes_the_mask_without_brightness(self):
        m = PanelMachine(); m.establish()
        self.assertEqual(m.panels(bytes([42, 2]))["result"], "ok")
        m.native_write(G.PANEL_ENABLE, bytes([m.enable() | 2]))
        m.panel_calls.clear()
        self.assertEqual(m.panels(bytes([42, 3]))["result"], "ok")
        self.assertEqual(m.panel_calls, [("lock",), ("mask", 3), ("unlock",)])
        m.native_write(G.PANEL_ENABLE, bytes([0x30]))
        m.assert_clear()

    def test_works_before_any_scene_and_outside_the_launcher(self):
        m = PanelMachine()
        self.assertEqual(m.panels(bytes([42, 1]))["result"], "ok")
        self.assertEqual(m.enable(), 0x20)
        m.active_launcher = False
        self.assertEqual(m.panels(bytes([42, 3]))["result"], "ok")
        self.assertEqual(m.enable(), 0x30)
        self.assertFalse(m.owned_live())

    def test_a_refused_display_lock_changes_nothing(self):
        m = PanelMachine(); m.establish()
        m.refuse_lock = True
        self.assertEqual(m.panels(bytes([42, 2]))["result"], "stock-ui-active")
        self.assertEqual(m.panel_calls, [])
        self.assertEqual(m.enable(), 0x30)
        m.assert_clear()

    def test_malformed_requests_are_refused_before_the_queue(self):
        m = PanelMachine(); m.establish()
        for payload in (bytes([42, 0]), bytes([42, 4]), bytes([42]), bytes([42, 3, 0])):
            self.assertEqual(m.panels(payload)["result"], "invalid", payload.hex())
        self.assertEqual(m.panel_calls, [])
        self.assertEqual(m.enable(), 0x30)
        m.assert_clear()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    G.BUILD = args.build.resolve()
    build = json.loads((G.BUILD/"build.json").read_text())
    G.PINNED_SHA = S.SCENE_SHA = build["blob_sha256"]
    assert build.get("raw_present") is True and build["cfw_revision"] >= 30, "Expected a --raw-present build of revision 30 or later"
    result = unittest.TextTestRunner(verbosity=2, failfast=True).run(
        unittest.defaultTestLoader.loadTestsFromTestCase(PanelControlTests))
    args.report.write_text(json.dumps({"passed": result.wasSuccessful(), "groups": result.testsRun,
                                       "runtimeSHA256": G.PINNED_SHA, "hardwareTested": False,
                                       "panelNativesMocked": True}, indent=2)+"\n")
    return not result.wasSuccessful()


if __name__ == "__main__":
    raise SystemExit(main())
