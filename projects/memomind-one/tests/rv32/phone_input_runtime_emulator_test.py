#!/usr/bin/env python3
"""Revision 31 on the pinned RV32 runtime: recording to a BLE phone on 0x9403,
head gesture detection control and the wake word hook. The stock recorder start
is replayed from its transport and channel lookups; other natives are mocked."""
import argparse
import json
import struct
import sys
import unittest
from pathlib import Path

import ble_probe_runtime_emulator_test as B
import input_runtime_emulator_test as I
from flash_canary_runtime_emulator_test import CanaryMachine, POOL, REGISTRY

G = B.G
G.NATIVES.update({0x04209de8: "mic_format", 0x0420a316: "mic_start", 0x0420a232: "mic_stop",
                  0x04209998: "mic_reset", 0x04236404: "mic_cancel", 0x042363f4: "mic_timer",
                  0x04246384: "stock_link", 0x04246392: "spp_channel", 0x042463b4: "iap2_channel",
                  0x0422877c: "nod_on", 0x04228892: "nod_off", 0x042286a2: "turn"})
CONFIG = b"MC\1\1" + bytes([0, 1, 3, 0, 160, 0, 160, 0, 2])
LINKS, IAP2_PEER = 0x02013c7c, 0x02013c8f
RECORDING, RECORDER, STATE = 0x0201196c, 0x020127e0, 0x02011968
DETECTORS, VOICE_FLAGS, WAKE_HITS = 0x0200f9af, 0x02013cce, REGISTRY+56
STOCK_BODY = G.ROOT/"analysis/extracted/validated-1.0.3.127/segment-3.body.bin"
BASE_IMAGE = G.ROOT/"captures/firmware/ota-1.0.3.127-glassly-text.bin"
BODY_BASE = 0x041eb020


class BleMicrophone(B.BleMachine):
    def __init__(self, classic=0):
        super().__init__()
        try:
            self.uc.mem_map(0x02013000, 4096)
        except G.u.UcError:
            pass
        self.uc.mem_write(LINKS, bytes([classic, 0, 0x24, 0, 0x19, 0]))
        self.uc.mem_write(IAP2_PEER, B.PEER)
        self.uc.mem_write(0x0201194f, b"\x01")
        self.uc.mem_write(0x02011958, struct.pack("<I", 0x010203))
        self.jobs, self.watch, self.starts, self.stops = [], None, [], 0

    def region(self, address, size, writing=False):
        if REGISTRY+160 <= address and address+size <= REGISTRY+208:
            return "microphone-registry"
        if any(lo <= address and address+size <= hi for lo, hi in
               ((0x0201194f, 0x0201196d), (RECORDER, RECORDER+14), (LINKS, LINKS+0x19))):
            return "native-recording-state"
        return super().region(address, size, writing)

    def native(self, name, args):
        a0, a1, a2, a3 = args[:4]
        if name == "bt_post" and a0 == 0x13:
            self.jobs.append(self.read(a2, a3)); return 0
        if name == "mic_timer" and a1 == 0x291:
            self.watch = self.read(a2, a3); return 0
        if name in ("mic_format", "mic_cancel", "mic_reset"):
            return 0
        if name == "mic_start":
            self.starts.append(self.read(a1, a2))
            self.native_write(RECORDER, self.read(a1, 6)); self.native_write(STATE, b"\1")
            self.native_write(RECORDING, b"\1"); return 0
        if name == "mic_stop":
            self.stops += 1; self.native_write(STATE, bytes(5)); return 0
        if name == "stock_link":
            return self.link_type
        if name == "spp_channel": return 0x15
        if name == "iap2_channel": return 0x19
        return super().native(name, args)

    link_type = 0xff

    def phone(self, limit=506):
        gm, _ = self.registered()
        self.now = 1000; self.link(); self.cccd(gm); self.now = 11000; self.hello(gm, limit)
        self.notifies.clear()
        return self.chara(0x9403)

    def control(self, data):
        return self.service(0x77, self.request(data))[0]

    def task(self, event, data):
        self.call("glassly_microphone_task_entry", event, self.bytes_at(data, "task"), len(data))

    def configure(self):
        assert self.control(CONFIG)["result"] == "queued"
        self.task(0x290, self.jobs.pop(0))
        return self.control(b"MC\1\2")

    def tick(self): self.task(0x291, self.watch)

    def route(self, peer=B.PEER):
        self.call("glassly_microphone_route", self.bytes_at(peer, "peer")); return self.reg(10)

    def channel(self, transport):
        self.call("glassly_microphone_channel", transport); return self.reg(10)


