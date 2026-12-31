"""Replay G2 2.3.0.24 CONFIG and a synthetic codec interrupt offline."""

import hashlib
from pathlib import Path
import struct
import sys

from blackwall_package import parse_bundle
from unicorn import (
    Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE,
    UC_PROT_READ, UC_PROT_EXEC,
)
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
)

IMAGES = {
    "a855f246065ff14244b8faba31a93880fa14a86f09586a1e7fe877821d24c3ee": "CFW 80",
    "a1f1d83ffddefca2aa7494c0d2baec46a159cadc88df5b4bd11a7af9702766e0": "CFW 79",
    "782865e5ca2e02c8e1fcfe483caf9f6f831a289da5c25df2c61daa6c8931a056": "CFW 78",
    "c3f034ea8652032c332bd50929f779eb175e777456f9e29dfa2b1f9f5b30c06d": "CFW 77",
    "329a0c74efd8db3f45508edd17a820e9265380e57341b7e279615a42c72dbb9c": "CFW 76",
    "d0b8199d4cfa17de6cc5886a0bc49852aee099f7dbb0ce0729305f426e424f00": "CFW 75",
    "8a2a1cefbef86a07608eb903d73f6ff4643f50b48197a15c4e77dbecd6335de6": "CFW 74",
    "21e5eecf9f028594673e5eabcf2e0cbe8b9222576d722b6b1b1b76cdbd37e79e": "CFW 73",
    "de1454eac24b1705763a2cffb18c440f7baea4080d0b2b488da2eb3517ea93de": "CFW 72",
    "b04ee221d16678d9303a1df120a960cdb37323ec52d104fb1b8b59f060aa07dc": "CFW 71",
    "5c63204062b6fc119f4dd3e5f3347332d963e5ffb4af64f8b074e5e6a1602176": "CFW 70",
    "4e77831263e4b341b0e0a717a5783b806f500aadb7cb3710b83fba61cac60fad": "CFW 69",
    "3b4bc561c19c5e815c383c5e1ef0c79c2e0dc6e348d243f26a7917b6f16f6934": "CFW 68",
    "187ccf2bcc5c17a212106e8a376745511e8289c4232b634a7ea94b9bf25a0979": "stock",
    "bc6aa1de703dfd456fd8fdd8de2cf9d917a0ab88291facaacfd3e215d5cb9ebd": "CFW 65",
    "679f695bb756e92684de658f24a457377f242b7eb8e51ab73b944b156486c81f": "CFW 67",
    "7fd7205f6fe7d9e66aade8ef1ff76452122a22055bae6f0d94e8172e15c8ba09": "CFW 66",
}
PACKETS = (bytes.fromhex("080a10086a021020"), bytes.fromhex("080a10086a0408011020"))
RETURN = 0x100000
SWITCH = 0x20077D6C
POWER = 0x20078445
LOG = 0x43D74E
GET_EVENT = 0x59C4E0
DISPATCH = 0x46AAEE
CODE = (
    (0x7CDA60, 0x7F0000), (0x563300, 0x565900), (0x5599CC, 0x5599EE), (0x559CE8, 0x559CEC),
    (0x559510, 0x55959C), (0x4A9FDC, 0x4A9FE0),
    (0x59C158, 0x59C228), (0x59C234, 0x59C300),
    (0x43C0E4, 0x43C280), (0x4ED000, 0x4EDC00), (0x4EA204, 0x4EA260),
    (0x4FA472, 0x4FA732), (0x4FC2DC, 0x4FC3B0), (0x49DD00, 0x49FD00),
    (0x492C9C, 0x492CD6), (0x439B20, 0x439DF0), (0x4A5E1A, 0x4A5E3C),
    (0x559A2E, 0x559BFE), (0x598FDE, 0x598FE4), (0x4A6362, 0x4A655C),
    (0x4A5ED6, 0x4A60C6), (0x4FA24E, 0x4FA270), (0x4F916A, 0x4F9196),
    (0x5597C8, 0x5598BE), (0x4BFF34, 0x4BFF3A), (0x59919E, 0x5991F8),
    (0x598E90, 0x598FDE),
)


