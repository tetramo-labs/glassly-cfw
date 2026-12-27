"""Run the stock AudioAdapter::openRemoteAudioStream of 1.0.8.13 with and without the microphone gate patch."""

from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP

from check_arm_link import CURRENT, STOP, Link, apply_patches, build

OPEN_REMOTE_AUDIO_STREAM = 0x105516E4
REGISTRY, SERVICE, MONITOR, RECORDER = 0x20000100, 0x20001000, 0x20002000, 0x20003000
REMOTE_STREAM_OPEN = 0x195E2B18
FUNCTOR_VTABLE = 0x181D09A8
STUBS = (
    (0x10575C24, "registry"), (0x1054D13C, "service_name"), (0x1054D010, "lookup"),
    (0x1054CF74, "release_name"), (0x1054C758, "service_busy"), (0x10561452, "monitor_busy"),
    (0x104EC554, "log_enabled"), (0x105374C4, "log"), (0x1054F62C, "event"),
    (0x105505A4, "recorder_ready"), (0x105C33B8, "recorder"), (0x105C361C, "recorder_in_use"),
    (0x1054F7F0, "listener_prepare"), (0x1054EF04, "listener_attach"), (0x1054F15C, "listener_started"),
    (0x105C472C, "recorder_start"),
)
RESULTS = {"registry": REGISTRY, "lookup": SERVICE, "recorder_ready": 1, "recorder": RECORDER, "recorder_start": 1}


class Microphone(Link):
    def __init__(self, patched):
        super().__init__(CURRENT)
        if not patched:
            self.u.mem_write(build.BASE, apply_patches.stock_ap_from_cache(CURRENT))
        self.logs, self.calls = [], []
        self.u.mem_write(SERVICE + 0x1C, MONITOR.to_bytes(4, "little"))
        for address, name in STUBS:
            self.stub(address, name)
        self.stub(self.word(FUNCTOR_VTABLE + 0x10) & ~1, "functor_release")

    def service(self, u, address, size, name):
        if name == "log":
            message = bytes(u.mem_read(self.word(u.reg_read(UC_ARM_REG_SP)), 96)).split(b"\0")[0]
            self.logs.append(message.decode().split("] ", 1)[1])
        self.calls.append(name)
        u.reg_write(UC_ARM_REG_R0, RESULTS.get(name, 0))
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def open(self):
        self.run(OPEN_REMOTE_AUDIO_STREAM, STOP)
        return self.u.reg_read(UC_ARM_REG_R0) & 0xFF


def check_microphone():
    stock = Microphone(patched=False)
    assert stock.open() == 0
    assert stock.logs == ["AudioAdapter::openRemoteAudioStream rejected by current conflict"], stock.logs
    assert "recorder_start" not in stock.calls

    glassly = Microphone(patched=True)
    assert glassly.open() == 1
    assert glassly.logs == ["AudioAdapter::openRemoteAudioStream success"], glassly.logs
    assert glassly.calls.count("recorder_start") == 1
    assert glassly.u.mem_read(REMOTE_STREAM_OPEN, 1) == b"\1"
    print(f"Strix OS {CURRENT.version}: stock rejects the remote microphone stream, the patched gate starts the recorder")


if __name__ == "__main__":
    check_microphone()
