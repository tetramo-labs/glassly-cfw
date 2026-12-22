"""Build the Glassly development ELF with Bluetrum's AB202x SDK and RV32-V2 GCC."""
import argparse
import concurrent.futures
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import xml.etree.ElementTree as ET

REVISION = 123
INPUT_PROBE_REVISION = 124
INDICATOR_PROBE_REVISION = 125
LINE_VOLTAGE_REVISION = 126
OPTICAL_PROBE_REVISION = 119
OPTICAL_READ_REVISION = 120
OPTICAL_MAP_REVISION = 122
ROOT = Path(__file__).resolve().parent
BUILD = ROOT / 'build'
SDK_REV = '5e4287a18961c254f378d90a2f9f9f022ca2adfa'
SDK_URL = 'https://gitee.com/bluetrum-tech/ab202x_ble_sdk.git'
BIN = ROOT / '.tools/rv32/app/RV32-V2/bin'


def prepare(sdk, revision=REVISION):
    if not sdk.exists():
        subprocess.run(['git', 'clone', '--no-checkout', SDK_URL, sdk], check=True)
        subprocess.run(['git', '-C', sdk, 'checkout', '--detach', SDK_REV], check=True)
    rev = subprocess.check_output(['git', '-C', sdk, 'rev-parse', 'HEAD'], text=True).strip()
    if rev != SDK_REV:
        raise SystemExit(f'Expected Bluetrum SDK {SDK_REV}, saw {rev}')
    app = BUILD / 'app'
    project = app / 'project/ble_peripheral'
    # Recreate only our disposable SDK overlay. Exclude upstream demo binaries.
    if app.exists():
        shutil.rmtree(app)
    for folder in ['header', 'driver', 'libs', 'project/ble_peripheral']:
        shutil.copytree(sdk / 'sdk/app' / folder, app / folder,
                        ignore=shutil.ignore_patterns('app.bin', 'app.rv32', 'app.dcf', 'map.txt'))
    config = project / 'config.h'
    text = config.read_text(encoding='utf-8')
    for name, value in dict(BSP_IOKEY_EN=0, BSP_TOUCH_KEY_EN=1, BSP_UART_DEBUG_EN=0,
                            SYS_PWRUP_TIME=0, SYS_SLEEP_EN=1, SYS_SLEEP_TIME=5, BSP_CHARGE_EN=1,
                            BSP_VBAT_DETECT_EN=1, LP_PWROFF_EN=1, SW_VERSION='"V' + '.'.join(str(revision)) + '"',
                            LE_DISCONN_RESTART_ADV_EN=1, LE_RX_EXIT_SLEEP_EN=1, LE_PHY_2M_EN=0,
                            LP_PWROFF_VAL=3600, FLASH_SIZE='FSIZE_1M', AB_FOT_EN=1).items():
        text, count = re.subn(rf'(?m)^#define\s+{name}\s+\S+', f'#define {name} {value}', text)
        if count != 1:
            raise ValueError(name)
    # Stock H25_017 4.17.06 DEV and DATA records. Keep the last 8 KiB for CM.
    anchor = '#if (FLASH_SIZE == FSIZE_256K)'
    if text.count(anchor) != 1:
        raise ValueError('Unexpected SDK flash layout')
    text = text.replace(anchor, """#if (FLASH_SIZE == FSIZE_1M)
#define FOT_PACK_START 0x7C000
#define FOT_PACK_SIZE  0x4D000
#elif (FLASH_SIZE == FSIZE_256K)""")
    config.write_text(text, encoding='utf-8')
    # Sample voltage and die temperature in one conversion, with a shared
    # reference. The standalone SDK temperature task competes for the ADC.
    adc = project / 'bsp/bsp_saradc_vbat.c'
    text = adc.read_text(encoding='utf-8')
    channels = 'ADC_CHANNEL_VBAT | VBAT_DETECT_ASSIST_CHANNEL'
    calculation = 'vbat_cur = adc_val * VBAT_DETECT_ASSIST_VOLTAGE / adc_vbg;'
    if text.count(channels) != 5 or text.count(calculation) != 1:
        raise ValueError('Unexpected SDK battery ADC layout')
    text = text.replace(channels, channels + ' | ADC_CHANNEL_TSEN')
    text = text.replace(calculation, """if (!adc_vbg) {
            ring_charge_sample(0, 0);
            saradc_kick_start(ADC_CHANNEL_VBAT | VBAT_DETECT_ASSIST_CHANNEL | ADC_CHANNEL_TSEN);
            vbat_voltage = 0;
            bsp_vbat_lowpwr_detect();
            return true;
        }
        u32 ref = VBAT_DETECT_ASSIST_VOLTAGE;
        vbat_cur = adc_val * ref / adc_vbg;
        ring_charge_sample(vbat_cur, saradc_get_data(ADC_CHANNEL_TSEN) * ref / adc_vbg);""")
    # Dock detection alone does not mean the battery is receiving current.
    dc_check = 'charge_in = (charge_detect_dc() == CHARGE_DC_STATUS_ONLINE) ? true : false;'
    if text.count(dc_check) != 1:
        raise ValueError('Unexpected SDK low-voltage shutdown logic')
    text = text.replace(dc_check, 'charge_in = ring_charge_holds_power();')
    text = text.replace('.vbat_min_power = 2500', '.vbat_min_power = LP_PWROFF_VAL')
    text = text.replace('.vbat_max_power = 4200', '.vbat_max_power = RING_STOP_CHARGE_MV')
    adc.write_text('#include "include.h"\n#include "bsp_charge.h"\n' +
                   text.removeprefix('#include "include.h"\n'), encoding='utf-8')
    # Keep the negotiated BLE timing. The demo requests latency 60 and
    # may restore an unset advertising interval after a sleeping disconnect.
    proc = project / 'ble/ble_proc.c'
    text = proc.read_text(encoding='utf-8')
    start = text.index('#define BLE_ADV_SLEEP_INTERVAL')
    end = text.index('AT(.text.app.proc.ble)', start)
    proc.write_text(text[:start] + """void ble_enter_sleep_proc(void) {}
void ble_exit_sleep_proc(void) {}

""" + text[end:], encoding='utf-8')
    # The ADC task is suspended in sleep. Resume it at least once per
    # 60 SDK sleep timer callbacks (nominally 500 ms each).
    sleep = project / 'app/func_lowpwr.c'
    text = sleep.read_text(encoding='utf-8')
    anchor = 'uint32_t sleep_timer(void)\n{\n    uint32_t ret = 0;'
    if text.count(anchor) != 1:
        raise ValueError('Unexpected SDK sleep timer')
    sleep.write_text(text.replace(anchor, anchor + """
    static u8 polls;
    if (++polls >= 60) {
        polls = 0;
        return 1;
    }"""), encoding='utf-8')
    # The vendor updater uses a public handshake. Only start sessions on DC.
    fota = project / 'ble/ble_fota_service.c'
    text = fota.read_text(encoding='utf-8')
    anchor = 'if(fot_app_connect_auth(buffer,buffer_size))'
    if text.count(anchor) != 1:
        raise ValueError('Unexpected SDK update callback')
    text = text.replace('#include "include.h"', '#include "include.h"\n#include "driver_charge.h"')
    text = text.replace(anchor, 'if (!fot_var.sta && charge_detect_dc() != CHARGE_DC_STATUS_ONLINE) '
                                'return ATT_ERR_WRITE_NOT_PERMITTED;\n        ' + anchor)
    fota.write_text(text, encoding='utf-8')
    for source in (ROOT / 'firmware').glob('*.[ch]'):
        folder = 'bsp' if source.stem.startswith('bsp_') else 'ble'
        shutil.copyfile(source, project / folder / source.name)
    # The SDK copies .comm into SRAM before enabling the radio. Keep the
    # callbacks, the foreground handoff and the frame literals together there.
    linker = project / 'ram.ld'
    text = linker.read_text()
    marker = '*(.vector)'
    if text.count(marker) != 1:
        raise ValueError('Unexpected SDK SRAM layout')
    linker.write_text(text.replace(marker, marker + """
        ble_user_service.o(.text* .rodata* .srodata*)
        ring.o(.text* .rodata* .srodata*)"""))
    tree = ET.parse(project / 'ble_peripheral.cbp')
    if revision == LINE_VOLTAGE_REVISION:
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_LINE_VOLTAGE')
    if revision == INDICATOR_PROBE_REVISION:
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_INDICATOR_PROBE')
    if revision in (INPUT_PROBE_REVISION, INDICATOR_PROBE_REVISION):
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_INPUT_PROBE')
    if revision < 123:
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_LEGACY_STOP')
    if revision < 122:
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_LEGACY_WAKE')
    if revision == OPTICAL_MAP_REVISION:
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_OPTICAL_MAP')
    if revision in (OPTICAL_READ_REVISION, OPTICAL_MAP_REVISION):
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_OPTICAL_READ')
    elif revision == OPTICAL_PROBE_REVISION:
        ET.SubElement(tree.find('Project/Compiler'), 'Add', option='-DTM21_OPTICAL_PROBE')
    unit = ET.SubElement(tree.find('Project'), 'Unit', filename='ble/ring.c')
    ET.SubElement(unit, 'Option', compilerVar='CC')
    # Upstream's post-build hook can program hardware. Never run it here.
    hooks = tree.find('Project/ExtraCommands')
    hooks.remove(hooks.find('Add[@after]'))
    tree.write(project / 'ble_peripheral.cbp', encoding='utf-8', xml_declaration=True)
    return project, tree


