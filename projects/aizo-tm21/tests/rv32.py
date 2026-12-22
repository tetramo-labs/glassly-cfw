"""Exercise the linked FE02 code with the radio, clock, ADC and touch registers stubbed."""
from binascii import crc_hqx
from pathlib import Path
import re
import subprocess

from elftools.elf.elffile import ELFFile
from unicorn import (Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE,
                     UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE)
from unicorn.riscv_const import (UC_RISCV_REG_A0 as A0, UC_RISCV_REG_RA as RA,
                                 UC_RISCV_REG_PC as PC, UC_RISCV_REG_SP as SP,
                                 UC_RISCV_REG_TP as TP)

BUILD = Path(__file__).resolve().parents[1] / 'build'
config = (BUILD / 'app/project/ble_peripheral/config.h').read_text()
version = re.search(r'(?m)^#define\s+SW_VERSION\s+"V(\d+\.\d+\.\d+)"', config)
assert version, 'Cannot determine SDK revision for wake regression tests'
revision = tuple(map(int, version[1].split('.')))
sleep_stop = revision >= (1, 2, 3)
STOP, STACK = 0x17f00, 0x10c00
cpu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
for base, size in [(0, 0x1000), (0x10000, 0x10000), (0x80000, 0x10000), (0x10000000, 0x40000)]:
    cpu.mem_map(base, size)
image = (BUILD / 'tm21-dev.bin').read_bytes()
with (BUILD / 'tm21.elf').open('rb') as f:
    elf = ELFFile(f)
    # Load the application bytes that went to the packer. The linker gives
    # the RAM-resident code a flash load address and a distinct runtime address.
    for segment in elf.iter_segments():
        if segment['p_type'] != 'PT_LOAD' or segment['p_paddr'] < 0x10000000:
            continue
        offset = segment['p_paddr'] - 0x10000000
        data = image[offset:offset + segment['p_filesz']]
        assert data == segment.data(), 'ELF and application binary do not match'
        cpu.mem_write(segment['p_vaddr'], data)
    symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}

for name in ('event', 'read_attr', 'write_attr', 'ring_decode', 'ring_apply', 'reply',
             'ring_pop', 'ring_pads', 'touch_key_range_isr', 'ring_indicator', 'ble_user_service_proc', 'ble_user_service_pending'):
    assert 0x10c00 <= symbols[name] < symbols['__heap_start'], name
# Use unallocated SRAM and keep the ATT buffer deliberately unaligned.
BUF = symbols['__bss_end'] | 1
assert BUF + 96 <= STOP < symbols['__sram_vma'] + symbols['__sram_ram_size']

# AB202x PICCONCLR clears bits in PICCON. Model the global interrupt bit so
# a masked SDK call or an early return without restoring the mask fails here.
PICCONCLR, PICCON = 0x530, 0x540
cpu.mem_write(PICCON, bytes([1, 0, 0, 0]))


def interrupt_clear(machine, access, address, size, value, user):
    assert value == 1 and machine.mem_read(PICCON, 1)[0] == 1
    machine.mem_write(PICCON, bytes(4))


def flash_read(machine, access, address, size, value, user):
    raise AssertionError(f'FE02 data fetch from flash at {address:#x}')


cpu.hook_add(UC_HOOK_MEM_WRITE, interrupt_clear, begin=PICCONCLR, end=PICCONCLR)
cpu.hook_add(UC_HOOK_MEM_READ, flash_read, begin=0x10000000, end=0x1003ffff)
now = 0
busy = False
notifications = []


def notify(conn, attr, data, size, kick):
    assert kick == 1
    assert (conn, attr) == (42, 11) and data % 4 == 0 and 10 <= size <= 20
    frame = bytes(cpu.mem_read(data, size))
    assert frame[:4] == bytes([0, size - 6, 0x21, 0x40])
    assert frame[-2:] == crc_hqx(frame[6:-2], 0xffff).to_bytes(2, 'big')
    if busy:
        return 1
    notifications.append(frame[6:-2])
    return 0


hooks = {}


def stub(name, argc, function):
    if name in hooks:
        cpu.hook_del(hooks[name])

    def invoke(machine, address, size, user):
        assert machine.mem_read(PICCON, 1)[0] == 1, name
        args = [machine.reg_read(A0 + i) for i in range(argc)]
        result = function(*args)
        machine.reg_write(A0, result or 0)
    addr = symbols[name]
    cpu.mem_write(addr, b'\x67\x80\x00\x00')  # ret
    hooks[name] = cpu.hook_add(UC_HOOK_CODE, invoke, begin=addr, end=addr)


