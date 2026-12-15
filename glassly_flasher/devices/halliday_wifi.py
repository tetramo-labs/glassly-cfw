"""Join and leave a Halliday G2 access point from a Mac Wi-Fi interface."""

import ipaddress
import subprocess
import time

from .base import FlashError

SUBNET = ipaddress.IPv4Network("192.168.4.0/24")


def interface():
    """The Mac's Wi-Fi device, such as en0 or en1."""
    result = subprocess.run(["/usr/sbin/networksetup", "-listallhardwareports"], text=True, capture_output=True,
                            timeout=10)
    lines = result.stdout.splitlines()
    for index, line in enumerate(lines[:-1]):
        if line.strip() in ("Hardware Port: Wi-Fi", "Hardware Port: AirPort") and lines[index + 1].startswith("Device: "):
            return lines[index + 1].split(": ", 1)[1].strip()
    raise FlashError("This Mac has no Wi-Fi interface. The glasses are reached over their own Wi-Fi network.")


def address(interface):
    result = subprocess.run(["/usr/sbin/ipconfig", "getifaddr", interface], text=True, capture_output=True, timeout=5)
    if result.returncode:
        return None
    try:
        value = ipaddress.IPv4Address(result.stdout.strip())
    except ValueError:
        return None
    return str(value) if value in SUBNET and value.packed[-1] not in (0, 1, 255) else None


def join(interface, ssid, password, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        subprocess.run(["/usr/sbin/networksetup", "-setairportnetwork", interface, ssid, password],
                       capture_output=True, timeout=40)
        for _ in range(10):
            found = address(interface)
            if found:
                return found
            time.sleep(1)
    raise FlashError(f"The Mac did not join the glasses Wi-Fi {ssid} on {interface}. Join it in the Wi-Fi menu and "
                     "run the command again.")


def leave(interface, ssid):
    subprocess.run(["/usr/sbin/networksetup", "-removepreferredwirelessnetwork", interface, ssid],
                   capture_output=True, timeout=20)
    subprocess.run(["/usr/sbin/networksetup", "-setairportpower", interface, "off"], capture_output=True, timeout=20)
    time.sleep(2)
    subprocess.run(["/usr/sbin/networksetup", "-setairportpower", interface, "on"], capture_output=True, timeout=20)