class RecordingTests(unittest.TestCase):
    def test_recording_goes_to_the_subscribed_characteristic(self):
        m = BleMicrophone(); node = m.phone(); m.cccd(node)
        handle = struct.unpack("<H", m.read(node+0x18, 2))[0]
        self.assertEqual((m.route(), m.channel(0)), (4, 0xffff), "nothing is redirected before a recording")
        s = m.configure()
        self.assertEqual((s["phase"], s["error"], s["nativeActive"]), (3, 0, 1))
        self.assertEqual(m.starts, [B.PEER+b"\5"])
        self.assertEqual((m.route(), m.channel(0)), (0, handle))
        self.assertEqual(m.notifies, [(B.PEER, node, bytes([0x52, 0x11, 1, 1, 2, 3]))])
        m.tick(); self.assertEqual(len(m.notifies), 1, "one start message per recording")
        self.assertEqual(m.control(b"MC\1\3")["result"], "queued"); m.task(0x290, m.jobs.pop(0))
        self.assertEqual((m.stops, m.route(), m.channel(0)), (1, 4, 0xffff))

    def test_an_iap2_link_to_the_same_phone_does_not_take_the_recording(self):
        m = BleMicrophone(classic=2); m.link_type = 1; node = m.phone(); m.cccd(node)
        self.assertEqual(m.route(), 2)
        m.configure(); self.assertEqual((m.route(), m.route(B.OTHER)), (0, 2))

    def test_an_unsubscribed_phone_has_no_link(self):
        m = BleMicrophone(); m.phone(); s = m.configure()
        self.assertEqual((s["error"], m.starts), (2, []))

    def test_a_small_packet_size_is_refused(self):
        for limit, error in ((403, 12), (404, 0)):
            m = BleMicrophone(); m.cccd(m.phone(limit)); s = m.configure()
            self.assertEqual((s["error"], len(m.starts)), (error, int(not error)))

    def test_disconnect_and_unsubscribe_stop_the_recording(self):
        for leave in ("disconnect", "reconnect", "unsubscribe"):
            m = BleMicrophone(); node = m.phone(); m.cccd(node); m.configure()
            if leave == "disconnect": m.link(connected=0)
            if leave == "reconnect": m.link(); m.cccd(node)
            if leave == "unsubscribe": m.cccd(node, 0)
            m.tick(); s = m.control(b"MC\1\2")
            self.assertEqual((m.stops, s["error"], s["phase"]), (1, 7, 0), leave)

    def test_classic_transports_keep_the_stock_mapping(self):
        m = BleMicrophone(classic=1)
        for m.link_type, transport in ((0, 1), (1, 2), (2, 0), (3, 3), (0xff, 4)):
            self.assertEqual(m.route(), transport)
        self.assertEqual([m.channel(t) for t in range(4)], [0xffff, 0x15, 0x19, 0xffff])


