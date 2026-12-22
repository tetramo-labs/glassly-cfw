"""Check the address-only waveform of the linked bench firmware in tests/rv32.py."""
from unicorn import UC_HOOK_MEM_WRITE


def check_optical(cpu, stub, raw32, set32, write, frame, pump, notifications, power):
    # Snapshot the open, touch-disabled session. Each case starts from the
    # same RAM image to exercise the once-per-boot latch independently.
    ram = bytes(cpu.mem_read(0x10000, 0x10000))
    ports = bytes(cpu.mem_read(0x700, 0x100))
    saved_power = bytes(power)
    sample, weak, strong = 0x708, 0x72c, 0x734
    command = frame(bytes.fromhex('39f233'))
    for invalid in ('39f232', '39f234', '39f23300', '39f2'):
        assert write(frame(bytes.fromhex(invalid))) == 0x13
    assert write(command[:-1] + bytes([command[-1] ^ 1])) == 0x13

    def guard(machine, access, addr, size, value, user):
        assert size == 4 and addr in (weak, strong), hex(addr)
        assert value & ~0xc0 == 2  # unrelated pin retained
        writes.append((addr, value))

    def delay(us):
        low = raw32(strong) & 0xc0
        assert us == (50 if raw32(weak) & 0xc0 else 10)
        trace.append(low)
        level = 0xc0 ^ low
        if len(trace) == 1 and fault == 'floating':
            level = 0
        if len(trace) == 6 and fault == 'stuck':
            level |= 0x80
        if len(trace) in (30, 62) and ack_clock == (0x40 if len(trace) == 30 else 0x80):
            assert low == 0
            level = ack_clock
        set32(sample, level)

    def waveform(clock):
        data = 0xc0 ^ clock
        states = [data, 0xc0]
        for bit in '01100110':
            low = 0 if bit == '1' else data
            states.extend((clock | low, low, clock | low))
        return states + [clock, 0, clock, 0xc0, data, 0]

    handler = cpu.hook_add(UC_HOOK_MEM_WRITE, guard, begin=0x700, end=0x7ff)
    stub('delay_us', 1, delay)
    for fault, ack_clock, expected in (
        ('off', 0, 1), ('stale', 0, 1), ('route', 0, 3), ('pull', 0, 3),
        ('output', 0, 3), ('low', 0, 3), ('floating', 0, 4), ('stuck', 0, 5),
        ('', 0, 6), ('', 0x40, 7), ('', 0x80, 8),
    ):
        cpu.mem_write(0x10000, ram)
        cpu.mem_write(0x700, bytes(0x100))
        power[0] = {'off': 4, 'stale': 1}.get(fault, 0x1d)
        for addr in (sample, 0x70c, 0x710, 0x714, 0x718):
            set32(addr, 0xffff)
        for addr in (weak, strong):
            set32(addr, 2)
        if fault == 'route':
            set32(0x7c4, 0x110000)
        if fault == 'pull':
            set32(0x720, 0x80)
        if fault == 'output':
            set32(0x70c, 0xffbf)
        if fault == 'low':
            set32(sample, 0x80)
        trace, writes = [], []
        for n in range(2):
            before = len(writes)
            assert write(command) == 0 and len(writes) == before
            pump()
            reply = notifications.pop()
            assert reply == bytes([0x79, 0xf2, 0x33, expected]), (fault, ack_clock, reply, trace)
            assert raw32(weak) == raw32(strong) == 2
            if n:
                assert len(writes) == before
        if expected <= 3:
            assert not trace and not writes
        elif expected == 4:
            assert trace == [0, 0] and len(writes) == 2
        elif expected == 5:
            assert trace[-3:] == [0xc0, 0x80, 0] and len(trace) == 9
        else:
            assert trace == [0, 0] + waveform(0x40) + ([] if expected == 7 else waveform(0x80))
    cpu.hook_del(handler)
    cpu.mem_write(0x10000, ram)
    cpu.mem_write(0x700, ports)
    power[:] = saved_power
    print('Linked bench test passed dock, pin guards, both clock orders, NACK, line fault, STOP and cached reply')


