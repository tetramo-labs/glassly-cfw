"""Transfer the captured stock Halliday package over an established OTA FTP session."""

import hashlib
from io import BytesIO
import zlib

from .base import FlashError

REMOTE_NAME = "ota_ota.zip"
STOCK_SHA256 = "c256001627be789a2ccff9e9665df9cee4cbec0733c08df4d879747fe0632e2a"


def stock_package(path):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != STOCK_SHA256:
        raise FlashError("Select the original Halliday build 2279 OTA ZIP. Its SHA-256 must match the captured release.")
    return data


def control_frame(request_id, command, payload):
    body = bytes([0x14, request_id, 0x14, *command]) + payload
    return b"BF" + bytes([sum(body) % 256]) + body


def start_frame(request_id):
    name = REMOTE_NAME.encode("ascii")
    return control_frame(request_id, (0x40, 0x46), len(name).to_bytes(2, "big") + name)


def finish_frame(request_id, crc):
    return control_frame(request_id, (0x41, 0x43), crc.to_bytes(4, "big"))


def stage_stock(ftp, path):
    """Stage a pinned ZIP in a caller-owned OTA session. The caller controls BLE finalization."""
    data = stock_package(path)
    ftp.set_pasv(True)
    ftp.cwd("/")
    # A failed or interrupted STOR has an unknown prefix. A retry sends the entire pinned file.
    response = ftp.storbinary("STOR " + REMOTE_NAME, BytesIO(data), blocksize=65536)
    if not response.startswith("226 ") or ftp.size(REMOTE_NAME) != len(data):
        raise FlashError("Glasses did not confirm the complete OTA file. Leave the transfer unfinalized.")
    return zlib.crc32(data)