def replay(main, switch, side, experiment, recovery=False, shift=0, restart=False, left_only=False):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.mem_map(0x430000, 0x3D0000)
    cpu.mem_write(0x438000, main)
    cpu.mem_protect(0x430000, 0x3D0000, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_map(0x20000000, 0x400000)
    cpu.mem_map(RETURN, 0x1000)
    cpu.mem_write(0x200778B8, bytes([1]))
    cpu.mem_write(SWITCH, bytes([1 - switch]))
    cpu.mem_write(POWER, bytes([1, 1]))
    cpu.mem_write(0x20001000, PACKETS[switch])
    cpu.reg_write(UC_ARM_REG_R4, 0x20001000)
    cpu.reg_write(UC_ARM_REG_R5, len(PACKETS[switch]))
    calls = []
    timers = []
    queued = []
    dmic = []
    open_replies = []
    rails = []
    cpu.mem_write(0x20004EB0, struct.pack("<II", 0, 0x5597F1))
    cpu.mem_write(0x20077E4C, struct.pack("<I", 1000))
    stubs = {
        0x465D4C: side, 0x442880: 50000, 0x442F90: 0, 0x442FF6: 0, LOG: 0,
        0x559280: 0, 0x5990BC: 0, 0x442B2A: 0, 0x59C3DC: 0,
        0x5574C0: 0, 0x59A480: 0, GET_EVENT: 0, 0x59A4E4: 0, 0x46F178: 1,
        0x44AE14: 0, 0x46D4A8: 0, 0x46D378: 0, 0x46F05C: 0, 0x4FCF32: 1,
        DISPATCH: 0, 0x45855E: 0x20010000, 0x442B64: 7, 0x442C4C: 0,
        0x55959C: 0, 0x59B8F0: 0, 0x598FE4: 0, 0x559222: 0, 0x5228C0: 0,
    }

    def hook(uc, address, size, data):
        if address in (0x4FA710, 0x559CEC, 0x4A9FE0):
            uc.emu_stop()
            return
        if address not in stubs:
            if not any(start <= address < end for start, end in CODE):
                raise ValueError(f"Unexpected instruction at {address:#x}")
            return
        arg = uc.reg_read(UC_ARM_REG_R0)
        if address == 0x442B64:
            timers.append((arg, uc.reg_read(UC_ARM_REG_R2)))
        elif address == 0x55959C:
            queued.append(bytes(uc.mem_read(arg, 12)))
        elif address == 0x59B8F0:
            dmic.append(arg)
            status, ack = open_replies.pop(0) if arg and open_replies else (0, 1)
            stubs[address] = status
            uc.mem_write(uc.reg_read(UC_ARM_REG_R1), bytes([ack, 0]))
        elif address == 0x5228C0:
            assert uc.mem_read(POWER + 1, 1)[0], "codec restarted without the I2S clock"
            rails.append((arg, uc.reg_read(UC_ARM_REG_R1)))
        elif address in (0x598FE4, 0x5990BC):
            uc.mem_write(POWER + 1, bytes([int(address == 0x598FE4)]))
        elif address == 0x5574C0:
            uc.mem_write(uc.reg_read(UC_ARM_REG_R1), bytes(1))
        elif address == GET_EVENT:
            uc.mem_write(arg, bytes([12, 0, 0, 0]))
        elif address == DISPATCH:
            assert arg == 7 and uc.reg_read(UC_ARM_REG_R2) == 11
        if address != LOG:
            calls.append((address, arg))
        uc.reg_write(UC_ARM_REG_R0, stubs[address])
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, hook)

    def invoke(entry, arg=0, stop=RETURN, param=0):
        calls.clear()
        cpu.reg_write(UC_ARM_REG_SP, 0x2000F000)
        cpu.reg_write(UC_ARM_REG_LR, RETURN | 1)
        cpu.reg_write(UC_ARM_REG_R0, arg)
        cpu.reg_write(UC_ARM_REG_R1, param)
        cpu.emu_start(entry | 1, RETURN, count=100000)
        assert cpu.reg_read(UC_ARM_REG_PC) == stop
        return [address for address, value in calls]

    config = invoke(0x4FA472, stop=0x4FA710)
    assert cpu.mem_read(SWITCH, 2) == bytes([switch, 32])
    assert config == [0x465D4C] + ([0x442880] if side == 1 else []) + [0x442F90, 0x442FF6]
    assert cpu.mem_read(POWER, 2) == bytes([1, 1])
    stop_calls = invoke(0x5597F0, 0x20002000)
    assert stop_calls == [0x559280, 0x5990BC, 0x442B2A, 0x59C3DC] and calls[-1][1] == 0
    assert cpu.mem_read(POWER, 1) == bytes([1])
    events = invoke(0x559A2E)
    assert events.count(GET_EVENT) == 1 and events.count(DISPATCH) == 1 - switch
    if experiment:
        restored = [] if left_only and side == 1 else [1]

        def setting(value):
            payload = bytes.fromhex("08011000aa060646430108") + bytes([value, 0])
            cpu.mem_write(0x20002100, payload)
            cpu.mem_write(0x20002200, struct.pack("<IIII", 0, 0x20002100, len(payload), 0))
            stubs[0x49F1A4] = 1
            cpu.reg_write(UC_ARM_REG_R2, 0x20002400)
            invoke(0x4A9FDC, 0x20002200, 0x4A9FE0)
            del stubs[0x49F1A4]

        def dispatch(msg):
            cpu.mem_write(0x20002300, msg)
            return invoke(0x559CE8, 0x20002300, 0x559CEC)

        stubs[0x442880] += 1000
        setting(1)
        assert len(queued) == 1 and len(timers) == 1
        dispatch(queued.pop())
        assert dmic == [0]
        assert DISPATCH not in invoke(0x559A2E)
        start = dispatch(struct.pack("<III", 0, 1, 1))
        assert dmic == [0, 1] and 0x598FE4 in start
        assert DISPATCH not in invoke(0x559A2E)
        dispatch(struct.pack("<III", 0, 1, 0))
        assert dmic == [0, 1, 0]
        setting(0)
        dispatch(queued.pop())
        assert dmic == [0, 1, 0] + restored
        stubs[0x442880] += 1000
        setting(1)
        dispatch(queued.pop())
        cpu.mem_write(0x20077E4C, struct.pack("<I", 91000))
        invoke(*timers[0])
        dispatch(queued.pop())
        assert dmic == [0, 1, 0] + restored + [0] + restored
        assert invoke(0x559A2E).count(DISPATCH) == 1 - switch
        if recovery:
            ctx = struct.unpack("<I", cpu.mem_read(0x2029F59C, 4))[0]
            for alternate in (0, 1):
                stubs[0x4BFF34] = alternate
                for sleep in (0, 1):
                    if sleep:
                        setting(1)
                        dispatch(queued.pop())
                    refused = [(-1, 0), (0, 0)]
                    for replies, flags in (
                        ((refused + [(0, 0)], 28), (refused + [(0, 1)], 20)) if restart else ((refused, 12),)
                    ) + (
                        ([(0, 0), (0, 1)], 4),
                        ([(0, 1)], 0),
                    ):
                        rails.clear()
                        dmic.clear()
                        open_replies[:] = replies
                        start = dispatch(struct.pack("<III", 0, 1, 1))
                        assert not open_replies and dmic == [1] * len(replies)
                        assert cpu.mem_read(ctx + 0xC01 + shift, 1)[0] == flags
                        cycled = [(6, 0), (7, 0), (8, 0), (6, 1), (7, 1), (8, 1)]
                        assert rails == (cycled if flags & 16 else [])
                        waits = [v for addr, v in calls if addr == 0x442B2A]
                        if flags & 16:
                            assert waits[:4] == [100, 5, 20, 1500]
                            waits = waits[4:]
                        if flags & 8:
                            assert not cpu.mem_read(POWER + 1, 1)[0]
                            assert (0x598FE4 in start) == bool(flags & 16)
                            assert [v for addr, v in calls if addr == 0x59C3DC] == [0]
                            assert 0x559222 not in start
                            assert not cpu.mem_read(0x200784E6, 1)[0]
                            assert cpu.mem_read(ctx + 0xC00 + shift, 1)[0] == sleep
                        else:
                            assert 0x598FE4 in start and not cpu.mem_read(ctx + 0xC00 + shift, 1)[0]
                            assert [v for addr, v in calls if addr == 0x59C3DC] == [1]
                            assert waits == ([] if alternate else [50, 50])
                            dispatch(struct.pack("<III", 0, 1, 0))
                    if sleep:
                        setting(0)
                        dispatch(queued.pop())
            print("  recording open recovery, refusal and subsequent restart passed")
    print(f"  side={side} switch={switch} baseline_dispatches={events.count(DISPATCH)} dmic={dmic}")