def check_reads(cpu, stub, raw32, set32, write, frame, pump, notifications, power, extended=False):
    """Model a sensor that ACKs only the expected pointer and read sequence."""
    from collections import deque
    saved_power = bytes(power)
    ram = bytes(cpu.mem_read(0x10000, 0x10000))
    ports = bytes(cpu.mem_read(0x700, 0x100))
    sample, weak, strong = 0x708, 0x72c, 0x734
    clock, data = 0x40, 0x80
    both = clock | data
    expected = deque()
    pages = [(0, 1), (3, 1), (7, 4), (16, 8), (24, 8), (32, 1)]
    if extended:
        pages += [(11, 5), (33, 8), (41, 8), (49, 8), (57, 2)]
        pages += [(address, 8) for address in range(64, 128, 8)]
    for invalid in ('39f3', f'39f3{len(pages):02x}', '39f30001', '39f3ff', '39f233'):
        assert write(frame(bytes.fromhex(invalid))) == 0x13

    def guard(machine, access, addr, size, value, user):
        assert size == 4 and addr in (weak, strong), hex(addr)
        assert value & ~both == 2
        assert expected, 'unexpected electrical activity'

    def delay(us):
        driven, slave = expected.popleft()
        assert us == (50 if raw32(weak) & both else 10)
        assert raw32(strong) & both == driven
        set32(sample, both & ~(driven | slave))

    def bit(low, slave=0):
        expected.extend([(clock | low, slave), (low, slave), (clock | low, 0)])

    def sensor(reg, payload, fault):
        expected.extend([(0, 0), (0, 0), (data, 0), (both, 0)])
        for stage, value in enumerate((0x66, reg, 0x67)):
            if stage == 2:
                expected.extend([(clock, 0), (0, 0), (data, 0), (both, 0)])
            for i in range(7, -1, -1):
                bit(0 if value & (1 << i) else data)
            bit(0, 0 if fault == stage else data)
            if fault == stage:
                return
        for index, byte in enumerate(payload):
            for i in range(7, -1, -1):
                if fault == 'stretch' and index == 1:
                    expected.extend([(clock, 0), (0, clock)])
                    return
                bit(0, 0 if byte & (1 << i) else data)
            bit(0 if index == len(payload)-1 else data)

    def query(page, error=0, fault=None, chip=0x25):
        reg, size = pages[page]
        payload = (bytes([chip]) + bytes.fromhex('a55a00ff18c780'))[:size]
        if not error or fault is not None:
            sensor(reg, payload, fault)
            expected.extend([(both, 0), (data, 0), (0, 0)])
        remaining = len(expected)
        assert write(frame(bytes([0x39, 0xf3, page]))) == 0
        assert len(expected) == remaining
        pump()
        response = notifications.pop()
        assert response == bytes([0x79, 0xf3, page, error]) + (bytes(8) if error else payload.ljust(8, b'\0')), response
        assert not expected and raw32(weak) == raw32(strong) == 2

    cpu.mem_write(0x700, bytes(0x100))
    for address in (sample, 0x70c, 0x710, 0x714, 0x718):
        set32(address, 0xffff)
    for address in (weak, strong):
        set32(address, 2)
    handler = cpu.hook_add(UC_HOOK_MEM_WRITE, guard, begin=0x700, end=0x7ff)
    stub('delay_us', 1, delay)
    power[:3] = bytes([1, 15, 0])
    query(0, 1)
    power[:3] = bytes([4, 14, 0])
    query(0, 1)
    power[:3] = bytes([4, 15, 0])
    set32(0x7c4, 0x11000000)
    query(0, 3)
    set32(0x7c4, 0)
    if extended:
        query(6, 6)
        query(0, chip=0x21)
        query(6, 6)
    for page in range(len(pages)):
        query(page)
    for stage in range(3):
        query(3, 6, stage)
    query(3, 5, 'stretch')
    query(0, 9)
    power[0] = 0x17
    if extended:
        query(6, 6)
    for i in range(60 if extended else 24):
        query(i % len(pages))
    query(0, 9)
    cpu.hook_del(handler)
    cpu.mem_write(0x10000, ram)
    cpu.mem_write(0x700, ports)
    power[:] = saved_power
    print('Sensor reads passed fixed addresses, repeated START, final NACK, STOP, power, errors and limits')
