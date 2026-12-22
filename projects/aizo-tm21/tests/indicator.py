"""Fixed 1.2.7–1.3.1 diagnostics. The ring enforces order and limits across links."""
import asyncio
import struct
import time

PINS = {"PA4": 4, "PA5": 5, "PB1": 17, "PB2": 18, "PB5": 21, "PB6": 22, "PB7": 23, "PB8": 24}
PULSE_PINS = ("PA4", "PA5")
LOAD_PINS = {"PA2": (2, 47), "PB4": (20, 25)}


async def indicator_test(request, operation, boot):
    async def read(group, selector):
        packet = await request(bytes([0x39, group, selector]), 12)
        return packet[9:-2]

    if isinstance(operation, str) and operation in ("check", "off", "pulse", "blink", "slot0"):
        from light import light_test
        return await light_test(read, operation, boot)

    load = operation in ('trace', 'lift') or (isinstance(operation, list) and operation and operation[0] in LOAD_PINS)
    source = None

    async def sample():
        return struct.unpack(">BHHHBB", await read(0xf1, 4))

    async def power():
        nonlocal source
        flags, mv, _, age, driver, valid = await sample()
        minimum = 3800 if load and flags == 4 else 3650 if flags == 0x1d else None
        if minimum is None or not minimum <= mv < 4000 or age > 1500 or driver != 1 or valid != 1:
            raise RuntimeError(f"Invalid dock or battery power, got flags {flags:02x}, {mv} mV, age {age} ms")

        if source is not None and source != flags:
            raise RuntimeError("Power source changed during test")
        source = flags

    async def measure(group, selector):
        await power()
        result = await read(group, selector)
        if result[0]:
            raise RuntimeError(f"Probe {group:02x}/{selector} returned status {result[0]}, data {result.hex()}")
        return result[1:]

    async def idle_ports():
        levels = 0
        for port in (0, 1):
            data = await read(0xf1, port)
            normal = await read(0xf1, 2 + port)
            pulls = await read(0xf1, 5 + port)
            if data[0] or any(normal) or any(pulls[:5]):
                raise RuntimeError("Charging or pulls active")
            levels |= int.from_bytes(data[1:3], 'big') << (16 * port)
        return levels

    status = await read(0xf1, 10)
    if status[0] & 7 or int.from_bytes(status[1:3], 'big') != boot:
        raise RuntimeError("Touch is busy or the boot tag changed")
    if operation == 'lift':
        flags, mv, die, age, _, valid = await sample()
        if not (flags in (0x17, 0x1d, 0x0d) and valid == 1 and age <= 1500
                and 3800 <= mv < 4000 and 834 <= die <= 902):
            raise RuntimeError("Start the lift test on a powered dock with a fresh battery sample")
        print("Lift the ring and watch for two pulses, a pause and three pulses.", flush=True)
        stable = 0
        for _ in range(360):
            await asyncio.sleep(1)
            flags, mv, die, age, driver, valid = await sample()
            ready = (flags == 4 and valid == driver == 1 and age <= 1500
                     and 3800 <= mv < 4000 and 834 <= die <= 902)
            stable = stable + 1 if ready else 0
            if stable == 3:
                break
        else:
            raise RuntimeError("Timed out waiting for stable battery power")
        source = 4

    async def run_load(names, trace):
        if any(name not in LOAD_PINS for name in names):
            raise RuntimeError("Cannot mix F6 and F7 inputs")
        qualified = set(LOAD_PINS)
        for index, name in enumerate(names):
            if operation == 'lift' and not trace and index == 2:
                await asyncio.sleep(2)
            pin, nominal = LOAD_PINS[name]
            initial = await idle_ports()
            if initial & (1 << pin):
                raise RuntimeError(f"{name} already high")
            selector = 0 if trace else list(LOAD_PINS).index(name) + 1
            data = await measure(0xf7, selector)
            count, actual, idle, early, late = struct.unpack(">BBHHH", data)
            if actual != pin or (count != index if trace else not 1 <= count <= 6):
                raise RuntimeError(f"Unexpected load reply {data.hex()}")
            print(f"{time.strftime('%T')} {name} {'step' if trace else 'pulse'} {count}, "
                  f"idle {idle}, early {early}, late {late}", flush=True)
            if not trace:
                await asyncio.sleep(1.1)
            if await idle_ports() != initial:
                raise RuntimeError(f"Ports did not return to idle after {name}")
            if idle > 3 or abs(early - nominal) > 8 or abs(late - early) > 5:
                if not trace:
                    raise RuntimeError(f"Unexpected {name} voltage during pulse")
                qualified.discard(name)
            if not trace:
                await asyncio.sleep(0.6)
        if trace:
            print("Qualified for pulse:", *(name for name in LOAD_PINS if name in qualified), flush=True)
        return qualified

    if operation == 'lift':
        qualified = await run_load(list(LOAD_PINS) * 2, True)
        if qualified != set(LOAD_PINS):
            raise RuntimeError('Both inputs must qualify before the lift sequence')
        await run_load(['PA2', 'PA2', 'PB4', 'PB4', 'PB4'], False)
    elif load:
        trace = operation == 'trace'
        await run_load(list(LOAD_PINS) * 2 if trace else operation, trace)
    elif operation == 'voltage':
        for index, pin in enumerate((2, 16, 20, 5)):
            step, actual, idle, weak, strong = struct.unpack(">BBHHH", await measure(0xf5, 0))
            if actual != pin or step >= 12 or step % 4 != index:
                raise RuntimeError(f"Unexpected voltage step {step} on pin {actual}")
            print(f"Step {step} pin {pin} idle {idle}, 200k {weak}, 10k {strong}", flush=True)
    elif operation == 'survey':
        qualified = set(PULSE_PINS)
        for step, name in enumerate(list(PINS) * 2):
            if name == 'PB1':
                if (await read(0xf1, 8))[4] or (await idle_ports()) & (1 << 19):
                    raise RuntimeError("Shared PB1/PB3 pad is busy")
            await power()
            result = await read(0xf6, 0)
            if result[0] not in (0, 4, 5, 6) or result[1:3] != bytes([step, PINS[name]]):
                raise RuntimeError(f"Unexpected survey result {result.hex()}")
            traces = result[4:8]
            if result[0] or result[3] or traces != bytes.fromhex("7f7f0000"):
                qualified.discard(name)
            print(f"Pass {1 + step // len(PINS)} {name} status {result[0]}, traces {traces.hex(' ')}", flush=True)
        print("Qualified for pulse:", *(name for name in PULSE_PINS if name in qualified), flush=True)
    else:
        if any(name not in PULSE_PINS for name in operation):
            raise RuntimeError("Only PA4 and PA5 have independent pins on the AB2026B3")
        for name in operation:
            idle = await idle_ports()
            selector = list(PINS).index(name) + 1
            result = await measure(0xf6, selector)
            count, pin, route, rise, a, b = struct.unpack(">BBBBHH", result)
            if pin != PINS[name] or route or rise != 127 or not 1 <= count <= 6:
                raise RuntimeError(f"Unexpected pulse reply {result.hex()}")
            print(f"{time.strftime('%T')} {name} pulse {count}, levels {a:04x} {b:04x}", flush=True)
            await asyncio.sleep(1.1)
            if await idle_ports() != idle:
                raise RuntimeError(f"Ports did not return to idle after {name}")
            changed = (a | b << 16) ^ idle
            if changed != 1 << pin or idle & (1 << pin):
                raise RuntimeError(f"Unexpected port changes during {name}: {changed:08x}")
            await asyncio.sleep(0.6)
    await power()
