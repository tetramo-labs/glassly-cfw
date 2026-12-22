"""Guarded FE02 commands for the replacement's 1.3.x optical bench build."""
import asyncio
import struct
import time

CAPTURE = bytes.fromhex("00000000 80550fb5 00000000 0000c800 00002000 00007c00")


SLOT0 = bytes.fromhex("80150fb5 00000000") + CAPTURE[8:]


async def light_test(read, action, boot):
    async def command(selector):
        result = await read(0xf8, selector)
        print(time.strftime("%T"), f"F8 {selector}", result.hex(" "), flush=True)
        error, chip, revision, checked, stopped, active, count, fault, retries = result
        if error or fault or retries or not checked:
            raise RuntimeError(f"Optical operation failed, status {result.hex()}")
        if selector != 3 and (chip != 0x25 or revision not in (0x10, 0x30)):
            raise RuntimeError("Unexpected optical identity")
        return stopped, active, count

    async def page(index):
        result = await read(0xf3, index)
        if result[0]:
            raise RuntimeError(f"F3 page {index} failed, status {result[0]}")
        return result[1:]

    async def snapshot(label):
        clock = (await page(2))[:4]
        config = await page(11) + await page(12) + await page(13)
        print(time.strftime("%T"), label, "clock", clock.hex(), "config", config.hex(), flush=True)
        return config

    async def power():
        flags, mv, die, age, driver, valid = struct.unpack(">BHHHBB", await read(0xf1, 4))
        print(time.strftime("%T"), f"flags {flags:02x} cell {mv} mV driver {driver}", flush=True)
        if not (flags & 4 and valid == 1 and 3650 <= mv < 4000 and 834 <= die <= 902 and age <= 1500):
            raise RuntimeError("Invalid power reading")

    status = await read(0xf1, 10)
    if status[0] & 7 or int.from_bytes(status[1:3], "big") != boot:
        raise RuntimeError("Unexpected boot or touch active")
    await power()
    if await page(0) != bytes.fromhex("2500000000000000"):
        raise RuntimeError("Unexpected primary ID")
    config = await snapshot("initial")
    stopped, active, count = await command(0)
    if active or (not stopped and config != CAPTURE):
        raise RuntimeError("Unexpected initial optical state")
    if action == "check":
        return
    if action not in ("off", "pulse", "blink", "slot0"):
        raise ValueError(action)
    if not stopped:
        if await command(1) != (1, 0, count):
            raise RuntimeError("Stop failed")
        await asyncio.sleep(0.4)
        config = await snapshot("after stop")
    if config != bytes(24):
        raise RuntimeError("Configuration still present after stop")
    selector, expected = (4, SLOT0) if action == "slot0" else (2, CAPTURE)
    pulses = {"off": 0, "pulse": 1, "blink": 3, "slot0": 1}[action]
    for index in range(pulses):
        await asyncio.sleep(1.2)
        await power()
        count += 1
        if await command(selector) != (0, 1, count):
            raise RuntimeError("Pulse failed")
        if index + 1 < pulses:
            if not any(await page(2)):
                raise RuntimeError("Missing active clock")
        elif await snapshot("during pulse") != expected:
            raise RuntimeError("Active configuration mismatch")
        await asyncio.sleep(2)
        if await command(3) != (1, 0, count):
            raise RuntimeError("Timed stop failed")
        if index + 1 < pulses:
            if any(await page(2)):
                raise RuntimeError("Clock still active after timeout")
        elif await snapshot("after timeout") != bytes(24):
            raise RuntimeError("Configuration still present after timeout")
    await power()
