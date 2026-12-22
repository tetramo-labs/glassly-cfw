from collections import deque

from unicorn import UC_HOOK_MEM_WRITE


def check_indicator(cpu, stub, raw32, set32, call, pump):
    ram = bytes(cpu.mem_read(0x10000, 0x10000))
    ports = bytes(cpu.mem_read(0x700, 0x100))
    sample, weak, strong = 0x708, 0x72c, 0x734
    clock, data = 0x40, 0x80
    both = clock | data
    expected = deque()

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

    def read(reg, payload):
        expected.extend([(data, 0), (both, 0)])
        for stage, value in enumerate((0x66, reg, 0x67)):
            if stage == 2:
                expected.extend([(clock, 0), (0, 0), (data, 0), (both, 0)])
            for i in range(7, -1, -1):
                bit(0 if value & (1 << i) else data)
            bit(0, data)
        for index, byte in enumerate(payload):
            for i in range(7, -1, -1):
                bit(0, 0 if byte & (1 << i) else data)
            bit(0 if index == len(payload) - 1 else data)
        stop()

    cpu.mem_write(0x700, bytes(0x100))
    for address in (sample, 0x70c, 0x710, 0x714, 0x718):
        set32(address, 0xffff)
    for address in (weak, strong):
        set32(address, 2)
    handler = cpu.hook_add(UC_HOOK_MEM_WRITE, guard, begin=0x700, end=0x7ff)
    stub('delay_us', 1, delay)

    def pins():
        expected.extend([(0, 0), (0, 0)])

    def stop():
        expected.extend([(both, 0), (data, 0), (0, 0)])

    def put(hex_bytes, nack=False):
        expected.extend([(data, 0), (both, 0)])
        packet = b'\x66' + bytes.fromhex(hex_bytes)
        for index, value in enumerate(packet):
            for i in range(7, -1, -1):
                bit(0 if value & (1 << i) else data)
            bit(0, 0 if nack and index == len(packet)-1 else data)
        stop()

    def ids(revision=0x30):
        pins()
        read(0, b'\x25')
        read(1, bytes([revision]))

    def match(config):
        for offset in (0, 8, 16):
            read(0x40 + offset, config[offset:offset + 8])

    def shutdown():
        put('7ba5')
        put('7b00')

    def start(red):
        match(bytes(24))
        for item in ('7b00', '7ba5', '567c', '4d00c8', '5220'):
            put(item)
        if red:
            setup = ('460f', '460f', '4410', '47b0', '4400550fb5', '4480')
        else:
            setup = ('420f', '4a00', '4010', '43b0', '4000150fb5', '4080')
        for item in setup:
            put(item)
        match(red_config if red else green_config)
        put('7b5a')

    def update(color, elapsed=0):
        pump(elapsed)
        call('ring_indicator', color)
        assert not expected and raw32(weak) == raw32(strong) == 2

    red_config = bytes.fromhex('00000000 80550fb5 00000000 0000c800 00002000 00007c00')
    green_config = bytes.fromhex('80150fb5 00000000') + red_config[8:]
    updating = False
    stub('charge_detect_dc', 0, lambda: 2)
    stub('ble_fota_is_start', 0, lambda: int(updating))
    ids(0x10)
    update(0)
    update(0, 249)
    ids()
    read(0x40, red_config[:8])
    match(red_config)
    shutdown()
    update(0, 1)
    update(0, 100)
    ids()
    start(True)
    update(1, 100)
    update(1, 699)
    ids()
    shutdown()
    update(1, 1)
    update(1, 699)
    ids()
    start(True)
    update(1, 1)
    ids()
    shutdown()
    start(False)
    update(2, 100)
    update(2, 60000)
    ids()
    shutdown()
    update(0, 100)
    ids()
    start(False)
    update(2, 100)
    updating = True
    ids()
    shutdown()
    update(2, 100)
    update(2, 100)
    updating = False
    ids()
    match(bytes(24))
    put('7b00', nack=True)
    ids()
    shutdown()
    update(1, 100)
    update(1, 3000)
    update(0, 100)
    ids()
    start(True)
    update(1, 100)
    ids()
    shutdown()
    update(0, 100)
    cpu.hook_del(handler)
    cpu.mem_write(0x10000, ram)
    cpu.mem_write(0x700, ports)
    print('Indicator passed ID guard, warm boot, blink, green, unplug, OTA and NACK')
