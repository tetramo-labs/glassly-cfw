"""The device registry as the desktop app reads it, from desktop/src/devices.json."""
from dataclasses import asdict
import json

from .devices import DEVICES


def describe(device):
    record = asdict(device)
    del record['module']
    return {**record, 'elevate': sorted(device.elevate), 'platforms': sorted(device.platforms)}


def document():
    return json.dumps([describe(device) for device in DEVICES.values()], indent=2) + '\n'
