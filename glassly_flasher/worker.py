import argparse
import json
import os
from pathlib import Path
import sys
import traceback

from . import upload
from .devices import DEVICES
from .devices.base import MODES, Cancelled, FlashError
from .report import EventReporter, LineWriter


def give_back(folder, uid):
    if uid is None or sys.platform == 'win32' or os.geteuid() != 0:
        return
    for path in [folder, *folder.rglob('*')]:
        os.chown(path, uid, -1)


def upload_logs(request_path):
    """Files the session named in a request file as a report and prints {'reportId'} or {'error'}."""
    request = json.loads(Path(request_path).read_text('utf-8'))
    device, mode, output = DEVICES[request['device']], request['mode'], Path(request['output'])
    try:
        report_id = upload.submit(upload.collect(output, request['transcript']),
                                  upload.context(device.key, mode, output),
                                  f'{device.name} {mode}: log upload from the flasher')
    except upload.UploadError as e:
        print(json.dumps({'error': e.args[1]}))
        return 1
    print(json.dumps({'reportId': report_id}))
    return 0


def main(argv):
    parser = argparse.ArgumentParser(prog='glassly-flash-tool --worker')
    parser.add_argument('device', choices=sorted(DEVICES))
    parser.add_argument('mode', choices=MODES)
    parser.add_argument('--backup', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--events', type=Path, required=True)
    parser.add_argument('--cancel', type=Path)
    parser.add_argument('--owner', type=int)
    parser.add_argument('--pairing-code')
    args = parser.parse_args(argv)
    device = DEVICES[args.device]
    reporter = EventReporter(args.events, args.output / 'operation.log', args.cancel)
    sys.stdout = sys.stderr = LineWriter(reporter.log)
    code = 1
    try:
        if args.mode not in device.modes:
            raise FlashError(f'{device.name} does not support {args.mode}')
        reporter.log(f'{device.name}: {args.mode}. Backups and logs: {args.output}')
        backup = None
        if args.mode == 'restore-backup':
            if args.backup is None or not args.backup.is_file():
                raise FlashError('Choose the flash-pass1.bin from an earlier session of this controller')
            backup = args.backup.read_bytes()
        summary = device.run(args.mode, args.output, reporter, backup=backup, pairing_code=args.pairing_code)
        (args.output / 'result.json').write_text(json.dumps(summary, indent=2) + '\n')
        reporter.emit(type='result', ok=True, summary=summary)
        code = 0
    except Cancelled as e:
        reporter.emit(type='result', ok=False, cancelled=True, message=str(e))
    except FlashError as e:
        reporter.log(f'Stopped: {e}')
        reporter.emit(type='result', ok=False, message=str(e))
    except BaseException as e:
        reporter.log(traceback.format_exc())
        reporter.emit(type='result', ok=False, message=f'Unexpected error: {e}. Keep the backup folder and report this.')
    finally:
        reporter.close()
        give_back(args.output, args.owner)
    return code
