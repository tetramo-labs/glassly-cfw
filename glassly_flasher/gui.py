import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import tkinter as tk
from tkinter import filedialog, font, messagebox, ttk

from . import __version__, elevate, paths, upload
from .devices import DEVICES as ALL_DEVICES
from .devices.base import FlashError

MODES = {
    'install': 'Install the Glassly firmware',
    'restore': 'Put the official firmware back',
    'backup': 'Back up only (writes nothing)',
    'restore-backup': "Put back this controller's own backup (you choose its flash-pass1.bin)",
}
WRAP = 560
DEVICES = {key: device for key, device in ALL_DEVICES.items() if sys.platform in device.platforms}


class App:
    def __init__(self, root):
        self.root = root
        self.process = None
        self.temp = None
        self.output = None
        self.session_mode = None
        root.title('Glassly Flash Tool')
        root.minsize(640, 720)
        root.protocol('WM_DELETE_WINDOW', self.close)
        bold = font.nametofont('TkDefaultFont').copy()
        bold.configure(weight='bold')
        self.bold = bold

        self.device = tk.StringVar(value=next(iter(DEVICES)))
        self.mode = tk.StringVar(value='install')
        self.accept = tk.BooleanVar(value=False)
        self.status = tk.StringVar(value='')
        self.pairing_code = tk.StringVar(value='')
        self.result = tk.StringVar(value='')

        frame = ttk.Frame(root, padding=16)
        frame.pack(fill='both', expand=True)
        ttk.Label(frame, text='Glassly Flash Tool', font=bold).pack(anchor='w')
        ttk.Label(frame, text=f'Version {__version__}. Installs firmware on supported devices '
                              'and records device information.', wraplength=WRAP).pack(anchor='w', pady=(2, 10))

        box = ttk.LabelFrame(frame, text='1. Device', padding=10)
        box.pack(fill='x')
        for key, device in DEVICES.items():
            ttk.Radiobutton(box, text=device.name, value=key, variable=self.device,
                            command=self.refresh).pack(anchor='w')
        self.supported = ttk.Label(box, wraplength=WRAP, foreground='#555')
        self.supported.pack(anchor='w', pady=(6, 0))

        box = ttk.LabelFrame(frame, text='2. What to do', padding=10)
        box.pack(fill='x', pady=(10, 0))
        self.mode_buttons = {key: ttk.Radiobutton(box, text=label, value=key, variable=self.mode, command=self.refresh)
                             for key, label in MODES.items()}
        for button in self.mode_buttons.values():
            button.pack(anchor='w')

        box = ttk.LabelFrame(frame, text='3. Get the device ready', padding=10)
        box.pack(fill='x', pady=(10, 0))
        self.instructions = ttk.Label(box, wraplength=WRAP)
        self.instructions.pack(anchor='w')
        ttk.Label(box, text='Connect only the device you are flashing. You can start the flasher first; it waits '
                            'for the device.', wraplength=WRAP, foreground='#555').pack(anchor='w', pady=(6, 0))
        self.pairing_row = ttk.Frame(box)
        ttk.Label(self.pairing_row, text='Wireless debugging pairing code (optional):').pack(side='left')
        ttk.Entry(self.pairing_row, textvariable=self.pairing_code, width=10).pack(side='left', padx=(6, 0))

        self.risk = ttk.Checkbutton(frame, variable=self.accept, command=self.refresh, text=(
            'I understand this firmware is experimental and a failed flash could leave the device unusable.'))
        self.risk.pack(anchor='w', pady=(12, 0))

        buttons = ttk.Frame(frame)
        buttons.pack(fill='x', pady=(10, 0))
        self.start_button = ttk.Button(buttons, text='Start', command=self.start)
        self.start_button.pack(side='left')
        self.cancel_button = ttk.Button(buttons, text='Cancel', command=self.cancel, state='disabled')
        self.cancel_button.pack(side='left', padx=(8, 0))
        self.test_button = ttk.Button(buttons, text='Run CFW test suite', command=lambda: self.start('test'))
        self.test_button.pack(side='left', padx=(8, 0))
        self.folder_button = ttk.Button(buttons, text='Open backup folder', command=self.open_folder, state='disabled')
        self.folder_button.pack(side='right')
        self.upload_button = ttk.Button(buttons, text='Upload logs', command=self.upload_logs, state='disabled')
        self.upload_button.pack(side='right', padx=(0, 8))
        self.transcript = []
        self.uploading = False

        ttk.Label(frame, textvariable=self.status, font=bold).pack(anchor='w', pady=(12, 0))
        self.bar = ttk.Progressbar(frame, mode='determinate', maximum=1000)
        self.bar.pack(fill='x', pady=(4, 0))
        self.result_label = ttk.Label(frame, textvariable=self.result, wraplength=WRAP)
        self.result_label.pack(anchor='w', pady=(8, 0))

        log_frame = ttk.Frame(frame)
        log_frame.pack(fill='both', expand=True, pady=(8, 0))
        self.log = tk.Text(log_frame, height=10, wrap='word', state='disabled', relief='flat',
                           font=font.nametofont('TkFixedFont'))
        scroll = ttk.Scrollbar(log_frame, command=self.log.yview)
        self.log.configure(yscrollcommand=scroll.set)
        self.log.pack(side='left', fill='both', expand=True)
        scroll.pack(side='right', fill='y')
        self.refresh()

    def selected(self):
        return DEVICES[self.device.get()]

    def running(self):
        return self.process is not None

    def refresh(self):
        device = self.selected()
        if self.mode.get() not in device.modes:
            self.mode.set(device.modes[0])
        for key, button in self.mode_buttons.items():
            label = 'Record device identity only' if key == 'backup' and device.key == 'aizo-tm21' else MODES[key]
            button.configure(text=label, state='normal' if key in device.modes and not self.running() else 'disabled')
        self.supported.configure(text='\n'.join(part for part in (device.supported, device.tested) if part))
        self.instructions.configure(text=device.update_mode)
        if device.asks_pairing_code:
            self.pairing_row.pack(anchor='w', pady=(6, 0))
        else:
            self.pairing_row.pack_forget()
        writes = self.mode.get() != 'backup'
        self.risk.configure(state='normal' if writes and not self.running() else 'disabled')
        ready = not self.running() and (self.accept.get() or not writes)
        self.start_button.configure(state='normal' if ready and not self.uploading else 'disabled')
        testable = 'test' in device.modes and not self.running() and not self.uploading
        self.test_button.configure(state='normal' if testable else 'disabled',
                                   text='Check before update' if testable and device.key == 'aizo-tm21'
                                   else 'Run CFW test suite')
        self.upload_button.configure(state='normal' if self.output is not None and not self.running() and not self.uploading
                                     else 'disabled')

    def append(self, text):
        self.log.configure(state='normal')
        self.log.insert('end', text + '\n')
        self.log.see('end')
        self.log.configure(state='disabled')

    def start(self, mode=None):
        device, mode = self.selected(), mode or self.mode.get()
        self.session_mode = mode
        self.output = paths.backups_dir() / f"{device.key}-{mode}-{time.strftime('%Y%m%d-%H%M%S')}"
        self.output.mkdir(parents=True)
        self.temp = Path(tempfile.mkdtemp(prefix='glassly-flasher-'))
        self.events = self.temp / 'events.jsonl'
        self.events.touch()
        args = [device.key, mode, '--output', str(self.output), '--events', str(self.events),
                '--cancel', str(self.temp / 'cancel')]
        if mode == 'restore-backup':
            chosen = filedialog.askopenfilename(title='Choose flash-pass1.bin from an earlier session of this controller',
                                                initialdir=str(paths.backups_dir()),
                                                filetypes=[('Flash backup', 'flash-pass1.bin'), ('All files', '*')])
            if not chosen:
                self.output.rmdir()
                self.output = None
                self.refresh()
                return
            args += ['--backup', chosen]
        code = self.pairing_code.get().strip()
        if device.asks_pairing_code and code:
            args += ['--pairing-code', code]
        if sys.platform != 'win32':
            args += ['--owner', str(os.getuid())]
        self.log.configure(state='normal')
        self.log.delete('1.0', 'end')
        self.log.configure(state='disabled')
        self.transcript = [(upload.now_ms(), 'status', f'{device.name}: {mode} with Glassly Flash Tool {__version__}')]
        self.result.set('')
        self.status.set('Starting')
        self.bar.configure(mode='indeterminate')
        self.bar.start(15)
        try:
            self.process = elevate.launch(device, args)
        except FlashError as e:
            self.bar.stop()
            self.status.set('Could not start')
            self.result.set(str(e))
            return
        self.offset, self.buffer, self.outcome = 0, '', None
        self.cancel_button.configure(state='normal')
        self.folder_button.configure(state='normal')
        self.refresh()
        self.root.after(100, self.poll)

    def poll(self):
        with self.events.open('rb') as f:
            f.seek(self.offset)
            data = f.read()
        self.offset += len(data)
        self.buffer += data.decode('utf-8', 'replace')
        *lines, self.buffer = self.buffer.split('\n')
        for line in lines:
            if line.strip():
                self.handle(json.loads(line))
        if self.process.poll() is None or lines:
            self.root.after(100, self.poll)
        else:
            self.finish()

    def handle(self, event):
        kind = event.get('type')
        if kind in ('log', 'status'):
            self.transcript.append((upload.now_ms(), kind, event['text']))
        if kind == 'log':
            self.append(event['text'])
        elif kind == 'status':
            self.status.set(event['text'])
            self.bar.configure(mode='indeterminate')
            self.bar.start(15)
        elif kind == 'progress':
            self.bar.stop()
            self.bar.configure(mode='determinate', value=1000 * event['done'] / max(event['total'], 1))
        elif kind == 'result':
            self.outcome = event

    def finish(self):
        process, self.process = self.process, None
        stderr = process.stderr.read().decode('utf-8', 'replace') if process.stderr else ''
        self.bar.stop()
        device, outcome = self.selected(), self.outcome
        if outcome is None:
            if elevate.declined(stderr) or (sys.platform.startswith('linux') and process.returncode in (126, 127)):
                self.status.set('Administrator access was not granted')
                self.result.set('Nothing was written. Start again and enter your password when asked.')
            else:
                self.status.set('The flasher stopped unexpectedly')
                self.result.set(f'Exit code {process.returncode}. Keep the backup folder and report this.')
                if stderr.strip():
                    self.append(stderr.strip())
            self.bar.configure(mode='determinate', value=0)
        elif outcome['ok']:
            self.bar.configure(mode='determinate', value=1000)
            mode = self.session_mode
            backup_status = 'Identity recorded' if device.key == 'aizo-tm21' else 'Backup complete'
            self.status.set({'install': 'Glassly firmware installed', 'restore': 'Official firmware restored',
                             'backup': backup_status, 'restore-backup': 'Backup restored',
                             'test': 'CFW test suite passed'}[mode])
            self.result.set({'install': device.after_install, 'restore': device.after_restore,
                             'backup': device.after_backup, 'test': device.after_test,
                             'restore-backup': 'Unplug the controller and switch it off and on. It is back on the '
                                               'application from the backup.'}[mode])
        else:
            self.bar.configure(mode='determinate', value=0)
            self.status.set('Cancelled' if outcome.get('cancelled') else
                            'CFW test suite failed' if self.session_mode == 'test' else 'Stopped')
            self.result.set(outcome['message'])
        self.cancel_button.configure(state='disabled')
        self.refresh()

    def cancel(self):
        if self.temp is not None:
            (self.temp / 'cancel').touch()
            self.status.set('Cancelling if nothing has been written yet…')

    def open_folder(self):
        if self.output is None:
            return
        if sys.platform == 'darwin':
            subprocess.Popen(['open', str(self.output)])
        elif sys.platform == 'win32':
            os.startfile(self.output)
        else:
            subprocess.Popen(['xdg-open', str(self.output)])

    def upload_logs(self):
        if self.output is None or self.running() or self.uploading:
            return
        if not messagebox.askokcancel('Upload logs', 'Send this session\'s log to Glassly for support? It holds the lines '
                                      'shown below, the session\'s records and the end of its Bluetooth or USB trace, '
                                      'including the names and addresses of devices this computer saw. No firmware '
                                      'backup is sent.'):
            return
        device, mode, output, transcript = self.selected(), self.session_mode, self.output, list(self.transcript)
        self.uploading = True
        self.status.set('Uploading logs')
        self.refresh()

        def work():
            try:
                entries = upload.collect(output, transcript)
                report_id = upload.submit(entries, upload.context(device.key, mode, output),
                                          f'{device.name} {mode}: log upload from the flasher')
            except upload.UploadError as e:
                self.root.after(0, self.uploaded, None, e.args[1] if len(e.args) > 1 else str(e))
            except Exception as e:  # the upload must never take the GUI down
                self.root.after(0, self.uploaded, None, f'The upload failed: {e}')
            else:
                self.root.after(0, self.uploaded, report_id, None)

        threading.Thread(target=work, daemon=True).start()

    def uploaded(self, report_id, error):
        self.uploading = False
        if report_id:
            self.status.set('Logs uploaded')
            self.result.set(f'Report {report_id} (copied to the clipboard). Quote it when you ask for help.')
            self.append(f'Logs uploaded as report {report_id}.')
            self.root.clipboard_clear()
            self.root.clipboard_append(report_id)
        else:
            self.status.set('Upload failed')
            self.result.set(error)
            self.append(f'Upload failed: {error}')
        self.refresh()

    def close(self):
        if self.running():
            messagebox.showwarning('Glassly Flash Tool', 'The flasher is still working. Closing it now could leave the '
                                   'device unusable. Wait for it to finish, or press Cancel while it is waiting '
                                   'for the device.')
            return
        self.root.destroy()


def main():
    root = tk.Tk()
    App(root)
    root.mainloop()