stub('tick_get', 0, lambda: now)
stub('bsp_get_vbat_level', 1, lambda mode: 3852 if mode else 63)
stub('ring_charging', 0, lambda: 1)
power = bytearray(range(9))
stub('ring_charge_snapshot', 1, lambda dst: cpu.mem_write(dst, bytes(power)))
# Model the SDK's reset helper, which clears RC2M but leaves interrupt
# enables behind. Keep unrelated bits set to catch whole-register clears.
INPCON, TKCON1, RTC0 = 0xb00, 0xb0c, 0xb80
TOUCH_IRQ, TOUCH_GATES = 0x21e1, 0xc02000
RC2M = 1 << 19
def touch_reset():
    set32(RTC0, (raw32(RTC0) | 16) & ~RC2M)


stub('touch_key_sw_reset', 0, touch_reset)
WK, RESET_CTRL = 0xb84, 0xbb0
def raw32(addr):
    return int.from_bytes(cpu.mem_read(addr, 4), 'little')


def set32(addr, value):
    cpu.mem_write(addr, value.to_bytes(4, 'little'))


set32(RTC0, RC2M | 0x1010)
set32(WK, 0x4010)
set32(RESET_CTRL, 0x5740)
fail_init = False


def check_touch_config(reg, cfg, first, clock, div):
    assert raw32(RESET_CTRL) == 0x574a
    set32(WK, (raw32(WK) & ~0x10) | 0x100)
    set32(0xb08, 0x40001)
    set32(INPCON, TOUCH_IRQ | 0x400)
    set32(TKCON1, TOUCH_GATES | 0x200)
    set32(RTC0, (raw32(RTC0) & ~0x3000) | 0x2000 | RC2M)
    if fail_init:
        return 1
    keys = [int.from_bytes(cpu.mem_read(cfg + 4*i, 4), 'little') for i in range(4)]
    assert keys[2:] == [0, 0] and first == 1 and div == 0
    # Use the two actual 1.1.4 resting measurements to check the matched periods.
    hw = int.from_bytes(cpu.mem_read(cfg + 20, 4), 'little')
    press, release = hw & 4095, (hw >> 16) & 4095
    assert 46 < release < press <= 255
    for ptr, raw, cycles in zip(keys, (2586, 2540), (838, 595)):
        period = int.from_bytes(cpu.mem_read(ptr, 2), 'little')
        assert 0 < period <= 1023
        assert abs((period + 1) * raw / cycles - 2540) < 2
    return 0


stub('touch_key_init', 5, check_touch_config)
stub('ble_notify_for_handle_kick', 5, notify)


def call(name, *args):
    cpu.reg_write(RA, STOP)
    cpu.reg_write(SP, STACK)
    cpu.reg_write(TP, 0x84800)
    for i, arg in enumerate(args):
        cpu.reg_write(A0 + i, arg)
    cpu.emu_start(symbols[name], STOP, count=150000)
    assert cpu.reg_read(PC) == STOP and cpu.reg_read(SP) == STACK, name
    assert cpu.mem_read(PICCON, 1)[0] == 1, name
    return cpu.reg_read(A0)


def write(data, attr=9):
    cpu.mem_write(BUF, data)
    return call('write_attr', 42, attr, 0, 0, BUF, len(data))


def frame(body):
    return bytes([0, len(body) + 2, 0x81, 0x40, 0, 0]) + body + crc_hqx(body, 0xffff).to_bytes(2, 'big')


def pump(elapsed=0, mask=None):
    global now
    now = (now + elapsed) & 0xffffffff
    if mask is not None:
        call('touch_key_range_isr', 0, 1200 + (100 if mask & 1 else 0))
        call('touch_key_range_isr', 1, 2275 + (80 if mask & 2 else 0))
    call('ble_user_service_proc')


hello = bytes.fromhex(subprocess.check_output([BUILD / 'ios', '--live'], input='', text=True))
assert len(hello) == 76 and hello[6:9] == b'00\x01'
cpu.mem_write(BUF, bytes(7) + bytes([42, 0, 0, 0]))
call('event', 0xb3, BUF, 11)
def status():
    assert call('read_attr', 42, 14, 0, BUF, 20) == 12
    return bytes(cpu.mem_read(BUF, 12))