class PhoneInput(I.InputMachine, CanaryMachine):
    def __init__(self):
        super().__init__()
        for page in (DETECTORS & ~4095, VOICE_FLAGS & ~4095):
            try:
                self.uc.mem_map(page, 4096)
            except G.u.UcError:
                pass
        self.now, self.detection = 0, []

    def region(self, address, size, writing=False):
        if address == DETECTORS and size == 1: return "detectors"
        if address == VOICE_FLAGS and size == 1: return "voice-flags"
        if address == WAKE_HITS and size == 1: return "wake-hits"
        return super().region(address, size, writing)

    def native(self, name, args):
        flags = self.read(DETECTORS, 1)[0] if name in ("nod_on", "nod_off", "turn") else 0
        if name == "nod_on":
            assert args[0] == 1; self.detection.append("nod")
            self.native_write(DETECTORS, bytes([flags | 1])); return 0
        if name == "nod_off":
            self.detection.append("nod-off"); self.native_write(DETECTORS, bytes([flags & ~1])); return 0
        if name == "turn":
            self.detection.append("turn" if args[0] else "turn-off")
            self.native_write(DETECTORS, bytes([flags & ~2 | args[0] << 1])); return 0
        return super().native(name, args)

    def owner(self):
        return next(iter(self.images.values()))["owner"]


class GestureTests(unittest.TestCase):
    def test_detection_follows_the_mask_and_the_session(self):
        m = PhoneInput(); m.execute(I.subscribe(mask=2)); m.tick(20)
        self.assertEqual(m.detection, [])
        m.execute(I.subscribe(mask=2 | 8 | 16)); m.tick(40); m.tick(60)
        self.assertEqual(m.detection, ["nod"])
        m.observe(3, 1); m.observe(3, 4)
        m.uc.mem_write(DETECTORS, b"\0"); m.tick(80); m.tick(540)
        self.assertEqual(m.detection, ["nod", "nod"], "asserted again after the stock turned it off")
        m.execute(I.subscribe(mask=16)); m.tick(560)
        self.assertEqual(m.detection[2:], ["nod-off", "turn"])
        m.observe(3, 7); m.observe(3, 8); m.observe(3, 1)
        self.assertEqual([(c, i) for c, i, _ in I.read_reply(m.execute(I.poll()))], [(3, 1), (3, 4), (3, 7), (3, 8)])
        m.execute(I.stop()); self.assertEqual(m.detection[4:], ["turn-off"]); m.assert_stopped()
        m.execute(I.subscribe(mask=8)); m.tick(600); m.tick(40000)
        self.assertEqual(m.detection[5:], ["nod", "nod-off"], "an expired lease ends detection"); m.assert_stopped()

    def test_wake_word_hits_are_reported_while_asked_for(self):
        m = PhoneInput(); m.uc.mem_write(VOICE_FLAGS, b"\xe5"); m.uc.mem_write(WAKE_HITS, b"\xff")
        m.execute(I.subscribe(mask=32)); m.tick(20)
        self.assertEqual(m.execute(I.poll())["records"], [])
        m.call("glassly_wake_word"); self.assertEqual(m.read(VOICE_FLAGS, 1), b"\x85")
        m.tick(40); m.tick(60)
        self.assertEqual(I.read_reply(m.execute(I.poll())), [(9, 1, 40)])
        m.uc.mem_write(POOL, bytes(16)); m.call("glassly_wake_word")
        self.assertEqual(m.read(WAKE_HITS, 1), b"\0", "no write without the reserved memory")

    def test_mask_bounds(self):
        m = PhoneInput()
        self.assertEqual(m.service(0x7c, m.request(I.subscribe(mask=64)))[0]["result"], "invalid")
        m.execute(I.subscribe(mask=63)); m.execute(I.stop()); m.assert_stopped()