def replay_power(main, batched, shift=0, lens_shift=0, size=0, size_field=0x360):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.mem_map(0x430000, 0x3D0000)
    cpu.mem_write(0x438000, main)
    cpu.mem_protect(0x430000, 0x3D0000, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_map(0x20000000, 0x400000)
    cpu.mem_map(0xE000E000, 0x1000)
    ctx, cache, stack = 0x20010000, 0x20076C2C, 0x2000F000
    cpu.mem_write(0x2029F59C, struct.pack("<I", ctx))
    cpu.mem_write(ctx, struct.pack("<I", 0xC0FFEE72))
    cpu.mem_write(ctx + size_field, struct.pack("<I", size))
    cpu.reg_write(UC_ARM_REG_SP, stack)
    ticks = iter([0xFFFFFFF0, 16, 32, 160])
    modes = iter([0, 4])
    checks = []

    def hook(uc, address, size, data):
        if address == 0x49D148:
            value = next(ticks)
        elif address == 0x4718AE:
            assert uc.reg_read(UC_ARM_REG_R0) == 8
            uc.mem_write(0xE000ED10, struct.pack("<I", next(modes)))
            value = 0
        elif address == 0x4E00EC:
            checks.append(address)
            value = 0
        elif address == 0x465D4C:
            value = 1
        else:
            return
        uc.reg_write(UC_ARM_REG_R0, value)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, hook)

    def invoke(address):
        cpu.emu_start(address | 1, address + 4, count=2048)
        assert cpu.reg_read(UC_ARM_REG_PC) == address + 4
        assert cpu.reg_read(UC_ARM_REG_SP) == stack

    cpu.mem_write(cache + 8, struct.pack("<ii", 4000, 26))
    cpu.mem_write(stack + 12, bytes([0x75]))
    invoke(0x52E288)
    assert cpu.reg_read(UC_ARM_REG_R0) == 0x75
    cpu.reg_write(UC_ARM_REG_R1, cache)
    cpu.reg_write(UC_ARM_REG_R6, 3900)
    cpu.reg_write(UC_ARM_REG_R7, -2)
    invoke(0x558FF6)
    assert cpu.reg_read(UC_ARM_REG_R1) == cache
    assert cpu.mem_read(cache + 8, 8) == struct.pack("<ii", 3900, -2)
    invoke(0x4DFF34)
    assert checks == [0x4E00EC]
    for _ in range(2):
        cpu.reg_write(UC_ARM_REG_R0, 8)
        invoke(0x45910E)
        assert cpu.reg_read(UC_ARM_REG_R0) == 0
    assert struct.unpack("<8IB", cpu.mem_read(ctx + 0xC04 + shift, 33)) == (2, 96200, 128, 32, 24, 1, 1, 1, 2)
    if batched:
        cpu.mem_map(0x40008000, 0x1000)
        cpu.mem_write(0x40008208, struct.pack("<I", 6000))
        for offset in (10, 358, 3060 + lens_shift):
            cpu.mem_write(ctx + offset, bytes([1]))
        for blank, pending, compare, elapsed in ((0, 0, 6000, 1), (1, 0, 60000, 2),
                                                 (1, 0, 60000, 12), (1, 1, 6000, 22), (0, 0, 6000, 23)):
            cpu.mem_write(ctx + 3117 + shift, bytes([blank]))
            cpu.mem_write(ctx + 356, bytes([pending]))
            invoke(0x4462A6)
            assert cpu.mem_read(0x40008208, 4) == struct.pack("<I", compare)
            assert cpu.mem_read(0x20071440, 4) == struct.pack("<I", elapsed)
        print("  TIMER0 display sleep, LVGL time and pending-frame restoration passed")
    print("  nPM and BQ samples, device task, normal and deep sleep, timer wrap passed")


