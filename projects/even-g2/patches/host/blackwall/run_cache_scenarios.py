#!/usr/bin/env python3
"""Drive the G2 CFW object cache through its compiled code in Blackwall's Renode model.

The CFW main image boots from its reset vector on Blackwall's Faceclaw 38 board
model (the same stock 2.3.0.24 base) until the offline screen opens.
The runner then borrows the UI task at the entry of its periodic app callback
and calls cfw_receive_packet, the function the CFW installs in place of the
stock TPL_ReceivePacket call, with phone-shaped packets. Settings-channel
packets (sid 0x09, the FB_ACQUIRE/FB_RELEASE lease) enter the same function and
continue on the stock path to settings_decode_wrapper. Replies are read at the
stock BLE notification sender, frames at the physical 640x480 framebuffer.

The board model leaves about 1 s of virtual time: then the display task writes
MSPI0 (0x40060000), which the model refuses, and the machine stops. The scenarios
of a plan share that budget (the runner prints what it used), so there are six
plans, each its own boot: `offline` (the offline screen, the saved frame and its
return), `offline-close` (a double tap ends it), `cache` (the session, the lease
and presenting, with the presenting SHOWs last), `fade` (a TWEEN of an image's
ink), `eviction` (the order assets are freed in) and `stabilizer` (frames copied
under a stabilizer offset, then a field-134 CONFIGURE that starts the tick and
the stock compass). Lease expiry is forced by moving the lease
deadline to the current OS tick; the expiry handling that follows is unmodified.
The emulated board is the right lens, so packets carry the right-lens bit.

Prerequisites: Docker, the pinned Blackwall Renode image, a Blackwall checkout
(--blackwall), clang able to build patches/patches_main.c, and the CFW OTA image.

    docker pull --platform linux/arm64 ghcr.io/hmmhmmhm/blackwall-renode@sha256:4f5f20c390e8c0d2b6336cdb708023cd2110e98ebaed9ae59f995bc057cbc0f8
    python3 patches/host/blackwall/run_cache_scenarios.py

After a firmware change, rebuild the image first (./build_cfw.sh --skip-venv, or
patches/gen_patches.py then patches/apply_patches.py); the runner refuses an image
whose injected blob differs from what patches/build.py compiles now. Each run
writes firmware copies into a new directory under --runs, which must stay
outside every git repository. Exit status is 0 only if every scenario passes.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / 'patches'))
from g2flash import crc16, parse_firmware_segments  # noqa: E402
from patch_compress import APP_LOAD_ADDR, APP_PREAMBLE  # noqa: E402

DOCKER_IMAGE = ('ghcr.io/hmmhmmhm/blackwall-renode@sha256:'
                '4f5f20c390e8c0d2b6336cdb708023cd2110e98ebaed9ae59f995bc057cbc0f8')
MODEL_FILES = {
    'activation.cs': '3dea34f8c0be5bcc9e3b5ea548a1be5a80d74dc6942f92bad8c06c9f3e6140f5',
    'board.repl': 'a49cff74fa410454ce274bd8d05f5b392f26128a1541fce501fe35015db7207c',
    'run.py': 'd852a1390bf6d2e2f1b967ae88654a6d540a70adf9b02053f5529ea41e595908',
    'strict.cs': '45f01e572d6076b1d14b982e44937e7bde45b35fc981de4f7208f23dc7b67598',
    'touch-profile.json': '5b90c0397ebdaf8dbbae1730260c645a00065c7cd690bcd3a28f6a623ae64fcf',
}
FACECLAW_MAIN_LENGTH = 3829832
MAIN_VECTORS = (0x2007fb00, 0x601a3f)

STOCK = {
    'ble_send': 0x0047ee0a,
    'bridge_send': 0x0046a860,
    'display_stop': 0x0046a77a,
    'display_close': 0x00445ff4,
    'tcb_slot': 0x20077e38,
    'os_tick': 0x20077e4c,
    'framebuffer_slot': 0x200008b8,
    'ctx_slot': 0x2029f59c,
    'compass_start': 0x0056311a,
    'imu_set_mode': 0x004b7b54,
    'settings_send': 0x0047ef04,
}
CTX_MAGIC = 0xC0FFEE72
CTX_FIELDS = ('direct_lease_deadline', 'cache_epoch', 'scene', 'texture_cache', 'cache_lost', 'direct_active',
              'gate_timeouts')
PANEL_W, PANEL_H = 640, 480
RIGHT_LENS = 2
FIRST_FRAME_BUDGET_MS = 1000
SCRATCH = 0x21000000

TAG_RECEIVE, TAG_SEND, TAG_BRIDGE, TAG_SETTINGS, TAG_LOSE, TAG_REAP, TAG_DISPATCH, TAG_PRESENT = 1, 2, 3, 4, 5, 6, 7, 8
TAG_STAB_TICK, TAG_COMPASS_START, TAG_IMU_SET_MODE, TAG_STAB_GYRO, TAG_SETTINGS_SEND = 9, 10, 11, 12, 13
TAG_OFFLINE_PRESENT, TAG_DISPLAY_STOP = 14, 15
WATCHES = [
    (TAG_RECEIVE, 'cfw_receive_packet', 1, 2, 300),
    (TAG_SEND, 'ble_send', 2, 3, 300),
    (TAG_BRIDGE, 'bridge_send', 1, 2, 300),
    (TAG_SETTINGS, 'settings_decode_wrapper', -1, -1, 0),
    (TAG_LOSE, 'cfw_cache_lose', -1, -1, 0),
    (TAG_REAP, 'cfw_cache_reap', -1, -1, 0),
    (TAG_DISPATCH, 'cfw_scene_dispatch', -1, -1, 0),
    (TAG_PRESENT, 'cfw_present_rows', -1, -1, 0),
]
STAB_WATCHES = [
    (TAG_STAB_TICK, 'stab_tick', -1, -1, 0),
    (TAG_COMPASS_START, 'compass_start', -1, -1, 0),
    (TAG_IMU_SET_MODE, 'imu_set_mode', -1, -1, 0),
    (TAG_STAB_GYRO, 'stab_gyro_capture', -1, -1, 0),
    (TAG_SETTINGS_SEND, 'settings_send', 2, 3, 80),
]
OFFLINE_WATCHES = [
    (TAG_OFFLINE_PRESENT, 'cfw_offline_present', -1, -1, 0),
    (TAG_DISPLAY_STOP, 'display_stop', -1, -1, 0),
]
OFFLINE_FIELDS = {'offline.active': 1, 'offline.stated': 1, 'offline.connected': 1, 'offline.repaint': 1,
                  'offline.minute': 1, 'offline.opened_unlinked': 1, 'offline.closing': 1}
OFFLINE_PEEKS = {'frame_saved': (0x202de2fc, 4), 'evenhub_arena': (0x20077ed0, 4), 'clock_mode': (0x20076668, 4)}
OFFLINE_SAVED_MAGIC = 0x4b454550
EVENHUB_ARENA = 0x2029f99c
KEEPSAKE_SHOW = 0x11
PAGE_DOUBLE_TAP = 0x48
DASHBOARD_APP = 1
OFFLINE_STEPS = ('offline-reset', 'offline-put', 'offline-keep', 'offline-clock', 'offline-drop', 'offline-repaint', 'offline-frame')
STAB_FIELDS = {'stab.want_dx': 2, 'stab.want_dy': 2, 'stab.fb_dx': 2, 'stab.fb_dy': 2, 'stab.ext_top': 2,
               'stab.ext_bot': 2, 'stab.timer': 4, 'stab.ticking': 1, 'stab.imu_on': 1, 'stab.imu_owned': 1,
               'stab.rows_patched': 1, 'stab.imu_starts': 1, 'stab.table_fault': 1, 'stab.presents': 2,
               'stab.core.samples': 4, 'stab.core.cfg.flags': 1}
STAB_PEEKS = {'batch_now': (0x20078374, 2), 'gyro_now': (0x20005518, 1), 'imu_mode': (0x20078467, 1),
              'compass_open': (0x200779d8, 4), 'row1_flags': (0x20000ed0, 1), 'row1_period': (0x20000ed4, 4),
              'row1_batch': (0x20000edc, 4), 'row2_flags': (0x20000ee0, 1), 'row2_period': (0x20000ee4, 4),
              'row2_batch': (0x20000eec, 4)}
STAB_DX, STAB_DY = 6, -5
STAB_CONFIG = bytes((1, 0, 0x82, 32, 48, 0, 20, 2)) + struct.pack('<HHH', 448, 448, 30) + bytes(2)
STABILIZER_STEPS = ('stab-reset', 'stab-put', 'stab-band-put', 'stab-centred', 'stab-offset', 'stab-shifted',
                    'stab-centre', 'stab-recentred', 'stab-enable')
STATUS = {0: 'APPLIED', 1: 'STALE', 2: 'MISSING', 3: 'CAPACITY', 4: 'REFUSED', 5: 'UNCHANGED',
          6: 'DELTA', 7: 'SNAPSHOT', 8: 'RESET'}

EPOCH, EXPIRY_EPOCH, PRESENT_EPOCH = 0x1234, 0x2222, 0x3333
ASSET_ID, OBJECT_ID = 0x00000101, 0x00000201
CHUNKED_ASSET_ID = 0x00000102
TEXT = 'CACHE 53'
TEXT_X, TEXT_Y = 220, 220
BAND_ASSET_ID, BAND_OBJECT_ID = 0x00000103, 0x00000202
BAND_X, BAND_Y, BAND_W, BAND_H = 300, 120, 16, 16
BAND_TEXT_INK = 0x10
FILLER_ASSET_ID, FILLER_BATCH, FILLER_BATCHES = 0x00001000, 32, 9


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def main_body(image):
    segment = next(s for s in parse_firmware_segments(image) if s['fn'].endswith('s200_firmware_ota.bin'))
    payload = image[segment['off'] + 128:segment['off'] + 128 + segment['ps']]
    if struct.unpack_from('<I', payload, 0x14)[0] != APP_LOAD_ADDR:
        raise SystemExit('main-app preamble load address is not 0x438000')
    body = payload[APP_PREAMBLE:]
    if struct.unpack_from('<II', body) != MAIN_VECTORS:
        raise SystemExit('main vectors differ from the 2.3.0.24 base the board model was built for')
    return body


def cfw_symbols(body):
    built = subprocess.run([sys.executable, str(REPO / 'patches/build.py'), str(REPO / 'patches/patches_main.c'), '--json'],
                           capture_output=True, text=True, check=True, cwd=REPO)
    build = json.loads(built.stdout)
    text = bytes.fromhex(build['text'])
    for offset in range(len(body) - len(text), len(body) - len(text) - 8, -1):
        if body[offset:offset + len(text)] == text:
            base = APP_LOAD_ADDR + offset
            return {f['name']: base + f['offset'] for f in build['functions']}, base
    raise SystemExit('The image does not contain the blob patches/build.py compiles now. '
                     'Rebuild it with ./build_cfw.sh --skip-venv (or gen_patches.py + apply_patches.py).')


def context_layout(fields=CTX_FIELDS):
    source = '#include <stddef.h>\n#include "cfw_context.h"\nconst unsigned layout[] = {\n'
    source += ''.join(f'  offsetof(customCfwContext, {name}),\n' for name in fields) + '};\n'
    with tempfile.TemporaryDirectory() as scratch:
        path = Path(scratch) / 'layout.c'
        path.write_text(source)
        asm = subprocess.run(['clang', '--target=thumbv7em-none-eabi', '-mthumb', '-ffreestanding', '-O1', '-S',
                              '-I', str(REPO / 'patches'), '-o', '-', str(path)], capture_output=True, text=True, check=True)
    values = [int(v) for v in re.findall(r'^\s*\.long\s+(\d+)', asm.stdout.split('layout:', 1)[1], re.M)][:len(fields)]
    return dict(zip(fields, values))


def u16(v):
    return struct.pack('<H', v)


def u32(v):
    return struct.pack('<I', v)


def put_text(epoch, request):
    data = TEXT.encode()
    asset = bytes((0,)) + u32(ASSET_ID) + u32(1) + bytes((2,)) + u32(len(data)) + u32(0) + u16(len(data)) + data
    record = bytes((15, 1, 0x0f, 0)) + struct.pack('<hh', TEXT_X, TEXT_Y) + u32(ASSET_ID)
    return bytes((37,)) + u16(epoch) + u16(request) + asset + bytes((1,)) + u32(OBJECT_ID) + u32(1) + record


def show(epoch, request, flags):
    return bytes((38,)) + u16(epoch) + u16(request) + bytes((flags, 0, 0)) + u16(1) + u32(OBJECT_ID) + u32(1)


def show_nothing(epoch, request, present=True):
    """A SHOW of no objects: presenting, it blanks the panel; either way every object leaves the active list."""
    return bytes((38,)) + u16(epoch) + u16(request) + bytes((1 if present else 0, 0, 0)) + u16(0)


def put_chunk(epoch, request, offset, data):
    """One chunk of an 8-byte string asset sent in two halves."""
    return (bytes((37,)) + u16(epoch) + u16(request) + bytes((0,)) + u32(CHUNKED_ASSET_ID) + u32(1) + bytes((2,))
            + u32(8) + u32(offset) + u16(len(data)) + data)


def put_band(epoch, request):
    """A phone-drawn text band the way the phone sends one: a 16x16 image asset of full-ink
    pixels (RLE4) and an IMAGE object that takes its ink from the options nibble, here 0."""
    data = bytes((BAND_W, BAND_H, 0x0f, 255, 0x1f))
    asset = bytes((0,)) + u32(BAND_ASSET_ID) + u32(1) + bytes((0,)) + u32(len(data)) + u32(0) + u16(len(data)) + data
    record = bytes((14, 1, BAND_TEXT_INK, 0)) + struct.pack('<hh', BAND_X, BAND_Y) + u32(BAND_ASSET_ID)
    return bytes((37,)) + u16(epoch) + u16(request) + asset + bytes((1,)) + u32(BAND_OBJECT_ID) + u32(1) + record


def show_band(epoch, request, ink=None):
    """A presenting SHOW of the band; with `ink`, a two-frame TWEEN of x, y and the options byte to it."""
    ops = b''
    if ink is not None:
        ops = (bytes((5,)) + u32(BAND_OBJECT_ID) + u16(0x103) + bytes((2, 0, 0, 255, 255))
               + struct.pack('<hhh', BAND_X, BAND_Y, BAND_TEXT_INK | ink))
    return (bytes((38,)) + u16(epoch) + u16(request) + bytes((1, 0, 0)) + u16(1) + u32(BAND_OBJECT_ID) + u32(1)
            + ops)


def put_fillers(epoch, request, batch):
    """One PUT of FILLER_BATCH one-byte string assets no object references (a message applies at
    most 32 asset chunks). FILLER_BATCHES of them need more asset descriptors than the cache's
    256, so the last ones make the glasses evict."""
    first = FILLER_ASSET_ID + batch * FILLER_BATCH
    entries = b''.join(bytes((0,)) + u32(first + i) + u32(1) + bytes((2,)) + u32(1) + u32(0) + u16(1) + b'x'
                       for i in range(FILLER_BATCH))
    return bytes((37,)) + u16(epoch) + u16(request) + entries


def cfw_revision():
    source = (HERE.parents[1] / 'settings_ext.c').read_text()
    return int(re.search(r'caps\[\] = "GLASSLYCFW/(\d+)"', source).group(1))


def control_reset(epoch, request):
    return bytes((41,)) + u16(epoch) + u16(request) + bytes((0, 244))


def state(epoch):
    return bytes((40,)) + u16(epoch) + u32(0) + u16(0)


class Stream:
    """Phone packets for one lens. Like send_message_probe.make_packets, each private
    message is its own stream (RESET first, END last), so its ordinal is 0."""

    def __init__(self, lenses):
        self.lenses = lenses
        self.sequence = 0x40
        self.settings_sequence = 0x10

    def packet(self, chunk, first, last):
        flags = self.lenses | (0x80 if first else 0) | (0x40 if last else 0)
        body = bytes((flags,)) + chunk
        packet = bytes((0xaa, 0x21, self.sequence & 0xff, len(body) + 2, 1, 1, 0xf0, 0)) + body + crc16(body)
        self.sequence += 1
        return packet.hex()

    def message(self, message):
        record = bytes((self.lenses | 8,)) + u16(len(message)) + crc16(message) + message
        offsets = range(0, len(record), 233)
        return [self.packet(record[o:o + 233], o == 0, o + 233 >= len(record)) for o in offsets]

    def settings(self, op, value=0):
        self.settings_sequence += 1
        control = bytes((0x46, 0x43, 0x01, op, value, 0))
        package = bytes((0x08, 0x01, 0x10, 0x00, 0xaa, 0x06, len(control))) + control
        body = package + crc16(package)
        return [(bytes((0xaa, 0x21, self.settings_sequence, len(body), 1, 1, 0x09, 0x20)) + body).hex()]

    def stabilizer(self, op, config=b''):
        self.settings_sequence += 1
        control = bytes((0x47, 0x53, 0x01, op)) + config
        package = bytes((0x08, 0x01, 0x10, 0x00, 0xb2, 0x08, len(control))) + control
        body = package + crc16(package)
        return [(bytes((0xaa, 0x21, self.settings_sequence, len(body), 1, 1, 0x09, 0x20)) + body).hex()]


PLANS = ('offline', 'offline-close', 'cache', 'fade', 'eviction', 'stabilizer')
FILL_STEPS = tuple(f'fill-{batch}' for batch in range(FILLER_BATCHES))
FADE_STEPS = ('fade-reset', 'band-put', 'band-dark-show', 'band-fade-show')
EVICTION_STEPS = ('fill-reset', 'fill-put', 'fill-hide') + FILL_STEPS + ('held-show',)


def build_plan(symbols, lenses, layout, which='cache'):
    stream = Stream(lenses)
    steps = [dict(name='idle', op='run', ms=20, framebuffer=True)]

    def cfw(name, message, settle_ms=5, **extra):
        steps.append(dict(name=name, op='inject', packets=stream.message(message), settle_ms=settle_ms, **extra))

    def settings(name, op, value=0):
        steps.append(dict(name=name, op='inject', packets=stream.settings(op, value), settle_ms=40, ack_peer=True))

    if which == 'offline-close':
        extra = context_layout(tuple(OFFLINE_FIELDS))
        steps[0] = dict(name='offline-status', op='run', ms=60, ack_peer=True, framebuffer=True)
        steps.append(dict(name='offline-tap', op='call', entry=symbols['offline_page_event'],
                          arguments=[0, 0, PAGE_DOUBLE_TAP, 0], settle_ms=20))
        steps.append(dict(name='offline-exit', op='call', entry=STOCK['display_close'] | 1,
                          arguments=[DASHBOARD_APP, 0, 0, 0], settle_ms=600, framebuffer=True))
        plan = plan_of(steps, symbols, layout, WATCHES + OFFLINE_WATCHES)
        plan['ctx_extra'] = {name: [extra[name], size] for name, size in OFFLINE_FIELDS.items()}
        plan['peeks'] = {name: list(spec) for name, spec in OFFLINE_PEEKS.items()}
        return plan
    if which == 'offline':
        steps[0] = dict(name='offline-status', op='run', ms=120, ack_peer=True, framebuffer=True)
        settings('fb-acquire', 5)
        extra = context_layout(tuple(OFFLINE_FIELDS))
        cfw('offline-reset', control_reset(PRESENT_EPOCH, 1))
        cfw('offline-put', put_text(PRESENT_EPOCH, 2))
        cfw('offline-keep', show(PRESENT_EPOCH, 3, KEEPSAKE_SHOW), settle_ms=100, framebuffer=True)
        settings('offline-clock', 10, 1)
        settings('offline-drop', 6)
        steps.append(dict(name='offline-repaint', op='poke', writes=[[extra['offline.repaint'], 1, 1]]))
        steps.append(dict(name='offline-frame', op='run', ms=80, ack_peer=True, framebuffer=True))
        plan = plan_of(steps, symbols, layout, WATCHES + OFFLINE_WATCHES)
        plan['ctx_extra'] = {name: [extra[name], size] for name, size in OFFLINE_FIELDS.items()}
        plan['peeks'] = {name: list(spec) for name, spec in OFFLINE_PEEKS.items()}
        return plan
    settings('fb-acquire', 5)
    if which == 'fade':
        cfw('fade-reset', control_reset(PRESENT_EPOCH, 1))
        cfw('band-put', put_band(PRESENT_EPOCH, 23))
        cfw('band-dark-show', show_band(PRESENT_EPOCH, 14), settle_ms=60, framebuffer=True)
        cfw('band-fade-show', show_band(PRESENT_EPOCH, 15, ink=15), settle_ms=150, framebuffer=True)
        return plan_of(steps, symbols, layout)
    if which == 'eviction':
        cfw('fill-reset', control_reset(PRESENT_EPOCH, 1))
        cfw('fill-put', put_text(PRESENT_EPOCH, 2))
        cfw('fill-hide', show_nothing(PRESENT_EPOCH, 3, present=False))
        for batch, name in enumerate(FILL_STEPS):
            cfw(name, put_fillers(PRESENT_EPOCH, 40 + batch, batch))
        cfw('held-show', show(PRESENT_EPOCH, 16, 0))
        return plan_of(steps, symbols, layout)
    if which == 'stabilizer':
        extra = context_layout(tuple(STAB_FIELDS))

        def offset(name, dx, dy):
            steps.append(dict(name=name, op='poke', writes=[[extra['stab.want_dx'], 2, dx & 0xffff],
                                                            [extra['stab.want_dy'], 2, dy & 0xffff]]))

        cfw('stab-reset', control_reset(PRESENT_EPOCH, 1))
        cfw('stab-put', put_text(PRESENT_EPOCH, 2))
        cfw('stab-band-put', put_band(PRESENT_EPOCH, 3))
        cfw('stab-centred', show(PRESENT_EPOCH, 4, 1), settle_ms=150, framebuffer=True)
        offset('stab-offset', STAB_DX, STAB_DY)
        cfw('stab-shifted', show_band(PRESENT_EPOCH, 5, ink=15), settle_ms=150, framebuffer=True)
        offset('stab-centre', 0, 0)
        cfw('stab-recentred', show(PRESENT_EPOCH, 6, 1), settle_ms=150, framebuffer=True)
        steps.append(dict(name='stab-enable', op='inject', packets=stream.stabilizer(1, STAB_CONFIG),
                          settle_ms=300, ack_peer=True, framebuffer=True))
        plan = plan_of(steps, symbols, layout, WATCHES + STAB_WATCHES)
        plan['ctx_extra'] = {name: [extra[name], size] for name, size in STAB_FIELDS.items()}
        plan['peeks'] = {name: list(spec) for name, spec in STAB_PEEKS.items()}
        return plan
    cfw('reset', control_reset(EPOCH, 1))
    cfw('put', put_text(EPOCH, 2))
    cfw('show', show(EPOCH, 3, 0))
    cfw('stale', show(EPOCH - 1, 4, 0))
    settings('fb-renew', 5)
    cfw('renewed-show', show(EPOCH, 30, 0))
    settings('fb-release', 6)
    cfw('released-state', state(EPOCH))
    cfw('released-show', show(EPOCH, 5, 0))
    settings('fb-reacquire', 5)
    cfw('after-release-state', state(0))
    cfw('after-release-show', show(EPOCH, 6, 0))
    cfw('expiry-reset', control_reset(EXPIRY_EPOCH, 7))
    cfw('expiry-put', put_text(EXPIRY_EPOCH, 8))
    steps.append(dict(name='expiry-force', op='expire'))
    cfw('expiry-query', state(EXPIRY_EPOCH))
    cfw('expiry-show', show(EXPIRY_EPOCH, 9, 0))
    settings('expiry-reacquire', 5)
    cfw('expiry-state', state(0))
    cfw('present-reset', control_reset(PRESENT_EPOCH, 10))
    cfw('present-put', put_text(PRESENT_EPOCH, 11))
    cfw('chunk-first', put_chunk(PRESENT_EPOCH, 20, 0, b'HALF'))
    cfw('chunk-last', put_chunk(PRESENT_EPOCH, 21, 4, b'WAYS'))
    cfw('chunk-resent', put_chunk(PRESENT_EPOCH, 22, 4, b'WAYS'))
    cfw('present-show', show(PRESENT_EPOCH, 12, 1), settle_ms=90, framebuffer=True)
    cfw('repeat-id-show', show_nothing(PRESENT_EPOCH, 12), settle_ms=90, framebuffer=True)
    cfw('fresh-id-show', show_nothing(PRESENT_EPOCH, 13), settle_ms=90, framebuffer=True)
    return plan_of(steps, symbols, layout)


def plan_of(steps, symbols, layout, watches=None):
    plan = dict(
        steps=steps, entry=symbols['cfw_receive_packet'], scratch=SCRATCH, borrow_pc=symbols['offline_ui_event'],
        tcb_slot=STOCK['tcb_slot'], tcb_name_offset=0x34, os_tick=STOCK['os_tick'],
        framebuffer_slot=STOCK['framebuffer_slot'], framebuffer_bytes=PANEL_W * PANEL_H // 2,
        ctx_slot=STOCK['ctx_slot'], ctx_magic=CTX_MAGIC, ctx_layout=layout, borrow_wait_ms=400, call_wait_ms=1500,
        watches=[dict(tag=tag, pc=(symbols.get(name) or STOCK[name]) & ~1, data_register=d,
                      length_register=n, max_length=cap) for tag, name, d, n, cap in watches or WATCHES])
    return plan


def stage(output, blackwall, body, plan):
    model = Path(blackwall) / 'models/faceclaw38'
    output.mkdir(mode=0o700, parents=True)
    (output / 'exports').mkdir(mode=0o700)
    for name, expected in MODEL_FILES.items():
        data = (model / name).read_bytes()
        if sha256(data) != expected:
            raise SystemExit(f'Blackwall model file changed since review: {name}')
        if name == 'run.py':
            needle = f',{FACECLAW_MAIN_LENGTH})'
            if data.decode().count(needle) != 1:
                raise SystemExit('run.py main-length argument not found')
            data = data.decode().replace(needle, f',{len(body)})').encode()
        (output / name).write_bytes(data)
    for name in ('cache_probe.cs', 'cache_driver.py'):
        (output / name).write_bytes((HERE / name).read_bytes())
    (output / 'probe.resc').write_text(
        'include @/work/strict.cs\ninclude @/work/activation.cs\ninclude @/work/cache_probe.cs\n'
        'mach create "glassly-cache-probe"\nmachine LoadPlatformDescription @/work/board.repl\n'
        'sysbus LoadBinary @/work/itcm-fill.bin 0\nsysbus LoadBinary @/work/sram-fill.bin 0x20000000\n'
        'sysbus LoadBinary @/work/main.bin 0x438000\ncpu VectorTableOffset 0x438000\n'
        'include @/work/run.py\ninclude @/work/cache_driver.py\nquit\n')
    (output / 'main.bin').write_bytes(body)
    (output / 'sram-fill.bin').write_bytes(b'\xa5' * 3670016)
    (output / 'itcm-fill.bin').write_bytes(b'\xa5' * 262144)
    (output / 'cache-plan.json').write_text(json.dumps(plan, indent=1))


def run_renode(output, timeout):
    inspect = subprocess.run(['docker', 'image', 'inspect', DOCKER_IMAGE, '--format', '{{.Architecture}} {{.Os}}'],
                             capture_output=True, text=True)
    if inspect.returncode or inspect.stdout.split() != ['arm64', 'linux']:
        raise SystemExit(f'Pinned Renode image missing. Run: docker pull --platform linux/arm64 {DOCKER_IMAGE}')
    command = ['docker', 'run', '--rm', '-i', '--network', 'none', '--memory', '1g', '--cpus', '1',
               '--pids-limit', '128', '--cap-drop', 'ALL', '--security-opt', 'no-new-privileges',
               '--mount', f'type=bind,source={output},target=/work,readonly',
               '--mount', f'type=bind,source={output / "exports"},target=/work-output',
               DOCKER_IMAGE, '--disable-gui', '--console', '-p', '-e', 'quit', '/work/probe.resc']
    read_end, write_end = os.pipe()
    try:
        with (output / 'renode.log').open('w') as log:
            result = subprocess.run(command, stdin=read_end, stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
    finally:
        os.close(read_end)
        os.close(write_end)
    return result.returncode


def parse_send(row):
    data = bytes.fromhex(row['data'])
    sid = row['r'][1] & 0xff
    if sid != 0xf0 or not data:
        return dict(sid=sid, raw=row['data'])
    if data[0] == 5 and len(data) >= 15:
        return dict(sid=sid, kind='reply', stream=data[1], ordinal=data[2] | data[3] << 8, lens=data[4], mode=data[5],
                    request=data[6] | data[7] << 8, status=STATUS.get(data[8], data[8]),
                    epoch=data[9] | data[10] << 8, revision=struct.unpack_from('<I', data, 11)[0], extra=data[15:].hex())
    if data[0] in (1, 3) and len(data) >= 9:
        return dict(sid=sid, kind='ack' if data[0] == 1 else 'nack', stream=data[1], ordinal=data[2] | data[3] << 8,
                    lens=data[4], size=data[5] | data[6] << 8)
    return dict(sid=sid, raw=row['data'])


def framebuffer_png(fb, path):
    rows = []
    for y in range(PANEL_H):
        line = fb[y * PANEL_W // 2:(y + 1) * PANEL_W // 2]
        rows.append(b'\x00' + bytes(v for byte in line for v in ((byte >> 4) * 17, (byte & 15) * 17)))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', PANEL_W, PANEL_H, 8, 0, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))


def lit_box(fb):
    xs, ys = [], []
    for i, byte in enumerate(fb):
        if byte:
            y, x = divmod(i, PANEL_W // 2)
            ys.append(y)
            xs += ([2 * x] if byte >> 4 else []) + ([2 * x + 1] if byte & 15 else [])
    return (min(xs), min(ys), max(xs), max(ys)) if xs else None


class Evidence:
    def __init__(self, report, output):
        self.steps = {step['name']: step for step in report['results']}
        self.output = output

    def ran(self, *names):
        return all(name in self.steps and not any('error' in p for p in self.steps[name].get('packets', []))
                   for name in names)

    def sends(self, name):
        return [parse_send(row) for row in self.steps[name]['rows'] if row['tag'] == TAG_SEND]

    def answer(self, name):
        """The cache reply and transport ACK/NACK sent while this step's message was processed."""
        mine = [s for s in self.sends(name) if s.get('ordinal') == 0]
        replies = [s for s in mine if s.get('kind') == 'reply']
        acks = [s['kind'] for s in mine if s.get('kind') in ('ack', 'nack')]
        return (replies[0] if len(replies) == 1 else None), acks

    def hits(self, name, tag):
        return [row for row in self.steps[name]['rows'] if row['tag'] == tag]

    def framebuffer(self, name):
        info = self.steps.get(name, {}).get('framebuffer', {})
        return (self.output / 'exports' / info['file']).read_bytes() if 'file' in info else None