pump()
assert status()[:6] == bytes([1, 0, 0, 3, 15, 12])
assert write(hello) == 3
assert write(bytes([1, 0]), 12) == 0
assert write(frame(b'00\0' + hello[9:-2])) == 0x13
assert write(hello[:3] + b'\0' + hello[4:]) == 0x13
assert write(hello[:-1] + bytes([hello[-1] ^ 1])) == 0x13
assert not call('ble_user_service_pending')
now = 0xfffffff0
assert write(hello) == 0
assert call('ble_user_service_pending')
pump(79)
assert not notifications
busy = True
pump(1)
assert not notifications and call('ble_user_service_pending')
assert status()[1:3] == bytes([4, 1])
busy = False
pump()
assert notifications == [bytes.fromhex('707001')]
assert status()[1:3] == bytes([5, 0])
from indicator_bus import check_indicator
check_indicator(cpu, stub, raw32, set32, call, pump)
stub('ring_battery_ready', 1, lambda minimum: int(
    power[0] == 4 and int.from_bytes(power[1:3], 'big') >= minimum))
for group in range(0xf0, 0xf9):
    for selector in range(0x100):
        if group == 0xf1 and selector in (4, 10):
            continue
        assert write(frame(bytes([0x39, group, selector]))) == 0x13
for body in ('1650010102', '1650000102'):
    assert write(frame(bytes.fromhex(body))) == 0x13
assert not call('ble_user_service_pending')
for command in ('811800', '81040108', '816301', '3901', '8103'):
    assert write(frame(bytes.fromhex(command))) == 0
for _ in range(6):
    pump()
assert notifications[1:] == [bytes.fromhex('7901013f'), bytes.fromhex('82030108')]
assert write(frame(bytes.fromhex('39f104'))) == 0
pump()
assert notifications.pop() == bytes.fromhex('79f104') + bytes(power)
if sleep_stop:
    assert write(frame(bytes.fromhex('39f10a'))) == 0
    pump()
    report = notifications.pop()
    assert report[:4] == bytes.fromhex('79f10afb')
    assert int.from_bytes(report[6:10], 'big') == now
    assert report[10:] == bytes.fromhex('25e1')
else:
    assert write(frame(bytes.fromhex('39f10a'))) == 0x13
for i in range(20):
    call('touch_key_range_isr', 0, 1200 + (i % 3) - 1)
    call('touch_key_range_isr', 1, 2275)
    pump(10)
for pad in [1, 3, 2, 0, 2, 3, 1, 0]:
    pump(30, pad)
    pump(20, pad)
