import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from glassly_flasher.devices import aizo, halliday_app, memomind
from glassly_flasher.devices import halliday_cfw as cfw
from glassly_flasher.devices import halliday_hook as hook
from glassly_flasher.devices.ananke import run as run_ananke
from glassly_flasher.devices.base import Installed, Reporter
from glassly_flasher.devices.gamebrick import run as run_gamebrick
from glassly_flasher.devices.memomind.image import load_cfw
from glassly_flasher.report import EventReporter
from test_ananke import FIXTURES as ANANKE_FIXTURES, ORIGINAL, FakeBr23, quiet
from test_gamebrick import CUSTOM, FACTORY, FIXTURES as GAMEBRICK_FIXTURES, SIZE, FakeBD19
from test_halliday_cfw import AP_SIZE, accept, synthetic_ap
from test_memomind import FakeGlasses, FakeRadio

UNRECOGNISED = bytes(range(256))
INFO = {'firmware': '1.2.0.202610232100', 'battery': 80}


class Recorder(Reporter):
    def __init__(self):
        self.found = []

    def log(self, text):
        pass

    status = log

    def progress(self, done, total):
        pass

    def installed(self, installed):
        self.found.append(installed)


def identified(run, link):
    reporter = Recorder()
    with tempfile.TemporaryDirectory() as folder:
        quiet(run, 'identify', Path(folder), reporter, link=link)
    return reporter.found


class ControllerTests(unittest.TestCase):
    def test_unrecognised_gamebrick_is_read_once_and_never_written(self):
        device = FakeBD19(UNRECOGNISED * (SIZE // 256))
        self.assertEqual(identified(run_gamebrick, device), [Installed('unknown')])
        self.assertEqual(device.writes(), [])

    def test_unrecognised_ananke_is_never_written(self):
        link = FakeBr23(UNRECOGNISED * 4096)
        self.assertEqual(identified(run_ananke, link), [Installed('unknown')])
        self.assertEqual(link.writes(), [])

    @GAMEBRICK_FIXTURES
    def test_gamebrick_firmware_is_named(self):
        self.assertEqual(identified(run_gamebrick, FakeBD19(FACTORY.read_bytes())), [Installed('stock')])
        self.assertEqual(identified(run_gamebrick, FakeBD19(CUSTOM.read_bytes())), [Installed('glassly-cfw')])

    @ANANKE_FIXTURES
    def test_ananke_reports_what_runs_before_and_after_an_install(self):
        reporter = Recorder()
        with tempfile.TemporaryDirectory() as folder:
            quiet(run_ananke, 'install', Path(folder), reporter, link=FakeBr23(ORIGINAL.read_bytes()))
        self.assertEqual([found.id for found in reporter.found], ['stock', 'glassly-cfw'])


class MemoMindTests(unittest.TestCase):
    def test_install_reports_the_firmware_before_and_after(self):
        reporter = Recorder()
        with tempfile.TemporaryDirectory() as folder:
            memomind.run('install', Path(folder), reporter, link=FakeRadio(FakeGlasses(load_cfw(), revision=31)))
        self.assertEqual(reporter.found, [Installed('glassly-cfw', revision=31),
                                          Installed('glassly-cfw', '1.0.3.127', 32)])


class FakeGlassesFiles:
    def __init__(self, ap, files):
        self.files = {'/dev/ap': ap, **files}

    def devices(self):
        return {'ap': len(self.files['/dev/ap'])}

    def exists(self, directory, name):
        return f'{directory}/{name}' in self.files

    def read(self, path, size):
        return self.files[path][:size]


class HallidayTests(unittest.TestCase):
    def setUp(self):
        self.stock = synthetic_ap(b'#!/bin/sh\nset +e\nmount -t yaffs /dev/data /data\n' + b'# padding\n' * 40)
        accept(self, self.stock)

    def identify(self, ap, files):
        return halliday_app._identify(FakeGlassesFiles(ap, files), INFO)['installed']

    def test_leftover_module_does_not_count_without_the_startup_hook(self):
        self.assertEqual(self.identify(self.stock, {'/data/glassly.o': cfw.module_bytes()}),
                         Installed('stock', '1.2.0.202610232100'))

    def test_revision_is_named_only_for_the_bundled_module(self):
        with mock.patch.object(hook, 'hooked', return_value=True), mock.patch.object(hook, 'current', return_value=True), \
                mock.patch.object(hook, 'about_label', return_value='Glassly G2 (CFW)'):
            hooked = b'\0' * AP_SIZE
            self.assertEqual(self.identify(hooked, {'/data/glassly.o': cfw.module_bytes()}),
                             Installed('glassly-cfw', '1.2.0.202610232100', 3))
            self.assertEqual(self.identify(hooked, {'/data/glassly.o': b'older'}),
                             Installed('glassly-cfw', '1.2.0.202610232100'))


class RingTests(unittest.TestCase):
    def test_glassly_versions_become_revisions(self):
        self.assertEqual(aizo.installed({'firmware': '1.3.3'}), Installed('glassly-cfw', revision=133))
        self.assertEqual(aizo.installed({'firmware': '4.17.06'}), Installed('stock', '4.17.06'))


class EventTests(unittest.TestCase):
    def test_installed_event(self):
        with tempfile.TemporaryDirectory() as folder:
            events = Path(folder) / 'events.jsonl'
            reporter = EventReporter(events, Path(folder) / 'operation.log')
            reporter.installed(Installed('glassly-cfw', '1.0.3.127', 32))
            reporter.close()
            self.assertEqual(json.loads(events.read_text()),
                             {'type': 'installed', 'id': 'glassly-cfw', 'version': '1.0.3.127', 'revision': 32})


if __name__ == '__main__':
    unittest.main()
