from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from update_manifest import PACKAGES, manifest  # noqa: E402


class UpdateManifestTests(unittest.TestCase):
    def folder(self, names):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        for name in names:
            (Path(folder.name) / name).write_text('package')
            (Path(folder.name) / f'{name}.sig').write_text(f'signature of {name}\n')
        return Path(folder.name)

    def test_every_platform_gets_its_package_and_signature(self):
        document = manifest(self.folder(PACKAGES.values()), '0.3.0', '2026-12-26T00:00:00Z', 'owner/repo')
        self.assertEqual(set(document['platforms']), {'darwin-aarch64', 'darwin-x86_64', 'windows-x86_64', 'linux-x86_64'})
        self.assertEqual(document['platforms']['windows-x86_64'], {
            'signature': 'signature of Glassly-Flash-Tool-Windows-x64.exe',
            'url': 'https://github.com/owner/repo/releases/download/v0.3.0/Glassly-Flash-Tool-Windows-x64.exe'})

    def test_a_missing_package_stops_the_release(self):
        with self.assertRaisesRegex(SystemExit, 'linux-x86_64 copies would not update'):
            manifest(self.folder([name for name in PACKAGES.values() if 'Linux' not in name]), '0.3.0', '', 'owner/repo')


if __name__ == '__main__':
    unittest.main()
