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
             'ring_pop', 'ring_pads', 'touch_key_range_isr', 'ring_pad_snapshot', 'ble_user_service_proc', 'ble_user_service_pending'):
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


def stub(name, argc, function):
    def invoke(machine, address, size, user):
        assert machine.mem_read(PICCON, 1)[0] == 1, name
        args = [machine.reg_read(A0 + i) for i in range(argc)]
        result = function(*args)
        machine.reg_write(A0, result or 0)
    addr = symbols[name]
    cpu.mem_write(addr, b'\x67\x80\x00\x00')  # ret
    cpu.hook_add(UC_HOOK_CODE, invoke, begin=addr, end=addr)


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
    cpu.emu_start(symbols[name], STOP, count=50000)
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
if revision == (1, 2, 6):
    from line_voltage import check_voltage
    check_voltage(cpu, stub, raw32, set32, write, frame, pump, notifications, power)
else:
    assert write(frame(bytes.fromhex('39f500'))) == 0x13
input_build = revision in ((1, 2, 4), (1, 2, 5))
if input_build:
    from input_probe import check_inputs
    check_inputs(cpu, stub, raw32, set32, write, frame, pump, notifications, power,
                 call, revision == (1, 2, 5))
else:
    assert write(frame(bytes.fromhex('39f400'))) == 0x13
optical_build = 'ring_probe_reply' in symbols
if optical_build:
    from optical import check_optical
    check_optical(cpu, stub, raw32, set32, write, frame, pump, notifications, power)
else:
    assert write(frame(bytes.fromhex('39f233'))) == 0x13
sensor_build = 'send_sensor_byte' in symbols
if sensor_build:
    from optical import check_reads
    check_reads(cpu, stub, raw32, set32, write, frame, pump, notifications, power,
                extended=any(name.startswith('windows.') for name in symbols))
else:
    assert write(frame(bytes.fromhex('39f300'))) == 0x13
for command in ('811800', '81040108', '816301', '3901', '8103'):
    assert write(frame(bytes.fromhex(command))) == 0
for _ in range(6):
    pump()
assert notifications[1:] == [bytes.fromhex('7901013f'), bytes.fromhex('82030108')]
if revision == (1, 2, 6):
    power[:3] = bytes([29, 15, 0])
    assert write(frame(bytes.fromhex('39f500'))) == 0
    pump()
    assert notifications.pop() == bytes.fromhex('79f50002') + bytes(8)
    power[:] = bytes(range(9))
if input_build:
    power[:3] = bytes([29, 15, 0])
    assert write(frame(bytes.fromhex('39f400'))) == 0
    pump()
    assert notifications.pop() == bytes.fromhex('79f40002') + bytes(8)
    power[:] = bytes(range(9))
if optical_build:
    assert write(frame(bytes.fromhex('39f233'))) == 0
    pump()
    assert notifications.pop() == bytes.fromhex('79f23302')  # touch busy
if sensor_build:
    assert write(frame(bytes.fromhex('39f300'))) == 0
    pump()
    assert notifications.pop() == bytes.fromhex('79f30002') + bytes(8)
# Exercise the real per-channel ISR and the diagnostics through the existing
# control/event characteristics. Use approximate off-dock peak strengths.
assert write(frame(bytes.fromhex('39f002'))) == 0x13
assert write(frame(bytes.fromhex('39f10b'))) == 0x13
if sleep_stop:
    assert write(frame(bytes.fromhex('39f10a'))) == 0
    pump()
    report = notifications.pop()
    assert report[:4] == bytes.fromhex('79f10afb')
    assert int.from_bytes(report[6:10], 'big') == now
    assert report[10:] == bytes.fromhex('25e1')
else:
    assert write(frame(bytes.fromhex('39f10a'))) == 0x13
cpu.mem_write(symbols['sys_cb'], (1 << 19).to_bytes(4, 'little'))
cpu.mem_write(0xb24, (2540).to_bytes(4, 'little'))
cpu.mem_write(0xb28, (128).to_bytes(4, 'little'))
assert write(frame(bytes.fromhex('39f109'))) == 0
pump()
assert notifications.pop()[3:] == bytes.fromhex('a10008000009ec0080')
for index in range(32):
    cpu.mem_write(0x700 + index * 4, (0x1200 + index).to_bytes(4, 'little'))
ports = cpu.mem_read(0x700, 128)
routes = bytes(range(32))
cpu.mem_write(0x7c0, routes)
for page in range(9):
    assert write(frame(bytes([0x39, 0xf1, page]))) == 0
    pump()
    report = notifications.pop()
    assert report[:3] == bytes([0x79, 0xf1, page])
    if page == 4:
        assert report[3:] == bytes(range(9))
    elif page >= 7:
        start = 16 * (page - 7)
        assert report[3:] == bytes([1]) + routes[start:start + 8]
    else:
        indices = [10,11,6,7] if page >= 5 else ([2,3,4,5] if page < 2 else [8,9,12,13])
        assert report[3:] == bytes([1]) + b''.join(
            (0x1200 + 16*(page in (1, 3, 6)) + i).to_bytes(2, 'big') for i in indices)
assert routes == cpu.mem_read(0x7c0, 32)
assert ports == cpu.mem_read(0x700, 128)
for i in range(20):
    call('touch_key_range_isr', 0, 1200 + (i % 3) - 1)
    call('touch_key_range_isr', 1, 2275)
    pump(10)
for ch, base, threshold in [(0, 1200, 20), (1, 2275, 20)]:
    assert write(frame(bytes([0x39, 0xf0, ch]))) == 0
    pump()
    report = notifications.pop()
    assert report[:6] == bytes([0x79,0xf0,ch,7,0,20]), report
    assert int.from_bytes(report[8:10], 'big') == base and report[10] == threshold
for pad in [1, 3, 2, 0, 2, 3, 1, 0]:
    pump(30, pad)
    pump(20, pad)
assert [b[-1] for b in notifications[3:] if b[:2] == b'\x81\x61'] == [4, 5]
for _ in range(2):
    assert write(frame(bytes.fromhex('39f000'))) == 0
    pump()
    assert notifications.pop()[-1] == (100 if _ == 0 else 0)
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
    call('ring_pad_snapshot', 0, BUF)
    assert bytes(cpu.mem_read(BUF, 9)) == bytes(9)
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
