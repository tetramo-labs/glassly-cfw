"""Check register access and timing of the linked TM21 dock-only survey."""
from unicorn import UC_HOOK_MEM_WRITE


def check_inputs(cpu, stub, raw32, set32, write, frame, pump, notifications, power, call, pulse):
    ram = bytes(cpu.mem_read(0x10000, 0x10000))
    ports = bytes(cpu.mem_read(0x700, 0x100))
    initial_power = bytes(power)
    pu, pd = (32, 36) if pulse else (40, 44)
    pins = [0, 1, 2, 16, 20] if pulse else [i for i in range(25) if i not in (3, 6, 7, 19)]
    request = frame(bytes.fromhex('39f400'))
    for bad in ('39f4', '39f406' if pulse else '39f401', '39f40000'):
        assert write(frame(bytes.fromhex(bad))) == 0x13
    assert write(request[:-1] + bytes([request[-1] ^ 1])) == 0x13

    def register_write(machine, access, address, size, value, user):
        assert size == 4 and address in (base + pu, base + pd)
        assert value & ~bit == 8  # unrelated pull retained
        writes.append((address - base, value & bit))

    def delay(us):
        assert (pulse and us == 100) or us == 1 << (len(delays) % 7)
        delays.append(us)
        up, down = (raw32(base + idx) & bit for idx in (pu, pd))
        assert not (up and down)
        level = bit if fault == 'stuck' or up else 0
        set32(base + 8, level)

    hook = cpu.hook_add(UC_HOOK_MEM_WRITE, register_write, begin=0x700, end=0x7ff)
    stub('delay_us', 1, delay)
    for fault, code in [('off', 1), ('stale', 1), ('low', 1), ('route', 4), ('irq', 4),
                        ('output', 4), ('pull', 5), ('high', 6), ('stuck', 7), ('', 0)]:
        cpu.mem_write(0x10000, ram)
        cpu.mem_write(0x700, bytes(0x100))
        power[:3] = bytes([{'off': 4, 'stale': 1}.get(fault, 29), 13 if fault == 'low' else 15, 0])
        for port in (0x700, 0x740):
            for index in (12, 16, 20, 24):
                set32(port + index, 0xffff)
            for index in (pu, pd):
                set32(port + index, 8)
        set32(0x98c, int(fault == 'irq'))
        if fault == 'route':
            set32(0x7c0, 0x11)
        if fault == 'pull':
            set32(0x730, 1)
        if fault == 'output':
            set32(0x70c, 0xfffe)
        if fault == 'high':
            set32(0x708, 1)
        for step, pin in enumerate([0] if fault else 2 * pins):
            base, bit = 0x700 + 64 * (pin // 16), 1 << (pin % 16)
            writes, delays = [], []
            assert write(request) == 0 and not writes
            pump()
            result = notifications.pop()
            assert result[:4] == bytes([0x79, 0xf4, 0, code]), (step, fault, result)
            if code in (0, 7):
                assert result[4:6] == bytes([step, pin])
                assert writes == [(pu, bit), (pu, 0), (pd, bit), (pd, 0)]
                assert len(delays) == 28
                assert result[7:11] == (b'\x7f'*4 if fault else b'\x7f\0\0\0')
            else:
                assert not writes and not delays
        if code in (0, 7):
            writes.clear()
            assert write(request) == 0
            pump()
            assert notifications.pop()[3] == 3 and not writes
    if pulse:
        base, bit = 0x700, 1

        def command(status):
            writes.clear()
            delays.clear()
            assert write(frame(bytes.fromhex('39f401'))) == 0
            pump()
            assert notifications.pop()[:4] == bytes([0x79, 0xf4, 1, status])
            if status:
                assert not writes
            else:
                assert writes == [(pu, bit)] and call('ble_user_service_pending')

        power[0] = 23
        command(9)
        power[0] = 29
        for i in range(10):
            command(0)
            if i == 0:
                pump(239)
                assert raw32(base + pu) == 9
                pump(1)
            elif i == 1:
                power[0] = 4
                pump(1)
                power[0] = 29
            elif i == 9:
                call('event', 0xb4, 0, 0)
                pump()
            else:
                pump(240)
            assert writes == [(pu, bit), (pu, 0), (pd, bit), (pd, 0)]
            assert raw32(base + pu) == raw32(base + pd) == 8
            if i == 9:
                break
            command(9)
            pump(600)
        print('Indicator pulse passed timeout, charging lockout, cooldown, dock loss and disconnect')
    cpu.hook_del(hook)
    cpu.mem_write(0x10000, ram)
    cpu.mem_write(0x700, ports)
    set32(0x98c, 0)
    power[:] = initial_power
    print('Input probe passed power, route, interrupt, pull, release, exclusions and two-pass limit')
