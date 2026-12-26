# PyInstaller spec for the release builds; run through scripts/build.py.
import os
import sys
from pathlib import Path

ROOT = Path(SPECPATH).parent
sys.path.insert(0, str(ROOT))

NAME = 'glassly-flasher-worker'
VENDORED = [ROOT / 'third_party/jl-misctools/firmware', ROOT / 'third_party/jl-uboot-tool']

datas = [(str(ROOT / 'firmware'), 'firmware'),
         (str(ROOT / 'third_party/jl-uboot-tool/data'), 'third_party/jl-uboot-tool/data')]
datas += [(str(p), str(p.parent.relative_to(ROOT))) for p in (ROOT / 'glassly_flasher').rglob('*.json')]
binaries = ([(str(ROOT / 'native/libjl_usb.dylib'), 'native'),
             (str(ROOT / 'native/libmemomind_rfcomm.dylib'), 'native')] if sys.platform == 'darwin' else [])
hidden = ['hidraw' if sys.platform.startswith('linux') else 'hid']
# Device modules are imported by name at run time, so PyInstaller cannot see them; take them from the registry.
from glassly_flasher.devices import DEVICES  # noqa: E402
hidden += [device.module for device in DEVICES.values() if sys.platform in device.platforms]
hidden += ['jltech', 'jltech.cipher', 'jltech.crc', 'jltech.chipkeybin']
# win32port loads WinDLL at import, so each OS only gets its own scsiio backend.
if sys.platform == 'win32':
    hidden += ['scsiio', 'scsiio.common', 'scsiio.win32port']
elif sys.platform.startswith('linux'):
    hidden += ['scsiio', 'scsiio.common', 'scsiio.linuxport']

a = Analysis([str(ROOT / 'packaging/launch.py')], pathex=[str(ROOT), *map(str, VENDORED)], binaries=binaries,
             datas=datas, hiddenimports=hidden,
             excludes=['unittest', 'pydoc', 'pyflakes', 'glassly_flasher.devices.aizo_update'])
a.datas = [entry for entry in a.datas if Path(entry[0]).parts[:2] != ('firmware', 'aizo-tm21')]
pyz = PYZ(a.pure)
exe = EXE(pyz, a.scripts, a.binaries, a.datas, [], name=NAME, console=True, upx=False,
          codesign_identity=os.environ.get('APPLE_SIGNING_IDENTITY'),
          entitlements_file=str(ROOT / 'desktop/src-tauri/entitlements.plist') if sys.platform == 'darwin' else None)
