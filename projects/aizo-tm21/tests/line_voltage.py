"""Exercise the linked, fixed-channel ADC survey with simulated conversions."""
from unicorn import UC_HOOK_MEM_WRITE
from struct import pack


def check_voltage(cpu, stub, raw32, set32, write, frame, pump, notifications, power):
    saved = [(addr, bytes(cpu.mem_read(addr, n))) for addr, n in
             ((0x10000, 0x10000), (0x680, 0x180), (0x98c, 4))]
    original = bytes(power)
    request = frame(bytes.fromhex('39f500'))
    for bad in ('39f5', '39f501', '39f50000'):
        assert write(frame(bytes.fromhex(bad))) == 0x13

    def guard(machine, access, addr, size, value, user):
        assert size == 4
        if addr == 0x6c4:
            assert value == 1 << channel
            return
        assert addr - base in (16, 32, 40, 44)
        assert value & ~bit == (0xffff & ~bit if addr == base + 16 else 8)
        writes.append((addr - base, value & bit))

    def delay(us):
        delays.append(us)
        if us == 10 and fault == 'release':
            set32(base + 8, bit)
        if us != 8:
            return
        assert raw32(0x6c4) == 1 << channel and not raw32(base + 16) & bit
        if fault == 'timeout':
            return
        reading = 899 if raw32(base + 32) & bit else 357 if raw32(base + 40) & bit else 17
        if fault == 'invalid' and reading == 899:
            reading = 1024
        if fault == 'battery':
            set32(0x6b8, 1)
        set32(0x680 + 4 * channel, reading)
        set32(0x6c4, 0)

    hook = cpu.hook_add(UC_HOOK_MEM_WRITE, guard, begin=0x680, end=0x7ff)
    stub('delay_us', 1, delay)
    for fault, code in (('off', 1), ('charging', 1), ('low', 1), ('stale', 1),
                        ('route', 4), ('irq', 4), ('output', 4), ('high', 4),
                        ('pull', 5), ('disabled', 6), ('adc_irq', 6), ('busy', 6),
                        ('channel_irq', 6), ('active', 6), ('timeout', 7), ('invalid', 7),
                        ('battery', 7), ('release', 7), ('', 0)):
        cpu.mem_write(*saved[0])
        cpu.mem_write(0x680, bytes(0x180))
        power[:3] = bytes([{'off': 4, 'stale': 9, 'charging': 23}.get(fault, 29),
                           13 if fault == 'low' else 15, 0])
        for port in (0x700, 0x740):
            for offset in (12, 16, 20, 24):
                set32(port + offset, 0xffff)
            for offset in (32, 40, 44):
                set32(port + offset, 8)
        set32(0x6c0, 0x90000)
        set32(0x98c, 4 if fault == 'irq' else 0)
        if fault in (cases := {'route': (0x7c0, 1 << 16), 'output': (0x70c, 0xfffb),
                               'high': (0x708, 4), 'pull': (0x730, 4), 'disabled': (0x6c0, 0),
                               'adc_irq': (0x6c0, 0xb0000), 'busy': (0x6c4, 0x4000),
                               'channel_irq': (0x6e4, 1), 'active': (0x6c0, 0x90001)}):
            set32(*cases[fault])
        for step, (pin, channel) in enumerate([(2, 0), (16, 6), (20, 9), (5, 3)] * 3):
            base, bit = 0x700 + 64 * (pin // 16), 1 << (pin % 16)
            writes, delays = [], []
            assert write(request) == 0 and not writes
            pump()
            result = notifications.pop()
            assert result[:4] == bytes([0x79, 0xf5, 0, code]), (step, fault, result)
            if code in (0, 7):
                assert result[4:6] == bytes([step, pin])
                pulls = [] if fault == 'timeout' else [(40, bit), (40, 0), (32, bit), (32, 0)]
                assert writes == [(16, 0)] + pulls + [(44, bit), (44, 0), (16, bit)]
                assert delays.count(8) == (32 if fault == 'timeout' else 6)
                if not code:
                    assert result[6:] == pack('>HHH', 17, 357, 899)
            else:
                assert not writes and not delays
            if fault:
                break
        if code in (0, 7):
            writes.clear()
            assert write(request) == 0
            pump()
            assert notifications.pop()[3] == 3 and not writes
    cpu.hook_del(hook)
    for state in saved:
        cpu.mem_write(*state)
    power[:] = original
    print('ADC survey passed fixed channels, guards, restoration, timeout and three-pass limit')
