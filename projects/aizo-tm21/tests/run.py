"""Feed simulated pad contacts through the firmware and both unmodified Glassly sessions."""
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SDK = Path(os.environ.get('GLASSLY_BLUETOOTH_SDK',
           ROOT.parents[2] / 'glassly-monorepo/mobile/modules/bluetooth-sdk'))
BUILD = ROOT / 'build'


def compile_clients():
    BUILD.mkdir(exist_ok=True)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Itests', 'tests/radio.c',
                    'firmware/ring.c', 'firmware/ble_service.c', 'firmware/ble_user_service.c',
                    '-o', 'build/radio'], check=True)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Itests', 'tests/charge.c',
                    'firmware/bsp_charge.c', 'firmware/ring.c', '-o', 'build/charge-test'], check=True)
    subprocess.run(['build/charge-test'], check=True)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', 'tests/pads.c',
                    '-o', 'build/pad-test'], check=True)
    subprocess.run(['build/pad-test'], check=True)
    ios = SDK / 'ios/Source'
    subprocess.run(['swiftc', ios / 'utils/BinaryCodec.swift', ios / 'controllers/AizoSession.swift',
                    'tests/main.swift', '-o', 'build/ios'], check=True)
    android = SDK / 'android/src/main/java/com/glassly/bluetoothsdk'
    kotlin = shutil.which('kotlinc') or '/Applications/Android Studio.app/Contents/plugins/Kotlin/kotlinc/bin/kotlinc'
    subprocess.run([kotlin, android / 'utils/BinaryCodec.kt', android / 'controllers/AizoSession.kt',
                    'tests/Main.kt', '-include-runtime', '-d', 'build/android.jar'], check=True)


def exercise(command):
    def send(process, data):
        print(data, file=process.stdin, flush=True)

    def read(process):
        line = process.stdout.readline()
        assert line, f'{process.args} stopped early'
        return line.strip()

    def exchange(data):
        send(radio, data)
        return list(iter(lambda: read(radio), '.'))

    def sample(pad, elapsed=30):
        return exchange(f'sample {pad} {elapsed}') + exchange(f'sample {pad} 20')

    def event(packets):
        packet, = packets
        send(app, packet)
        ack = read(app)
        assert ack[12:18] == '815201' and exchange(ack) == []
        return packet

    with subprocess.Popen(['build/radio'], stdin=-1, stdout=-1, text=True) as radio, \
            subprocess.Popen(command, stdin=-1, stdout=-1, text=True) as app:
        try:
            auth = read(app)
            assert len(auth) == 152
            assert exchange('0004814000003901b223') == ['refused']
            response, = exchange(auth)
            send(app, response)
            setup = [read(app) for _ in range(5)]
            for command_bytes in setup:
                for packet in exchange(command_bytes):
                    send(app, packet)
            assert exchange(setup[3][:-2] + '00') == ['refused']
            for charging in ('01', '00'):
                power, = exchange('+')
                assert power[12:20] == '7901' + charging + '3f'
                send(app, power)
            # A short bounce across the timer rollover must not become a tap.
            assert exchange('sample 1 4294967290') == []
            assert exchange('sample 0 10') == []
            assert sample(1) == sample(0) == []
            first = event(sample(0, 300))
            assert sample(1) == sample(0) == sample(1) == []
            event(sample(0))
            assert sample(1) == []
            event(sample(1, 1020))
            event(sample(0))
            assert sample(1) == sample(3) == []
            assert exchange('!') == sample(2) == []
            event(exchange('!'))
            assert sample(0) == sample(2) == sample(3) == []
            event(sample(1))
            assert sample(0) == sample(0, 350) == []
            send(app, 'end')
            assert app.wait(timeout=5) == 0
            # Disconnect with an unsent packet, then reconnect and repeat the first tap.
            assert exchange('!') == exchange(setup[3]) == exchange('#') == exchange('!') == []
            assert sample(1) == sample(0) == sample(0, 300) == []
            assert len(exchange(auth)) == 1
            for cmd in setup:
                exchange(cmd)
            assert sample(1) == sample(0) == []
            again, = sample(0, 300)
            assert again[16:32] != first[16:32]
            print(command[-1], 'passed setup, battery, six gestures, ACKs, TX retry and reconnect')
        finally:
            radio.terminate()
            app.terminate()


def replay_offdock(command):
    # 1.1.6 FE02 notifications from the worn replacement, omitting the bench
    # polls. Validate transport decoding, not correctness of the physical labels.
    capture = (ROOT / 'tests/offdock-116.hex').read_text()
    labels = {1: 'single_tap', 2: 'double_tap', 3: 'long_press', 4: 'swipe_up',
              5: 'swipe_down', 6: 'tap_end'}
    records = [bytes.fromhex(line) for line in capture.splitlines() if line[12:16] == '8161']
    assert [int.from_bytes(r[10:14], 'big') for r in records] == list(range(1, 32))
    out = subprocess.check_output(command, input=capture + 'end\n', text=True, timeout=10)
    actions = out.splitlines()
    assert [a[8:] for a in actions if a.startswith('gesture ')] == [labels[r[15]] for r in records]
    assert sum(a[12:18] == '815201' for a in actions) == len(records)
    print(command[-2], 'decoded and acknowledged all 31 off-dock FE02 events')


if __name__ == '__main__':
    os.chdir(ROOT)
    compile_clients()
    exercise(['build/ios'])
    android = [str(Path(os.environ['JAVA_HOME']) / 'bin/java') if 'JAVA_HOME' in os.environ else 'java',
               '-jar', 'build/android.jar']
    exercise(android)
    replay_offdock(['build/ios', '--live'])
    replay_offdock(android + ['--replay'])