assert [b[-1] for b in notifications[3:] if b[:2] == b'\x81\x61'] == [4, 5]
# Reconstruct both stroke orders and a hold from 1.1.6 signal ranges.
# Sparse BLE snapshots are not a complete ISR recording. Model intermediate
# contacts at roughly 120 Hz and require exactly one event per traversal.
def contact(a, b, duration):
    for _ in range(duration // 8):
        call('touch_key_range_isr', 0, 1200 + a)
        call('touch_key_range_isr', 1, 2275 + b)
        pump(8)


before = len(notifications)
for dwell in (720, 64):
    for a, b in [(104, 9), (104, 68), (14, 81), (0, 0),
                 (7, 78), (92, 65), (101, 25), (0, 0)]:
        contact(a, b, dwell)
    contact(0, 0, 360)
contact(13, 83, 3000)
contact(0, 0, 400)
assert [body[-1] for body in notifications[before:]] == [4, 5, 4, 5, 3, 6]
del notifications[before:]
if revision >= (1, 2, 9):
    assert call('ble_user_service_pending')
    power[:] = bytes.fromhex('040f3c036600010101')
    cpu.mem_write(symbols['__riscv_save_4'], bytes.fromhex('67800200'))
    cpu.mem_write(symbols['__riscv_restore_4'], bytes.fromhex('67800000'))
    def restore_caller(machine, address, size, user):
        machine.reg_write(RA, STOP)
    restore = symbols['__riscv_restore_4']
    cpu.hook_add(UC_HOOK_CODE, restore_caller, begin=restore, end=restore)
    dc = 0
    stub('charge_detect_dc', 0, lambda: dc)

    def permission(conn=42):
        result = call('fota_write_callback', conn, 3, 0, 0, BUF, 1)
        assert result in (0, 3)
        return result == 0

    assert not permission()
    dc = 2
    assert permission()
    dc = 0
    for pad_a, pad_b, duration, elapsed, allowed in (
            (100, 0, 3400, 0, False), (100, 80, 2800, 0, False),
            (100, 80, 3200, 15000, False), (100, 80, 3200, 0, True)):
        contact(pad_a, pad_b, duration)
        contact(0, 0, 240)
        assert not permission()
        assert write(frame(bytes.fromhex('816300'))) == 0
        pump()
        assert not permission()
        pump(251 + elapsed)
        assert not permission(41)
        power[1:3] = (3849).to_bytes(2, 'big')
        assert not permission()
        power[1:3] = (3900).to_bytes(2, 'big')
        assert permission() == allowed
        assert not permission()
        for command in ('816301', '8103'):
            assert write(frame(bytes.fromhex(command))) == 0
            pump()
        pump()
        contact(0, 0, 400)
    del notifications[before:]
    print('Battery bench passed hold, teardown, timeout, connection and single-use checks')
# Saturating the input queue must refuse the next command. Restarting the
# session on the same connection must discard both pending commands and TX.
busy = True
power = frame(bytes.fromhex('3901'))
assert write(power) == 0
pump()
for _ in range(8):
    assert write(power) == 0
assert write(power) == 0x11
assert write(hello) == 0
busy = False
pump(79)
assert len(notifications) == 5
pump(1)
for _ in range(10):
    pump()
assert notifications[5:] == [bytes.fromhex('707001')]
assert call('ble_user_service_pending')
pump(250)
assert not call('ble_user_service_pending')
assert raw32(WK) == 0x4010 and raw32(RESET_CTRL) == 0x5740
def check_stopped(clock):
    if sleep_stop:
        assert raw32(INPCON) == 0x400
        assert raw32(TKCON1) == 0x200
        assert raw32(RTC0) == clock


check_stopped(RC2M | 0x1010)
set32(RTC0, 0x90)  # RC2M initially off, unrelated bit 7 set
# Exercise normal end, failed init and disconnect, preserving unrelated
# watchdog bits even if the platform changed them during the session.
fail_init = True
call('ring_touch_start')
check_stopped(0x90)
assert raw32(0xb08) == 0 and raw32(RESET_CTRL) == 0x574a
pump(250)
assert raw32(WK) == 0x4010 and raw32(RESET_CTRL) == 0x5740
call('ring_touch_stop')
fail_init = False
def start_stream():
    for command in ('81040108', '816301', '8103'):
        assert write(frame(bytes.fromhex(command))) == 0
        pump()
    pump()
    assert raw32(WK) == 0x4100 and raw32(RESET_CTRL) == 0x574a


def verify_shutdown(reset_value):
    check_stopped(0x90)
    assert raw32(0xb08) == 0 and raw32(RESET_CTRL) == reset_value | 10
    assert call('ble_user_service_pending')
    # 1.1.6 reported eight extra samples with no active controller.
    for _ in range(8):
        call('touch_key_range_isr', 0, 958)
    assert call('ring_pads') == 0
    call('ring_touch_start')
    pump(249)
    assert raw32(RESET_CTRL) == reset_value | 10
    pump(1)
    assert raw32(WK) == 0x4010 and raw32(RESET_CTRL) == reset_value
    assert not call('ble_user_service_pending')


# bsp_periph_init calls bsp_touch_key_init on each SDK sleep exit.
# Test both an immediate stop and continued scanning after that callback.
for restart in ((False, True) if revision >= (1, 2, 2) else ()):
    start_stream()
    call('bsp_touch_key_init')
    if restart:
        pump(1000)
        call('bsp_touch_key_init')
        pump(1000)
    assert write(frame(bytes.fromhex('816300'))) == 0
    pump()
    verify_shutdown(0x5740)
    print('Idle wake followed by', 'restart' if restart else 'immediate stop', 'restored WK0')

for command in ('816300', '81040008'):
    start_stream()
    assert write(frame(bytes.fromhex(command))) == 0
    pump()
    verify_shutdown(0x5740)
start_stream()
now = 0xffffff80
assert write(bytes([0, 0]), 12) == 0
pump()
verify_shutdown(0x5740)
assert write(bytes([1, 0]), 12) == 0
assert write(hello) == 0
pump(80)
start_stream()
set32(RESET_CTRL, 0x578a)
call('event', 0xb4, 0, 0)
pump()
verify_shutdown(0x5780)
print('Linked RV32 FE02 passed rejection, open, rollover, retry, setup, power, swipes, queue reset and touch teardown')