def describe(answer):
    reply, acks = answer
    text = (f"{reply['status']} mode {reply['mode']} req {reply['request']} epoch 0x{reply['epoch']:04x} "
            f"rev {reply['revision']} lens {reply['lens']} extra {reply['extra'] or '-'}") if reply else 'no reply'
    return f"{text}; transport {'/'.join(acks) or 'silent'}"


def is_reply(answer, mode, status, request, epoch=None):
    reply, acks = answer
    return bool(reply and reply['mode'] == mode and reply['status'] == status and reply['request'] == request
                and (epoch is None or reply['epoch'] == epoch) and acks == ['ack'])


def epoch_of(answer):
    return answer[0]['epoch'] if answer[0] else None


def scenario_checks(ev):
    """Yield (scenario, steps it needs, check) where check returns (passed, detail)."""
    def lease():
        hits = ev.hits('fb-acquire', TAG_SETTINGS)
        ctx = ev.steps['fb-acquire']['context']
        ok = len(hits) == 1 and ctx.get('lease_deadline', 0) > ev.steps['fb-acquire']['start_os_tick']
        return ok, (f"settings_decode_wrapper calls {len(hits)}; lease deadline {ctx.get('lease_deadline')} "
                    f"at os tick {ev.steps['fb-acquire']['end_os_tick']}")
    yield 'FB_ACQUIRE over sid 0x09 arms the framebuffer lease', ('fb-acquire',), lease

    def reset():
        answer = ev.answer('reset')
        return is_reply(answer, 41, 'APPLIED', 1, EPOCH), describe(answer)
    yield 'RESET adopts the phone epoch', ('reset',), reset

    def put():
        answer = ev.answer('put')
        return is_reply(answer, 37, 'APPLIED', 2, EPOCH) and answer[0]['revision'] > 0, describe(answer)
    yield 'PUT string asset + TEXT object', ('put',), put

    def show_refs():
        answer = ev.answer('show')
        return is_reply(answer, 38, 'APPLIED', 3, EPOCH), describe(answer)
    yield 'SHOW resolves the cached (id, version) reference', ('show',), show_refs

    def stale():
        answer, shown = ev.answer('stale'), ev.answer('show')
        same_revision = bool(answer[0] and shown[0] and answer[0]['revision'] == shown[0]['revision'])
        epochs = (ev.steps['show']['context'].get('epoch'), ev.steps['stale']['context'].get('epoch'))
        presents = len(ev.hits('stale', TAG_PRESENT))
        ok = is_reply(answer, 38, 'STALE', 4, EPOCH) and same_revision and epochs == (EPOCH, EPOCH) and presents == 0
        return ok, describe(answer) + f'; revision unchanged {same_revision}, ctx epoch {epochs}, presents {presents}'
    yield 'Old epoch is answered STALE and changes nothing', ('show', 'stale'), stale

    def renew():
        before, after = ev.steps['stale']['context'], ev.steps['fb-renew']['context']
        shown, again = ev.answer('show'), ev.answer('renewed-show')
        same_revision = bool(shown[0] and again[0] and shown[0]['revision'] == again[0]['revision'])
        ok = (len(ev.hits('fb-renew', TAG_LOSE)) == 0 and after.get('epoch') == EPOCH
              and after.get('lease_deadline', 0) > before.get('lease_deadline', 0)
              and is_reply(again, 38, 'APPLIED', 30, EPOCH) and same_revision)
        return ok, (f"lease deadline {before.get('lease_deadline')} -> {after.get('lease_deadline')}, "
                    f"ctx epoch 0x{after.get('epoch', 0):04x}; SHOW after the renewal {describe(again)}, "
                    f'revision unchanged {same_revision}')
    yield 'FB_ACQUIRE while the lease is held renews it and keeps the epoch and the cache', (
        'show', 'stale', 'fb-renew', 'renewed-show'), renew

    def release():
        lost = ev.hits('fb-release', TAG_LOSE)
        ctx = ev.steps['fb-release']['context']
        query, gated = ev.answer('released-state'), ev.answer('released-show')
        moved = epoch_of(query)
        ok = (ctx.get('lease_deadline') == 0 and ctx.get('epoch') not in (None, EPOCH) and moved == ctx.get('epoch')
              and is_reply(query, 40, 'STALE', 0, moved) and gated == (None, ['nack']))
        return ok, (f"cfw_cache_lose calls {len(lost)}, lease deadline {ctx.get('lease_deadline')}; "
                    f"old-epoch STATE {describe(query)}; SHOW without lease {describe(gated)}")
    yield 'FB_RELEASE drops the lease, moves the epoch, NACKs lease-gated requests', (
        'fb-release', 'released-state', 'released-show'), release

    def moved():
        query, old = ev.answer('after-release-state'), ev.answer('after-release-show')
        epoch = epoch_of(query)
        ok = (query[0] is not None and query[1] == ['ack'] and epoch not in (None, 0, EPOCH)
              and is_reply(old, 38, 'STALE', 6, epoch))
        return ok, f'STATE {describe(query)} | old-epoch SHOW {describe(old)}'
    yield 'After re-acquire the moved epoch holds; an old-epoch SHOW is STALE', (
        'fb-reacquire', 'after-release-state', 'after-release-show'), moved

    def expiry():
        setup = ev.answer('expiry-put')
        forced = ev.steps['expiry-force'].get('expire', {})
        gated, query = ev.answer('expiry-show'), ev.answer('expiry-state')
        ctx = ev.steps['expiry-show']['context']
        epoch = epoch_of(query)
        ok = (is_reply(setup, 37, 'APPLIED', 8, EXPIRY_EPOCH) and 'error' not in forced and gated == (None, ['nack'])
              and ctx.get('lease_deadline') == 0 and ctx.get('epoch') not in (None, EXPIRY_EPOCH)
              and epoch not in (None, 0, EXPIRY_EPOCH))
        return ok, (f"setup PUT {describe(setup)}; deadline {forced.get('deadline_before')} forced to {forced.get('deadline_after')}; "
                    f"SHOW {describe(gated)}, then ctx epoch 0x{ctx.get('epoch', 0):04x} lease {ctx.get('lease_deadline')}; "
                    f"STATE after re-acquire {describe(query)}")
    yield 'Lease expiry (deadline forced to now) moves the epoch', (
        'expiry-reset', 'expiry-put', 'expiry-force', 'expiry-query', 'expiry-show', 'expiry-reacquire', 'expiry-state'), expiry

    def expired_query():
        query = ev.answer('expiry-query')
        before = ev.steps['expiry-force']['context']
        after = ev.steps['expiry-query']['context']
        moved = after.get('epoch')
        ok = (before.get('epoch') == EXPIRY_EPOCH and before.get('scene') and moved not in (None, EXPIRY_EPOCH)
              and is_reply(query, 40, 'STALE', 0, moved) and after.get('lease_deadline') == 0 and after.get('scene') == 0)
        return ok, (describe(query) + f"; ctx epoch 0x{before.get('epoch', 0):04x} -> 0x{moved or 0:04x}, "
                    f"lease {after.get('lease_deadline')}, cache block {after.get('scene', 0):#x}")
    yield 'A STATE after the lease deadline passed sees the loss: STALE with the moved epoch (revision 55)', (
        'expiry-put', 'expiry-force', 'expiry-query'), expired_query

    def present():
        answer = ev.answer('present-show')
        before, after = ev.framebuffer('idle'), ev.framebuffer('present-show')
        if after:
            framebuffer_png(after, ev.output / 'present-show.png')
        if before:
            framebuffer_png(before, ev.output / 'idle.png')
        box = lit_box(after) if after else None
        presents = len(ev.hits('present-show', TAG_PRESENT))
        near = bool(box and abs(box[0] - TEXT_X) <= 4 and abs(box[1] - TEXT_Y) <= 8
                    and 40 <= box[2] - box[0] <= 160 and 8 <= box[3] - box[1] <= 30)
        ok = is_reply(answer, 38, 'APPLIED', 12, PRESENT_EPOCH) and presents >= 1 and near
        return ok, describe(answer) + f'; cfw_present_rows calls {presents}; lit pixels only in box {box}'
    yield 'Presenting SHOW draws the cached text on the panel framebuffer', (
        'present-reset', 'present-put', 'present-show'), present

    def resent_chunk():
        first, last, resent = ev.answer('chunk-first'), ev.answer('chunk-last'), ev.answer('chunk-resent')
        revision = cfw_revision()
        expected = 'APPLIED' if revision >= 54 else 'REFUSED'
        ok = (is_reply(first, 37, 'APPLIED', 20, PRESENT_EPOCH) and is_reply(last, 37, 'APPLIED', 21, PRESENT_EPOCH)
              and is_reply(resent, 37, expected, 22, PRESENT_EPOCH))
        return ok, f'revision {revision} expects {expected}: last chunk {describe(last)}; the same chunk again {describe(resent)}'
    yield 'The last chunk of a complete asset sent again is a no-op from revision 54 and refused before', (
        'chunk-first', 'chunk-last', 'chunk-resent'), resent_chunk

    def repeated_request():
        repeat, fresh = ev.answer('repeat-id-show'), ev.answer('fresh-id-show')
        shown = lit_box(ev.framebuffer('present-show') or b'')
        after_repeat = lit_box(ev.framebuffer('repeat-id-show') or b'')
        after_fresh = lit_box(ev.framebuffer('fresh-id-show') or b'')
        ok = (is_reply(repeat, 38, 'APPLIED', 12, PRESENT_EPOCH) and shown is not None and after_repeat == shown
              and is_reply(fresh, 38, 'APPLIED', 13, PRESENT_EPOCH) and after_fresh is None)
        return ok, (f'same id: {describe(repeat)}, lit box {shown} -> {after_repeat}; '
                    f'new id: {describe(fresh)}, lit box -> {after_fresh}')
    yield 'A different SHOW reusing the last applied request id is acknowledged and not applied', (
        'present-show', 'repeat-id-show', 'fresh-id-show'), repeated_request


    def band_fade():
        put, dark, fade = ev.answer('band-put'), ev.answer('band-dark-show'), ev.answer('band-fade-show')
        dark_fb, lit_fb = ev.framebuffer('band-dark-show'), ev.framebuffer('band-fade-show')
        if lit_fb:
            framebuffer_png(lit_fb, ev.output / 'band-fade-show.png')
        dark_box = lit_box(dark_fb) if dark_fb else 'no framebuffer'
        box = lit_box(lit_fb) if lit_fb else None
        tile = (BAND_X, BAND_Y, BAND_X + BAND_W - 1, BAND_Y + BAND_H - 1)
        level = None
        if lit_fb and box == tile:
            byte = lit_fb[(BAND_Y + BAND_H // 2) * (PANEL_W // 2) + (BAND_X + BAND_W // 2) // 2]
            level = byte >> 4
        ok = (is_reply(put, 37, 'APPLIED', 23, PRESENT_EPOCH) and is_reply(dark, 38, 'APPLIED', 14, PRESENT_EPOCH)
              and dark_box is None and is_reply(fade, 38, 'APPLIED', 15, PRESENT_EPOCH) and box == tile and level == 15)
        return ok, (f'PUT {describe(put)}; at ink 0 lit box {dark_box}; after the TWEEN to ink 15 lit box {box} '
                    f'(the tile is {tile}), gray level {level}')
    yield 'One full-ink image asset is dark at ink 0 and fades to full ink by a TWEEN of its options, with no new upload', (
        'fade-reset', 'band-put', 'band-dark-show', 'band-fade-show'), band_fade


    def held_asset_survives():
        hidden, shown = ev.answer('fill-hide'), ev.answer('held-show')
        fills = [ev.answer(name) for name in FILL_STEPS]
        applied = all(is_reply(answer, 37, 'APPLIED', 40 + batch, PRESENT_EPOCH) for batch, answer in enumerate(fills))
        evicted = [int(answer[0]['extra'][:2] or '0', 16) if answer[0] else 0 for answer in fills]
        overflow = 1 + FILLER_BATCH * FILLER_BATCHES - 256
        ok = (is_reply(hidden, 38, 'APPLIED', 3, PRESENT_EPOCH) and applied and sum(evicted) >= overflow
              and is_reply(shown, 38, 'APPLIED', 16, PRESENT_EPOCH))
        return ok, (f'{FILLER_BATCH * FILLER_BATCHES} unreferenced assets after the text asset: every PUT applied {applied}, '
                    f'evictions per PUT {evicted} (at least {overflow} needed); '
                    f'SHOW of the older cached text object {describe(shown)}')
    yield 'Evicting for unreferenced assets spares an older asset a cached, off-screen object holds', (
        'fill-put', 'fill-hide') + FILL_STEPS + ('held-show',), held_asset_survives

    def offline_extra(name):
        return ev.steps[name].get('context_extra', {})

    def offline_status():
        fb, extra = ev.framebuffer('offline-status'), offline_extra('offline-status')
        if fb:
            framebuffer_png(fb, ev.output / 'offline-status.png')
        box = lit_box(fb) if fb else None
        arena = ev.steps['offline-status']['peeks']['evenhub_arena']
        ok = (box is not None and extra.get('offline.active') == 1 and extra.get('offline.stated') == 1
              and extra.get('offline.connected') == 0 and arena == EVENHUB_ARENA)
        return ok, f'lit box {box}; {extra}; EvenHub heap at 0x{arena:08x}'
    yield 'The boot double tap opens the offline screen in place of the stock dashboard', ('offline-status',), offline_status

    def keepsake():
        answer = ev.answer('offline-keep')
        before, after = (ev.steps[name]['peeks']['frame_saved'] for name in ('offline-put', 'offline-keep'))
        ok = (is_reply(answer, 38, 'APPLIED', 3, PRESENT_EPOCH) and before == 0 and after == OFFLINE_SAVED_MAGIC)
        return ok, f'{describe(answer)}; frame marker 0x{before:08x} -> 0x{after:08x}'
    yield 'A keepsake SHOW saves its settled frame', ('offline-put', 'offline-keep'), keepsake

    def clock_mode():
        before, after = (ev.steps[name]['peeks']['clock_mode'] for name in ('offline-keep', 'offline-clock'))
        return before == 0 and after == 1, f'stock clock mode {before} -> {after}'
    yield 'The phone switches the stock clock setting to 12-hour', ('offline-keep', 'offline-clock'), clock_mode

    def dimmed_frame():
        shown, offline = ev.framebuffer('offline-keep'), ev.framebuffer('offline-frame')
        if offline:
            framebuffer_png(offline, ev.output / 'offline-frame.png')
        if not shown or not offline:
            return False, 'framebuffer missing'
        left, top, right, bottom = lit_box(shown)
        stride = PANEL_W // 2
        above = [(shown[i], offline[i]) for i in range((bottom + 1) * stride)]
        wrong = sum(b != (a >> 1 & 0x77) for a, b in above)
        below = lit_box(bytes((bottom + 1) * stride) + offline[(bottom + 1) * stride:])
        return wrong == 0 and below is not None, (
            f'text box {(left, top, right, bottom)}: {wrong} bytes differ from half brightness; label box {below}')
    yield 'With the lease gone, the saved frame comes back at half brightness with the label under it', (
        'offline-keep', 'offline-drop', 'offline-repaint', 'offline-frame'), dimmed_frame

    def tap_closes():
        extra, stops = offline_extra('offline-tap'), ev.hits('offline-tap', TAG_DISPLAY_STOP)
        after = offline_extra('offline-exit')
        ok = len(stops) == 1 and extra.get('offline.active') == 1 and after.get('offline.active') == 0
        return ok, (f'RequestDisplayStop calls {len(stops)}; active {extra.get("offline.active")} -> '
                    f'{after.get("offline.active")} once the UI task gets the close (sent here in place of the absent left lens)')
    yield 'A double tap asks both lenses to close, and the close ends the offline screen', (
        'offline-status', 'offline-tap', 'offline-exit'), tap_closes

    def stab_extra(name):
        return ev.steps[name].get('context_extra', {})

    def signed16(value):
        return value - 0x10000 if value is not None and value >= 0x8000 else value

    def glass_offset(name):
        extra = stab_extra(name)
        return signed16(extra.get('stab.fb_dx')), signed16(extra.get('stab.fb_dy'))

    def shifted_band():
        answer = ev.answer('stab-shifted')
        fb = ev.framebuffer('stab-shifted')
        want = bytearray(PANEL_W * PANEL_H // 2)
        for y in range(BAND_Y + STAB_DY, BAND_Y + STAB_DY + BAND_H):
            start = y * (PANEL_W // 2) + (BAND_X + STAB_DX) // 2
            want[start:start + BAND_W // 2] = b'\xff' * (BAND_W // 2)
        if fb:
            framebuffer_png(fb, ev.output / 'stab-shifted.png')
        differing = sum(a != b for a, b in zip(fb or b'', want)) if fb else None
        ok = (is_reply(answer, 38, 'APPLIED', 5, PRESENT_EPOCH) and differing == 0
              and glass_offset('stab-shifted') == (STAB_DX, STAB_DY))
        return ok, (f"{describe(answer)}; glass offset {glass_offset('stab-shifted')}; lit box {lit_box(fb) if fb else None}, "
                    f'{differing} bytes differ from the band alone at ({BAND_X + STAB_DX}, {BAND_Y + STAB_DY})')
    yield 'A frame presented under a stabilizer offset lands shifted and the previous frame is cleared', (
        'stab-put', 'stab-band-put', 'stab-centred', 'stab-offset', 'stab-shifted'), shifted_band

    def recentred():
        answer = ev.answer('stab-recentred')
        first, last = ev.framebuffer('stab-centred'), ev.framebuffer('stab-recentred')
        box = lit_box(first) if first else None
        differing = sum(a != b for a, b in zip(first, last)) if first and last else None
        ok = (is_reply(answer, 38, 'APPLIED', 6, PRESENT_EPOCH) and box is not None and differing == 0
              and box[0] >= TEXT_X and box[1] >= TEXT_Y and glass_offset('stab-recentred') == (0, 0))
        return ok, (f"{describe(answer)}; glass offset {glass_offset('stab-recentred')}; text box {box}; "
                    f'{differing} bytes differ from the first centred frame')
    yield 'Clearing the offset puts the next frame back where the first one was, byte for byte', (
        'stab-centred', 'stab-shifted', 'stab-centre', 'stab-recentred'), recentred

    def enable():
        step = ev.steps['stab-enable']
        extra, peeks = stab_extra('stab-enable'), step.get('peeks', {})
        ticks = ev.hits('stab-enable', TAG_STAB_TICK)
        status = [row['data'] for row in ev.hits('stab-enable', TAG_SETTINGS_SEND)
                  if row['data'].startswith('08031000ba083d475301')]
        echoed = bool(status) and bytes.fromhex(status[0])[15:31] == STAB_CONFIG
        ok = (len(ev.hits('stab-enable', TAG_SETTINGS)) == 1 and extra.get('stab.core.cfg.flags') == 1
              and extra.get('stab.timer', 0) != 0 and len(ticks) >= 2 and len(status) == 1 and echoed)
        return ok, (f"settings_decode_wrapper calls {len(ev.hits('stab-enable', TAG_SETTINGS))}; config flags "
                    f"{extra.get('stab.core.cfg.flags')}; timer 0x{extra.get('stab.timer', 0):x}; stab_tick ran {len(ticks)} times on "
                    f"{sorted(set(row.get('task') or hex(row['tcb']) for row in ticks))}; status notifies {len(status)}, "
                    f'configuration echoed {echoed}')
    yield 'CONFIGURE over sid 0x09 field 134 starts the stabilizer tick and answers with a status', (
        'stab-recentred', 'stab-enable'), enable

    def imu():
        step = ev.steps['stab-enable']
        extra, peeks = stab_extra('stab-enable'), step.get('peeks', {})
        starts = len(ev.hits('stab-enable', TAG_COMPASS_START))
        modes = ev.hits('stab-enable', TAG_IMU_SET_MODE)
        gyro = len(ev.hits('stab-enable', TAG_STAB_GYRO))
        before = ev.steps['stab-recentred'].get('peeks', {})
        ok = (starts == 1 and extra.get('stab.imu_on') == 1 and extra.get('stab.rows_patched') == 1
              and extra.get('stab.table_fault') == 0 and before.get('row2_batch') == 10 and before.get('row2_period') == 10000
              and peeks.get('row1_batch') == 2 and peeks.get('row2_batch') == 2 and peeks.get('row2_flags', 0) & 2
              and [row['r'][0] for row in modes] == [2]
              and all(row.get('task') == 'sensor_hub' for row in modes))
        return ok, (f"StartIMUCompassFunc calls {starts}; imu_on {extra.get('stab.imu_on')} rows_patched "
                    f"{extra.get('stab.rows_patched')} table_fault {extra.get('stab.table_fault')}; row 2 batch "
                    f"{before.get('row2_batch')} -> {peeks.get('row2_batch')}, period {before.get('row2_period')} us, flags "
                    f"0x{peeks.get('row2_flags', 0):02x}; DRV_IMUSetMode calls {[row['r'][0] for row in modes]} on "
                    f"{sorted(set(row.get('task') or hex(row['tcb']) for row in modes))}; batch in effect "
                    f"{peeks.get('batch_now')}, gyro samples hooked {gyro} (the board model stops at the IMU's first "
                    f'I2C write inside DRV_IMUSetMode, so the batch reaching the chip is not observable here)')
    yield 'The tick opens the stock compass and the sensor hub starts work mode 2 from the row with the lowered batch', (
        'stab-recentred', 'stab-enable'), imu


def evaluate(ev, which='cache'):
    verdicts = []
    for name, needs, check in scenario_checks(ev):
        home = 'offline-close' if needs[-1] == 'offline-exit' else 'offline' if needs[-1] in ('offline-status',) + OFFLINE_STEPS else 'fade' if needs[-1] in FADE_STEPS else 'eviction' if needs[-1] in EVICTION_STEPS else 'stabilizer' if needs[-1] in STABILIZER_STEPS else 'cache'
        if home != which and (needs != ('fb-acquire',) or which == 'offline-close'):
            continue
        if not ev.ran(*needs):
            missing = [n for n in needs if n not in ev.steps]
            verdicts.append((name, 'INCONCLUSIVE', f'steps not reached: {missing or needs}'))
            continue
        passed, detail = check()
        verdicts.append((name, 'VERIFIED' if passed else 'NOT VERIFIED', detail))
    return verdicts


def outside_git(path):
    return not any((parent / '.git').exists() for parent in [path, *path.parents])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--image', type=Path, default=REPO / 'g2_2.3.0.24_cfw.bin')
    parser.add_argument('--blackwall', type=Path, default=Path.home() / 'dev/blackwall')
    parser.add_argument('--runs', type=Path, default=Path.home() / 'dev/blackwall-runs')
    parser.add_argument('--evaluate', type=Path, help='re-evaluate an existing run directory without running Renode')
    parser.add_argument('--plan', choices=PLANS + ('all',), default='all',
                        help='offline and offline-close: the offline screen; fade: an ink TWEEN; cache: the session, lease and present scenarios; eviction: the asset eviction order; '
                             'stabilizer: frames under a stabilizer offset and the field-134 CONFIGURE. '
                             'Each is its own boot, since the board model stops soon after the first frame.')
    args = parser.parse_args()
    if args.evaluate and args.plan == 'all':
        raise SystemExit('--evaluate needs one --plan: a run directory holds one plan')
    codes = [run_plan(args, which) for which in (PLANS if args.plan == 'all' else (args.plan,))]
    return 1 if any(codes) else 0


def run_plan(args, which):
    print(f'== plan {which}')
    if args.evaluate:
        output = args.evaluate.resolve()
        meta = json.loads((output / 'runner.json').read_text())
    else:
        image = args.image.read_bytes()
        body = main_body(image)
        symbols, base = cfw_symbols(body)
        plan = build_plan(symbols, RIGHT_LENS, context_layout(), which)
        output = (args.runs / time.strftime(f'{which}-%Y%m%d-%H%M%S')).resolve()
        if not outside_git(output.parent):
            raise SystemExit('--runs must be outside every git repository (the run copies firmware)')
        stage(output, args.blackwall, body, plan)
        meta = dict(image_sha256=sha256(image), blob_base=base)
        (output / 'runner.json').write_text(json.dumps(meta, indent=1))
        print(f'run directory {output}')
        started = time.time()
        code = run_renode(output, timeout=1200)
        print(f'renode exit {code} after {time.time() - started:.0f} s')

    result_path = output / 'exports/cache-result.json'
    if not result_path.exists():
        log = (output / 'renode.log').read_text(errors='replace')
        errors = [line for line in log.splitlines() if 'ERROR' in line][-5:]
        print('FAIL harness: no cache-result.json; ' + (' | '.join(errors) or 'see renode.log'))
        return 1
    boot_path = output / 'exports/family-boot.json'
    if boot_path.exists():
        boot = json.loads(boot_path.read_text())
        print(f"boot: stock frame {boot.get('frame')} serial {boot.get('frame_serial')}, {boot.get('nonzero')} lit pixels, "
              f"{boot.get('instructions')} instructions")
    report = json.loads(result_path.read_text())
    for step in report['results']:
        borrowed = ', '.join(f"{p.get('task') or '?'} after {p.get('borrow_wait_ms')} ms -> status {p.get('status', p.get('error'))}"
                             for p in step.get('packets', []))
        ctx = step.get('context', {})
        print(f"  {step['name']}: os tick {step['start_os_tick']}->{step['end_os_tick']}, wall {step['wall_seconds']} s, "
              f"ctx epoch {ctx.get('epoch')} lease {ctx.get('lease_deadline')} lost {ctx.get('cache_lost')}"
              + (f'; {borrowed}' if borrowed else '')
              + (f"; peer uart tx {len(step.get('uart_tx', []))} acked {sum(a['accepted'] for a in step.get('peer_acks', []))}"
                 if step.get('uart_tx') else ''))
    used = report['results'][-1]['end_os_tick'] - report['results'][0]['start_os_tick']
    print(f'  virtual time used after the first frame: {used} ms of about {FIRST_FRAME_BUDGET_MS} ms before the board model stops')
    if report.get('aborted'):
        print(f"  machine stopped during {report['aborted']['step']}: {report['aborted']}")
    ev = Evidence(report, output)
    tasks = {}
    for step in report['results']:
        for row in step['rows']:
            tasks.setdefault(row['tag'], set()).add(row.get('task') or hex(row['tcb']))
    print('  tasks: ' + '; '.join(f"{name} on {', '.join(sorted(tasks[tag]))}" for tag, name, *_ in WATCHES + STAB_WATCHES + OFFLINE_WATCHES
                                  if tag in tasks and tag not in (TAG_SEND, TAG_BRIDGE)))
    failed = 0
    for name, outcome, detail in evaluate(ev, which):
        print(f'{"PASS" if outcome == "VERIFIED" else "FAIL"} [{outcome}] {name}: {detail}')
        failed += outcome != 'VERIFIED'
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
