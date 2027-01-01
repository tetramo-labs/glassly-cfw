"""IINE Gamebrick Mini: install the Glassly firmware, restore the official one, or back up.

Reads the whole flash twice and saves it, derives the image from that read, writes only the
application area and verifies the entire flash afterwards. Runtime storage and key/MAC are
never written. Ported from glassly-gamebrick-mini-cfw research/flash_gamebrick.py at 9d51cdf93e5b.
"""
import json
import os
import sys

from ..base import Cancelled, FlashError, Installed
from ..jieli import Watchdog, wait_for_device
from ..jieli.link import AmbiguousTarget, BulkOnlyLink, PassThroughLink

from .image import SIZE, classify, digest, glassly_application, official_application, plan, require
from .layout import examine, summary
from .transport import Transport, program_with_plan, read_flash

VENDOR, PRODUCT = 0x4c4a, 0x3442
SESSION_SECONDS = 2100


INSTALLED = {'custom': Installed('glassly-cfw'), 'withdrawn': Installed('glassly-cfw'), 'unknown': Installed('unknown')}


def is_bd19_uboot(inquiry):
    return (inquiry[8:16].decode('ascii', 'replace').strip() == 'BD19' and
            inquiry[16:32].decode('ascii', 'replace').strip() == 'UBOOT1.00')


def open_link():
    if sys.platform == 'darwin':
        return BulkOnlyLink.load(VENDOR, PRODUCT)
    if sys.platform == 'win32' or sys.platform.startswith('linux'):
        return PassThroughLink(is_bd19_uboot)
    raise FlashError(f'Unsupported platform: {sys.platform}')


def run(mode, output, reporter, link=None, backup=None):
    require(mode in ('install', 'restore', 'backup', 'restore-backup', 'identify'), 'Invalid operation')
    oem = custom = None
    if mode == 'restore-backup':
        if backup is None or len(backup) != SIZE or classify(backup) == 'unknown':
            raise FlashError('The chosen file is not a complete read of a known Gamebrick image')
        print(f'Backup carries the {classify(backup)} application.', flush=True)
    if mode not in ('backup', 'identify'):
        oem = official_application()
        custom = glassly_application()
        print('Official and Glassly applications verified.', flush=True)
    try:
        link = link or open_link()
    except OSError as e:
        raise FlashError(f'Cannot load the USB helper: {e}') from e

    def save(name, data):
        with (output/name).open('xb') as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())

    def record_check(image):
        found = examine(image)
        save('flash-check.json', (json.dumps(found, indent=2) + '\n').encode())
        reporter.installed(INSTALLED.get(found['state'], Installed('stock')))
        print(f'Flash check: {summary(found)}.', flush=True)

    try:
        wait_for_device(link, reporter, 'Plug in the controller, then hold Pairing + B until the light goes out')
        with Watchdog(SESSION_SECONDS):
            device = Transport(link, [])
            reporter.status('Loading the update helper into the controller…')
            device.initialize()
            if mode == 'identify':
                reporter.status('Reading the controller\'s flash…')
                flash = read_flash(device, reporter.progress)
                record_check(flash)
                report = {'sha256': digest(flash), 'state': classify(flash), 'flash_modified': False}
            elif mode == 'backup':
                reporter.status('Reading the controller\'s flash (twice)…')
                first = read_flash(device, reporter.progress)
                save('flash-pass1.bin', first)
                second = read_flash(device, reporter.progress)
                save('flash-pass2.bin', second)
                require(first == second, 'Backups differ; do not flash')
                record_check(first)
                report = {'sha256': digest(first), 'state': classify(first), 'passes_match': True, 'flash_modified': False}
                print('BACKUP COMPLETE:', report['sha256'], f'({report["state"]} firmware)', flush=True)
            else:
                planned = {}

                def source_and_target(current):
                    record_check(current)
                    planned.update(plan(current, oem, mode, custom, backup, device.flash_id))
                    print(f'Controller firmware: {planned["state"]}; {len(planned["changed_sectors"])} sector(s) to write.', flush=True)
                    if planned['settings_sectors']:
                        print('Settings record will be rewritten: erased before the application changes, written after '
                              'its header is committed.', flush=True)
                    save('stock.bin', planned['stock'])
                    save('target.bin', planned['target'])
                    reporter.status(f'Writing {len(planned["changed_sectors"])} sector(s)…')
                    return current, planned['target'], planned['settings_sectors']

                reporter.status('Reading the controller\'s flash (twice) before writing…')
                report = program_with_plan(device, source_and_target, save, reporter.progress)
                report.update({k: v for k, v in planned.items() if k not in ('target', 'stock')})
                report['changed_sectors'] = [hex(a) for a in report['changed_sectors']]
                reporter.installed(INSTALLED.get(classify(planned['target']), Installed('stock')))
                print('FLASH VERIFIED:', report['sha256'], flush=True)
            report.update(mode=mode, flash_bytes=SIZE)
            return report
    except Cancelled:
        raise
    except AmbiguousTarget as e:
        raise FlashError('More than one controller is in update mode. Connect only the one you want to flash.') from e
    except FlashError:
        raise
    except (RuntimeError, OSError, ValueError) as e:
        raise FlashError(str(e)) from e
    finally:
        link.close()
