import os
import sys

from .base import Device


def tm21_session():
    if sys.platform == 'darwin' and not getattr(sys, 'frozen', False):
        return os.environ.get('GLASSLY_TM21_SESSION')


ALL = frozenset({'darwin', 'linux', 'win32'})

DEVICES = {d.key: d for d in [
    Device(
        key='zero2',
        name='8BitDo Zero 2',
        supported='8BitDo Zero 2 with the YC3121 board, on official firmware v1.08.',
        update_mode='Unplug the USB cable and hold Start for three seconds to switch the controller off. '
                    'Hold L + R, then press Start. When the light starts blinking, release the buttons '
                    'and plug the controller into this computer with a USB data cable.',
        after_install='Unplug the cable and switch the controller on. Hold Select for three seconds until the light '
                      'blinks quickly, then add 8BitDo Zero 2 under Controllers in the Glassly App. '
                      'Pair it in Glassly, not in your phone\'s Bluetooth settings.',
        after_restore='Unplug the cable and switch the controller on. It is back on the official 8BitDo firmware.',
        module='glassly_flasher.devices.eightbitdo.zero2',
        elevate=frozenset({'linux'}),
        tested='Verified on one controller from macOS with the research flasher this app is ported from. '
               'Windows and Linux have not been tried on a controller yet.',
    ),
    Device(
        key='micro',
        name='8BitDo Micro',
        supported='8BitDo Micro on official firmware v1.05.',
        update_mode='Set the mode switch to D and plug the controller into this computer with a USB data cable. '
                    'The flasher switches it into update mode by itself.',
        after_install='Unplug the cable and set the switch to K. Switch the controller on, hold the pairing button until '
                      'the light blinks quickly, then add 8BitDo Micro under Controllers in the Glassly App.',
        after_restore='Unplug the cable. The controller is back on the official 8BitDo firmware.',
        module='glassly_flasher.devices.eightbitdo.micro',
        elevate=frozenset({'linux'}),
        tested='Verified on two controllers from macOS with the research flasher this app is ported from. '
               'Windows and Linux have not been tried on a controller yet.',
    ),
    Device(
        key='gamebrick',
        name='IINE Gamebrick Mini',
        supported='IINE Gamebrick Mini Retro Controller (L1161 / L1162).',
        update_mode='With the controller switched on and plugged into this computer, hold Pairing + B for about two '
                    'seconds until its light goes out, then release both.',
        after_install='Unplug the controller and switch it off and on again, then add IINE Gamebrick under Controllers in '
                      'the Glassly App. Any mode works (T, C or H).',
        after_restore='Unplug the controller and switch it off and on again. It is back on the official IINE firmware.',
        module='glassly_flasher.devices.gamebrick',
        elevate=ALL,
        modes=('install', 'restore', 'backup', 'restore-backup'),
        tested='Verified on two controllers from macOS with the research flasher this app is ported from. '
               'Windows and Linux have not been tried on a controller yet.',
    ),
    Device(
        key='ananke',
        name='IINE Ananke Gen 2',
        supported='IINE Mini Retro Ananke Gen 2 in Purple, Gray or Cream Yellow (L1254 / L1255 / L1277) on official '
                  'firmware V0900. Other colours use a different firmware and are refused.',
        update_mode='Switch the controller off and unplug it. Hold Capture + Home while plugging it into this computer, '
                    'then release.',
        after_install='Unplug the controller and switch it on. Hold Pair + D-pad Right until lights 2 and 3 flash, then '
                      'add IINE Ananke Gen 2 under Controllers in the Glassly App.',
        after_restore='Unplug the controller and switch it on. It is back on the official IINE firmware.',
        module='glassly_flasher.devices.ananke',
        elevate=ALL,
        tested='Verified on one controller from macOS with the research flasher this app is ported from. '
               'Windows and Linux have not been tried on a controller yet.',
    ),
    Device(
        key='memomind',
        name='MemoMind One',
        supported='Windows and Linux support is experimental.',
        update_mode='Charge the glasses. Forget them in your phone\'s Bluetooth settings and in the MemoMind app, '
                    'and forget them in this computer\'s Bluetooth settings if they were ever paired here. Then press '
                    'the button on the glasses five times and hold it to reset them. Keep them close to the computer; '
                    'the flasher finds them itself. If connecting keeps failing, the log below says why.',
        after_install='Pair the glasses in your phone\'s Bluetooth settings, then add MemoMind One in the Glassly App.',
        after_restore='Pair the glasses with the MemoMind app again. They are back on the official firmware.',
        after_backup='Nothing was written. The glasses\' identity was recorded in the backup folder.',
        module='glassly_flasher.devices.memomind',
        elevate=frozenset(),
        tested='',
    ),
    Device(
        key='halliday',
        name='Halliday G2',
        supported='Halliday G2 glasses on official firmware build 2279 (1.2.0). Runs from macOS only. Installs the '
                  'Glassly startup hook and Glassly module revision 3.',
        update_mode='Charge the glasses to at least 50%. If they are paired with the Halliday app, unpair them there '
                    '(or choose Unpair & Factory Reset on the glasses) so they show their pairing screen; glasses '
                    'already used with the Glassly App need nothing. Close the Halliday and Glassly apps on your phone. '
                    'Keep the glasses close to this Mac. The tool joins the glasses\' own Wi-Fi for a few minutes, '
                    'so allow Local Network access if macOS asks.',
        after_install='Restart the glasses (hold the power button, then switch them on). About a minute after they '
                      'start, the Glassly module is running: add Halliday G2 in the Glassly App, or run the CFW test '
                      'suite here.',
        after_restore='Restart the glasses. They start with the official startup files again.',
        after_backup='Nothing was written. Every partition was read twice and saved in the backup folder.',
        after_test='Every check passed: the hook, the module and the panel all work.',
        module='glassly_flasher.devices.halliday_app',
        elevate=frozenset(),
        modes=('install', 'restore', 'backup', 'test'),
        platforms=frozenset({'darwin'}),
        tested='Glassly module revision 3 has been installed on the developer\'s glasses. Installing from this app '
               'uses the same steps as the developer tools.',
    ),
    Device(
        key='aizo-tm21',
        name='Aizo TM21',
        supported=('Development updates from Glassly TM21 1.3.1 to 1.3.2 or from 1.3.2 to 1.3.3. '
                   'Stock rings support identity capture only.'
                   if tm21_session() else
                   'Identity only. Firmware installation and recovery are unavailable. Mira Ring needs no flashing.'),
        update_mode='Disconnect the TM21 from your phone. Place it on its charger near this computer, then select Start.',
        after_install='The ring rebooted on the new Glassly firmware. The previous update package is in the session folder.',
        after_test='The selected TM21 passed preflight. No firmware was transferred.',
        after_restore='',
        after_backup='Saved the TM21 identity and firmware version. This record cannot restore the ring.',
        module='glassly_flasher.devices.aizo',
        elevate=frozenset(),
        modes=('backup', 'install', 'test') if tm21_session() else ('backup',),
        tested='',
    ),
]}
