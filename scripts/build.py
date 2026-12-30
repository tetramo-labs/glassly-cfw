"""Build the desktop app for the current OS into dist/release/. `--worker` builds only the Python worker that the app
bundles, which `bunx tauri dev` needs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from glassly_flasher import __version__  # noqa: E402

NAME = 'Glassly Flash Tool'
WORKER = 'glassly-flasher-worker'
DESKTOP = ROOT / 'desktop'
BUNDLE = DESKTOP / 'target/release/bundle'
SUFFIX = '.exe' if sys.platform == 'win32' else ''


def run(*command, cwd=ROOT):
    program = shutil.which(str(command[0])) or str(command[0])
    subprocess.run([program, *map(str, command[1:])], check=True, cwd=cwd)


def host_triple():
    details = subprocess.run(['rustc', '-vV'], check=True, capture_output=True, text=True).stdout
    return next(line.split()[1] for line in details.splitlines() if line.startswith('host:'))


def build_native():
    run('clang', '-fobjc-arc', '-dynamiclib', '-mmacosx-version-min=12.0', '-framework', 'Foundation',
        '-framework', 'IOKit', '-framework', 'IOUSBHost', 'native/jl_usb.m', '-o', 'native/libjl_usb.dylib')
    run('clang', '-fobjc-arc', '-dynamiclib', '-mmacosx-version-min=12.0', '-framework', 'Foundation',
        '-framework', 'IOBluetooth', '-framework', 'CoreBluetooth', 'native/memomind_rfcomm.m',
        '-o', 'native/libmemomind_rfcomm.dylib')


def build_worker():
    if sys.platform == 'darwin':
        build_native()
    run(sys.executable, '-m', 'PyInstaller', '--noconfirm', '--clean', '--distpath', 'dist/pyinstaller',
        '--workpath', 'build/pyinstaller', 'packaging/worker.spec')
    binaries = DESKTOP / 'src-tauri/binaries'
    binaries.mkdir(exist_ok=True)
    shutil.copy2(ROOT / f'dist/pyinstaller/{WORKER}{SUFFIX}', binaries / f'{WORKER}-{host_triple()}{SUFFIX}')


def build_config():
    bundle = {}
    if os.environ.get('TAURI_SIGNING_PRIVATE_KEY'):
        bundle['createUpdaterArtifacts'] = True
    if sys.platform == 'darwin' and not os.environ.get('APPLE_SIGNING_IDENTITY'):
        bundle['macOS'] = {'signingIdentity': '-', 'hardenedRuntime': False}
    return json.dumps({'bundle': bundle})


def build_disk_image():
    app = BUNDLE / f'macos/{NAME}.app'
    staging = ROOT / 'build/dmg'
    shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir(parents=True)
    run('ditto', app, staging / app.name)
    os.symlink('/Applications', staging / 'Applications')
    image = BUNDLE / f'{NAME}.dmg'
    run('hdiutil', 'create', '-volname', NAME, '-srcfolder', staging, '-ov', '-format', 'UDZO', image)
    run('codesign', '--force', '--sign', os.environ.get('APPLE_SIGNING_IDENTITY', '-'), image)


def artifacts():
    """(built file, release name) for the download and, when it is separate, the update package."""
    if sys.platform == 'darwin':
        label = 'AppleSilicon' if host_triple().startswith('aarch64') else 'Intel'
        return [(BUNDLE / f'{NAME}.dmg', f'Glassly-Flash-Tool-macOS-{label}.dmg'),
                (BUNDLE / f'macos/{NAME}.app.tar.gz', f'Glassly-Flash-Tool-macOS-{label}.app.tar.gz')]
    if sys.platform == 'win32':
        return [(BUNDLE / f'nsis/{NAME}_{__version__}_x64-setup.exe', 'Glassly-Flash-Tool-Windows-x64.exe')]
    return [(BUNDLE / f'appimage/{NAME}_{__version__}_amd64.AppImage', 'Glassly-Flash-Tool-Linux-x86_64.AppImage')]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--worker', action='store_true')
    args = parser.parse_args()
    build_worker()
    if args.worker:
        return
    out = ROOT / 'dist/release'
    shutil.rmtree(out, ignore_errors=True)
    shutil.rmtree(BUNDLE, ignore_errors=True)
    out.mkdir(parents=True)
    run('bun', 'install', '--frozen-lockfile', cwd=DESKTOP)
    bundles = {'darwin': 'app', 'win32': 'nsis'}.get(sys.platform, 'appimage')
    run('bun', 'run', 'tauri', 'build', '--bundles', bundles, '--config', build_config(), cwd=DESKTOP)
    if sys.platform == 'darwin':
        build_disk_image()
    for built, name in artifacts():
        if not built.exists() and name.endswith('.app.tar.gz'):
            continue
        shutil.copy2(built, out / name)
        signature = built.with_name(built.name + '.sig')
        if signature.exists():
            shutil.copy2(signature, out / f'{name}.sig')
        print(f'{hashlib.sha256(built.read_bytes()).hexdigest()}  {name}')


if __name__ == '__main__':
    main()