def build(project, xml, cc, wine):
    def run(*args):
        subprocess.run([*wine, str(cc), *args], cwd=project, check=True)

    flags = [e.get('option') for e in xml.findall('.//Compiler/Add[@option]')]
    flags += ['-I' + e.get('directory') for e in xml.findall('.//Compiler/Add[@directory]')]
    sources = [e.get('filename') for e in xml.findall('.//Unit') if e.get('filename').endswith('.c')]
    libs = [e.get('library') for e in xml.findall('.//Linker/Add[@library]')]
    run(*flags, '-E', '-P', '-x', 'c', 'ram.ld', '-o', 'ram.lds')

    def compile_one(src):
        obj = Path(src).stem + '.o'
        # Keep the FE02 path executable in the RV32IMAC instruction tests.
        extra = ['-march=rv32imac', '-mno-save-restore'] if src in (
            'ble/ring.c', 'ble/ble_user_service.c', 'bsp/bsp_touch_key.c') else []
        run(*flags, *extra, '-c', src, '-o', obj)
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        objects = list(pool.map(compile_one, sources))
    run('-march=rv32imacxbs1', '-nostdlib', '-Wl,--gc-sections', '-T', 'ram.lds',
        '-Wl,-Map=tm21.map', *objects, '-Wl,--start-group', *libs, '-Wl,--end-group', '-o', 'tm21.elf')
    objcopy = cc.with_name('riscv32-elf-objcopy.exe')
    subprocess.run([*wine, str(objcopy), '-O', 'binary', 'tm21.elf', 'tm21-dev.bin'], cwd=project, check=True)
    output = project / 'Output/bin'
    run(*flags, '-E', '-P', '-x', 'c', 'Output/bin/app.xm', '-o', 'Output/bin/appxm.o')
    shutil.copyfile(project / 'tm21-dev.bin', output / 'app.bin')
    maker = cc.with_name('riscv32-elf-xmaker.exe')
    subprocess.run([*wine, str(maker), '-b', 'appxm.o'], cwd=output, check=True)
    shutil.copyfile(output / 'app.dcf', BUILD / 'tm21-dev.dcf')
    for name in ('tm21.elf', 'tm21.map', 'tm21-dev.bin'):
        shutil.copyfile(project / name, BUILD / name)
    raw = (BUILD / 'tm21-dev.bin').read_bytes()
    print(f'Development application, {len(raw)} bytes, SHA-256 {hashlib.sha256(raw).hexdigest()}')
    dcf = (BUILD / 'tm21-dev.dcf').read_bytes()
    print(f'DCF for offline conversion, {len(dcf)} bytes, SHA-256 {hashlib.sha256(dcf).hexdigest()}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=ROOT / '.tools/ab202x')
    parser.add_argument('--cc', type=Path, default=BIN / 'riscv32-elf-gcc.exe')
    parser.add_argument('--wine', default=os.environ.get('WINE', 'wine'))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--line-voltage', dest='revision', action='store_const',
                      const=LINE_VOLTAGE_REVISION, help='Measure the low inputs between docked ADC scans')
    mode.add_argument('--indicator-probe', dest='revision', action='store_const',
                      const=INDICATOR_PROBE_REVISION, help='Test the five low inputs on dock power')
    mode.add_argument('--input-probe', dest='revision', action='store_const',
                      const=INPUT_PROBE_REVISION, help='Build the dock-only weak pull survey')
    mode.add_argument('--optical-probe', dest='revision', action='store_const',
                      const=OPTICAL_PROBE_REVISION, help='Build the one-shot address test')
    mode.add_argument('--optical-read', dest='revision', action='store_const',
                      const=OPTICAL_READ_REVISION, help='Build the fixed sensor register reader')
    mode.add_argument('--optical-map', dest='revision', action='store_const',
                      const=OPTICAL_MAP_REVISION, help='Add fixed pages for the sensor reporting ID 0x25')
    parser.set_defaults(revision=REVISION)
    args = parser.parse_args()
    if not args.cc.is_file():
        parser.error('Provide the Bluetrum RV32-V2 compiler with --cc.')
    BUILD.mkdir(exist_ok=True)
    build(*prepare(args.sdk.resolve(), args.revision), args.cc.resolve(), [] if os.name == 'nt' else [args.wine])
