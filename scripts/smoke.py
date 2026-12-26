"""Run the bundled worker for every controller with cancel pre-set: proves the bundle imports and
reads its firmware, enumerates USB, and stops before touching anything."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from glassly_flasher.devices import DEVICES  # noqa: E402


def executable():
    if sys.platform == 'darwin':
        app = ROOT / 'desktop/target/release/bundle/macos/Glassly Flash Tool.app'
        return app / 'Contents/MacOS/glassly-flasher-worker'
    return ROOT / ('desktop/target/release/glassly-flasher-worker' + ('.exe' if sys.platform == 'win32' else ''))


def main():
    failed = False
    for key, device in DEVICES.items():
        if sys.platform not in device.platforms:
            continue
        mode = 'install' if 'install' in device.modes else device.modes[0]
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            output, events, cancel = folder / 'out', folder / 'events.jsonl', folder / 'cancel'
            output.mkdir()
            events.touch()
            cancel.touch()
            subprocess.run([str(executable()), '--worker', key, mode, '--output', str(output),
                            '--events', str(events), '--cancel', str(cancel)], timeout=120)
            lines = events.read_text().splitlines()
            result = json.loads(lines[-1]) if lines else {}
            ok = result.get('cancelled') is True
            failed |= not ok
            print(f'{key}: {"ok" if ok else "FAILED"} {result}')
            if not ok:
                print('\n'.join(lines))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
