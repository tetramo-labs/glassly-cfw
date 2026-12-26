import argparse
import json
from pathlib import Path
import sys
import tempfile
import threading
import time


def follow(events, done, console):
    offset = 0
    while not done.is_set() or events.stat().st_size > offset:
        with events.open('rb') as f:
            f.seek(offset)
            chunk = f.read()
        offset += len(chunk)
        for line in chunk.decode('utf-8', 'replace').splitlines():
            event = json.loads(line)
            if event['type'] == 'log':
                console.write(event['text'] + '\n')
            elif event['type'] == 'result' and event['ok']:
                console.write('DONE ' + json.dumps(event['summary']) + '\n')
        console.flush()
        time.sleep(0.1)


def cli(argv):
    if argv[:1] == ["halliday-g2"]:
        from .devices.halliday import main as halliday
        return halliday(argv[1:])

    from . import paths
    from .devices import DEVICES
    from .devices.base import MODES
    from .worker import main as worker

    parser = argparse.ArgumentParser(prog='glassly-flash-tool --cli',
                                     epilog='Halliday diagnostics: --cli halliday-g2 --help',
                                     description='Flash from a terminal. IINE controllers, and every controller on '
                                                 'Linux, need sudo (Administrator on Windows).')
    parser.add_argument('device', choices=sorted(DEVICES))
    parser.add_argument('mode', choices=MODES)
    parser.add_argument('--backup', help='flash-pass1.bin from an earlier session, for restore-backup')
    parser.add_argument('--i-accept-the-risk', action='store_true', help='required for install and restore')
    parser.add_argument('--pairing-code', help='Wireless debugging pairing code, for Rokid Glasses without a cable')
    args = parser.parse_args(argv)
    device = DEVICES[args.device]
    if args.mode not in device.modes:
        parser.error(f'{device.name} supports: {", ".join(device.modes)}')
    if args.pairing_code and not device.asks_pairing_code:
        parser.error(f'{device.name} does not use a pairing code')
    if args.mode not in ('backup', 'test', 'identify') and not args.i_accept_the_risk:
        parser.error('experimental firmware can leave the device unusable; pass --i-accept-the-risk')
    output = paths.backups_dir() / f'{device.key}-{args.mode}-{time.strftime("%Y%m%d-%H%M%S")}'
    output.mkdir(parents=True)
    events = Path(tempfile.mkdtemp(prefix='glassly-flasher-')) / 'events.jsonl'
    events.touch()
    console, done = sys.stdout, threading.Event()
    console.write('\n'.join(device.steps) + '\n')
    thread = threading.Thread(target=follow, args=(events, done, console))
    thread.start()
    try:
        extra = ['--backup', args.backup] if args.backup else []
        extra += ['--pairing-code', args.pairing_code] if args.pairing_code else []
        return worker([device.key, args.mode, '--output', str(output), '--events', str(events), *extra])
    finally:
        sys.stdout = sys.__stdout__
        sys.stderr = sys.__stderr__
        done.set()
        thread.join()


def main():
    argv = sys.argv[1:]
    if argv[:1] == ['--worker']:
        from .worker import main as worker
        sys.exit(worker(argv[1:]))
    if argv[:1] == ['--cli']:
        sys.exit(cli(argv[1:]))
    if argv[:1] == ['--upload'] and len(argv) == 2:
        from .worker import upload_logs
        sys.exit(upload_logs(argv[1]))
    if argv == ['--describe']:
        from .describe import document
        sys.stdout.write(document())
        return
    sys.exit('Start the Glassly Flash Tool app, or use --cli DEVICE MODE from a terminal (--cli --help lists them).')


if __name__ == '__main__':
    main()
