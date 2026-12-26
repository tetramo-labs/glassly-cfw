"""Write latest.json, the list the installed app reads to update itself, from a folder of release files. Takes the
signature files out of the folder, because latest.json carries their contents."""
from datetime import datetime, timezone
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from glassly_flasher import __version__  # noqa: E402

PACKAGES = {
    'darwin-aarch64': 'Glassly-Flash-Tool-macOS-AppleSilicon.app.tar.gz',
    'darwin-x86_64': 'Glassly-Flash-Tool-macOS-Intel.app.tar.gz',
    'windows-x86_64': 'Glassly-Flash-Tool-Windows-x64.exe',
    'linux-x86_64': 'Glassly-Flash-Tool-Linux-x86_64.AppImage',
}


def manifest(folder, version, published, repository):
    platforms = {}
    for platform, name in PACKAGES.items():
        signature = folder / f'{name}.sig'
        if not (folder / name).is_file() or not signature.is_file():
            raise SystemExit(f'{name} or its signature is missing, so {platform} copies would not update.')
        platforms[platform] = {'signature': signature.read_text().strip(),
                               'url': f'https://github.com/{repository}/releases/download/v{version}/{name}'}
    return {'version': version, 'pub_date': published, 'platforms': platforms}


def main(folder, repository):
    folder = Path(folder)
    published = datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    document = manifest(folder, __version__, published, repository)
    (folder / 'latest.json').write_text(json.dumps(document, indent=2) + '\n')
    for signature in folder.glob('*.sig'):
        signature.unlink()


if __name__ == '__main__':
    main(*sys.argv[1:])
