from dataclasses import dataclass
import importlib


MODES = ('install', 'restore', 'backup', 'restore-backup', 'test', 'identify')


class FlashError(Exception):
    pass


class Cancelled(FlashError):
    pass


@dataclass(frozen=True)
class Installed:
    """What a device runs: `id` is 'glassly-cfw', 'stock' or 'unknown'."""
    id: str
    version: str | None = None
    revision: int | None = None


@dataclass(frozen=True)
class Firmware:
    id: str
    version: str = ''
    revision: int | None = None
    note: str = ''
    sha256: str = ''


class Reporter:
    def log(self, text):
        raise NotImplementedError

    def status(self, text):
        raise NotImplementedError

    def progress(self, done, total):
        raise NotImplementedError

    def installed(self, installed):
        pass

    def cancelled(self):
        return False

    def check_cancel(self):
        if self.cancelled():
            raise Cancelled('Cancelled. Nothing was written to the device.')


@dataclass(frozen=True)
class Device:
    key: str
    name: str
    kind: str
    supported: str
    steps: tuple
    after_install: str
    after_restore: str
    module: str
    elevate: frozenset
    tested: str
    firmware: tuple = ()
    modes: tuple = ('install', 'restore', 'backup')
    after_backup: str = 'Nothing was written. Unplug the controller and switch it off and on.'
    asks_pairing_code: bool = False
    platforms: frozenset = frozenset({'darwin', 'linux', 'win32'})
    after_test: str = ''
    after_identify: str = 'Nothing was written.'

    def run(self, mode, output, reporter, **extra):
        extra = {key: value for key, value in extra.items() if value is not None}
        return importlib.import_module(self.module).run(mode, output, reporter, **extra)
