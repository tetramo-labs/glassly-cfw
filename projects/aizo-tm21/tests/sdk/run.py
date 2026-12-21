"""Use the SDK overlay produced by build.py to test the real charger driver offline."""
from pathlib import Path
import re
import subprocess

root = Path(__file__).resolve().parents[2]
app = root / 'build/app'
board = app / 'project/ble_peripheral'
for source in (root / 'firmware').glob('*.[ch]'):
    folder = 'bsp' if source.stem.startswith('bsp_') else 'ble'
    if (board / folder / source.name).read_bytes() != source.read_bytes():
        raise SystemExit(f'Stale SDK overlay for {source.name}. Rebuild with build.py.')
config = (board / 'config.h').read_text()
flags = ['-DBSP_SARADC_EN=1']
for name in ('BSP_CHARGE_EN', 'BSP_VBAT_DETECT_EN', 'LP_PWROFF_EN', 'LP_PWROFF_VAL', 'SYS_SLEEP_EN'):
    value = re.search(rf'^#define\s+{name}\s+(\d+)', config, re.M)[1]
    flags.append(f'-D{name}={value}')
exe = root / 'build/sdk-power-test'
subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', *flags,
                '-Itests/sdk', '-I', app / 'driver', '-I', board / 'bsp',
                'tests/sdk/power.c', '-o', exe], cwd=root, check=True)
for case in ('undocked', 'floor', 'no-reference', 'docked'):
    result = subprocess.run([exe, case], stdout=subprocess.PIPE, text=True, check=True)
    if case != 'docked':
        assert 'low battery level auto power off' in result.stdout
    print(f'{case} passed')