def probe(path):
    data = path.read_bytes()
    profile = IMAGES.get(hashlib.sha256(data).hexdigest())
    if not profile:
        raise ValueError(f"Unreviewed image {path}")
    bundle = parse_bundle(data)
    main = next(c.payload[32:] for c in bundle if c.type_id == 0)
    codec = next(c.payload for c in bundle if c.type_id == 4)
    assert b"hey_even" in codec and b"hi_even" in codec
    print(profile)
    revision = 0 if profile == "stock" else int(profile.split()[1])
    shift, lens_shift, size = ((56, 52, 0xCA8) if revision >= 79 else (56, 52, 0xCA4) if revision >= 78 else (56, 52, 0xC90) if revision >= 76 else (44, 40, 0xC84) if revision >= 72 else
                               (24, 24, 0xC68) if revision >= 71 else (0, 0, 0xC38 if revision >= 69 else 0xC34))
    if revision >= 68:
        replay_power(main, revision >= 69, shift, lens_shift, size, 0x36C if revision >= 76 else 0x360)
    for switch in (0, 1):
        for side in (1, 2):
            replay(main, switch, side, experiment=revision >= 67, recovery=revision >= 70, shift=shift,
                   restart=revision >= 75, left_only=revision >= 77)


if __name__ == "__main__":
    if not __debug__ or len(sys.argv) < 2:
        sys.exit("Run with assertions enabled and one or more reviewed G2 bundles")
    for filename in sys.argv[1:]:
        probe(Path(filename))