class ImageTests(unittest.TestCase):
    """Patched stock call sites in the constructed image, run against the linked runtime."""
    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, str(G.ROOT/"scripts"))
        from build_memomind_minimal_owner import construct
        from memomind_ota import unpack_ota
        cls.build = json.loads((G.BUILD/"build.json").read_text())
        cls.blob = (G.BUILD/"graphics.bin").read_bytes()
        image, cls.manifest = construct(BASE_IMAGE.read_bytes(), cls.blob, cls.build)
        cls.body = unpack_ota(image)[1][3]["raw"][32:]
        cls.stock = STOCK_BODY.read_bytes()

    def machine(self):
        uc = G.u.Uc(G.u.UC_ARCH_RISCV, G.u.UC_MODE_RISCV32)
        uc.mem_map(BODY_BASE & ~4095, 0x200000); uc.mem_write(BODY_BASE, self.body)
        uc.mem_map(0x02000000, 0x100000); uc.mem_map(0x03000000, 0x10000)
        uc.mem_write(POOL, struct.pack("<4I", 2, 0x0205e228, 0x020fedc0, 0x0205e228))
        for i in range(1, 32): uc.reg_write(getattr(G.r, f"UC_RISCV_REG_X{i}"), 0xa0000000+i*0x101)
        uc.reg_write(G.r.UC_RISCV_REG_SP, 0x03008000); uc.reg_write(G.r.UC_RISCV_REG_GP, 0x02011688)
        return uc

    def test_a_wake_word_hit_skips_the_stock_voice_screen(self):
        uc = self.machine(); uc.mem_write(VOICE_FLAGS, b"\xe5"); posts = []
        saved = {i: uc.reg_read(getattr(G.r, f"UC_RISCV_REG_X{i}")) for i in G.CALLEE if i != 1}

        def hook(uc, address, size, _):
            assert address != 0x04248c54, "stock voice start"
            if address == 0x042363f4:
                posts.append([uc.reg_read(getattr(G.r, f"UC_RISCV_REG_X{10+i}")) for i in range(5)])
                uc.reg_write(G.r.UC_RISCV_REG_PC, uc.reg_read(G.r.UC_RISCV_REG_RA))
        uc.hook_add(G.u.UC_HOOK_CODE, hook)
        uc.emu_start(0x0424acc4, 0x0424ace8, count=500)
        self.assertEqual(uc.reg_read(G.r.UC_RISCV_REG_PC), 0x0424ace8)
        self.assertEqual(posts, [[0x1c, 8, 0, 0, 8000]], "the stock still re-arms the detector")
        self.assertEqual((bytes(uc.mem_read(VOICE_FLAGS, 1)), bytes(uc.mem_read(WAKE_HITS, 1))), (b"\x85", b"\1"))
        for i, value in saved.items(): self.assertEqual(uc.reg_read(getattr(G.r, f"UC_RISCV_REG_X{i}")), value)

    def test_the_recorder_lookups_jump_to_the_runtime(self):
        for address, name in ((0x0420978e, "route"), (0x04209a00, "channel")):
            uc = self.machine(); uc.emu_start(address, 0, count=2)
            self.assertEqual(uc.reg_read(G.r.UC_RISCV_REG_PC), self.build["symbols"]["glassly_microphone_"+name])

    def test_only_the_named_sites_change(self):
        rows = {row["purpose"]: row for row in self.manifest["launcher_edits"]}
        for purpose in ("recording-transport", "recording-channel", "wake-word", "wake-word-stock-voice"):
            row = rows[purpose]; at = row["address"]-BODY_BASE; before = bytes.fromhex(row["before"])
            self.assertEqual(self.stock[at:at+len(before)], before)
            self.assertEqual(self.body[at:at+len(before)].hex(), row["after"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args(); G.BUILD = args.build.resolve()
    build = json.loads((G.BUILD/"build.json").read_text())
    G.PINNED_SHA = B.S.SCENE_SHA = build["blob_sha256"]
    assert build["ble_microphone"] and build["gesture_control"], "Expected a revision 31 build"
    B.REVISION, B.CHARACTERISTICS = build["cfw_revision"] & 0xff, 3
    suite = unittest.TestSuite(unittest.defaultTestLoader.loadTestsFromTestCase(case)
                               for case in (RecordingTests, GestureTests, ImageTests))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    args.report.write_text(json.dumps(dict(passed=result.wasSuccessful(), groups=result.testsRun, runtimeSHA256=G.PINNED_SHA,
                                           nativesMocked=True, hardwareTested=False), indent=2)+"\n")
    return not result.wasSuccessful()


if __name__ == "__main__":
    raise SystemExit(main())
