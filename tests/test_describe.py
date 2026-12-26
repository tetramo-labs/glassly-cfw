import json
import tomllib
import unittest

from glassly_flasher import __version__, paths
from glassly_flasher.describe import document
from glassly_flasher.devices import DEVICES

DESKTOP = paths.ROOT / 'desktop'


class DescribeTests(unittest.TestCase):
    def test_the_desktop_app_has_the_current_registry(self):
        self.assertEqual((DESKTOP / 'src/devices.json').read_text('utf-8'), document(),
                         'Run: python -m glassly_flasher --describe > desktop/src/devices.json')

    def test_versions_match(self):
        package = json.loads((DESKTOP / 'package.json').read_text())
        crate = tomllib.loads((DESKTOP / 'src-tauri/Cargo.toml').read_text())
        self.assertEqual((package['version'], crate['package']['version']), (__version__, __version__))

    def test_offered_hashes_are_the_bundled_images(self):
        for key, revision in (('memomind', 32), ('halliday', 3)):
            files = json.loads((paths.ROOT / 'firmware' / key / 'manifest.json').read_text())['files']
            bundled = {entry['sha256'] for entry in files.values()}
            offered = [firmware for firmware in DEVICES[key].firmware if firmware.sha256]
            self.assertTrue(offered)
            self.assertLessEqual({firmware.sha256 for firmware in offered}, bundled)
            self.assertEqual(DEVICES[key].firmware[0].revision, revision)

    def test_every_write_mode_has_a_firmware_to_choose(self):
        for device in DEVICES.values():
            expected = [] if device.key == 'aizo-tm21' else ['glassly-cfw', 'stock']
            self.assertEqual([firmware.id for firmware in device.firmware], expected)


if __name__ == '__main__':
    unittest.main()
