"""Get a Halliday G2 bond key from Halliday's cloud by signing in to the owner's account, as the companion app does.

The request shapes, headers and password encryption follow Halliday Android 1.2.0; see
projects/halliday-g2/CLOUD_BIND.md for the addresses they were read from.
"""

import base64
import hashlib
import json
import os
from pathlib import Path
import re
import time
import urllib.error
import urllib.request
import uuid

from .base import FlashError
from .halliday_protocol import BOND_KEY_PATTERN

BASE_URL = "https://halliday-gateway.halliday-tech.com"
SERVER_KEY = ("MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA0SP5r+9ovV+GZIfuCatyexHHzfV5YJWjhMusmntGmWrhm5ePoD6V5bBYH3X5"
              "pnxKHy5GtnIu3t4ilrCUn1nJps7UaXDDODmYobBLYtLtZkSjE3kTm3DfOMa5djgNisvY0Jo074iqZQ7ceiK/BjdkcgrxexOoP3TPss321i"
              "yJZ5j6YTTxNPOLgSMnO3ttVPJy18QBK+12luqHztXMutruNrEvUqj7f680G1pMcb+g2/HcISmpDsctpsK8XPWpen2tI9JXyYkhE+HA+vHM"
              "qnxt9Qk130dq4LBHPU170h+3ewRVFfTYXXc4LeqCRBaQ1oX5L49YplUQ4O9+9qYYzJ6p/wIDAQAB")
APP_HEADERS = {
    "X-App-Version-Name": "1.2.0",
    "X-App-Version-Code": "200",
    "X-Platform": "android",
    "X-OS-Version": "16",
    "X-OS-Manufacturer": "Google",
    "X-OS-Model": "Pixel 9 Pro",
    "X-OS-SDK": "36",
    "User-Agent": "Dart/3.12 (dart:io)",
}
TIMEOUT_SECONDS = 15

LOGIN_REFUSALS = {
    10301: "Halliday rejected the password for {email}. Check it by signing in to the Halliday app (or reset it "
           "there with Forgot password), then run the command again.",
    10302: "No Halliday account uses {email}. Use the email you sign in with in the Halliday app.",
    10303: "The Halliday account {email} has been deleted. Sign in with the account the glasses are paired to.",
    10304: "The Halliday account {email} is suspended. Sign in to the Halliday app to see why.",
    10305: "The Halliday account {email} is locked after too many attempts. Wait, check the password in the "
           "Halliday app, then try again.",
    10102: "Halliday's server says there were too many requests. Wait a few minutes and try again.",
    10103: "Halliday's server says the daily request limit was reached. Try again tomorrow.",
}


class CloudError(FlashError):
    pass


def normalize_mac(text):
    digits = re.sub(r"[:-]", "", text.strip().upper())
    if not re.fullmatch(r"[0-9A-F]{12}", digits):
        return None
    return ":".join(digits[i:i + 2] for i in range(0, 12, 2))


def _der(data, offset):
    tag, length = data[offset], data[offset + 1]
    offset += 2
    if length & 0x80:
        count = length & 0x7F
        length = int.from_bytes(data[offset:offset + count], "big")
        offset += count
    return tag, data[offset:offset + length], offset + length


def public_key(spki_base64):
    _tag, info, _end = _der(base64.b64decode(spki_base64), 0)
    _tag, _algorithm, offset = _der(info, 0)
    tag, bits, _end = _der(info, offset)
    if tag != 0x03 or bits[:1] != b"\0":
        raise ValueError("not an RSA SubjectPublicKeyInfo")
    _tag, numbers, _end = _der(bits[1:], 0)
    _tag, modulus, offset = _der(numbers, 0)
    _tag, exponent, _end = _der(numbers, offset)
    return int.from_bytes(modulus, "big"), int.from_bytes(exponent, "big")


def _mgf1(seed, size):
    out = b""
    counter = 0
    while len(out) < size:
        out += hashlib.sha256(seed + counter.to_bytes(4, "big")).digest()
        counter += 1
    return out[:size]


def encrypt_password(password, spki_base64=SERVER_KEY, random_bytes=os.urandom):
    modulus, exponent = public_key(spki_base64)
    size = (modulus.bit_length() + 7) // 8
    message = password.encode()
    if modulus.bit_length() < 2048:
        raise ValueError("The Halliday server key must be at least 2048 bits.")
    if len(message) > size - 2 * 32 - 2:
        raise CloudError(f"That password is too long for Halliday's sign-in ({len(message)} bytes; at most "
                         f"{size - 66}).")
    block = hashlib.sha256(b"").digest() + b"\0" * (size - len(message) - 66) + b"\1" + message
    seed = random_bytes(32)
    masked_block = bytes(a ^ b for a, b in zip(block, _mgf1(seed, len(block))))
    masked_seed = bytes(a ^ b for a, b in zip(seed, _mgf1(masked_block, 32)))
    encoded = int.from_bytes(b"\0" + masked_seed + masked_block, "big")
    return base64.b64encode(pow(encoded, exponent, modulus).to_bytes(size, "big")).decode()


def local_timezone():
    try:
        target = os.path.realpath("/etc/localtime")
    except OSError:
        return "UTC"
    marker = "zoneinfo/"
    return target.split(marker, 1)[1] if marker in target else "UTC"


def _ssl_context():
    from ..upload import ssl_context
    return ssl_context()


def urllib_transport(method, url, headers, body):
    request = urllib.request.Request(url, data=body, method=method, headers=headers)
    try:
        with urllib.request.urlopen(request, timeout=TIMEOUT_SECONDS, context=_ssl_context()) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as error:
        return error.code, error.read()
    except (urllib.error.URLError, OSError) as error:
        raise CloudError(f"Could not reach Halliday's server ({getattr(error, 'reason', error)}). Check this "
                         f"computer's internet connection and try again.") from error


class Session:
    def __init__(self, token, consumer_id):
        self.token = token
        self.consumer_id = consumer_id

    def __repr__(self):
        return f"Session(consumer_id={self.consumer_id!r})"


class Client:
    def __init__(self, transport=urllib_transport, *, server_key=SERVER_KEY, random_bytes=os.urandom,
                 clock=time.time, timezone=None):
        self.transport = transport
        self.server_key = server_key
        self.random_bytes = random_bytes
        self.clock = clock
        self.timezone = timezone or local_timezone()
        self.device_id = self._uuid()

    def _uuid(self):
        return str(uuid.UUID(bytes=self.random_bytes(16), version=4))

    def request(self, method, path, body=None, session=None):
        status, code, message, data = self.call(method, path, body, session)
        if status != 200 or code != 200:
            raise CloudError(f"Halliday's server refused {path} (HTTP {status}, code {code}: {message or 'no message'})."
                             + (" The sign-in was not accepted; run the command again to sign in afresh."
                                if 401 in (status, code) or code == 503 else ""))
        return data

    def call(self, method, path, body=None, session=None):
        headers = {"Accept": "application/json", "Content-Type": "application/json", "Accept-Language": "en-US",
                   "X-Timezone": self.timezone, "X-Request-Id": self._uuid(),
                   "X-Timestamp": str(int(self.clock() * 1000)), "X-Device-Id": self.device_id, **APP_HEADERS}
        if session is not None:
            headers["Authorization"] = "Bearer " + session.token
        payload = None if body is None else json.dumps(body, separators=(",", ":")).encode()
        status, raw = self.transport(method, BASE_URL + path, headers, payload)
        try:
            reply = json.loads(raw)
        except (ValueError, UnicodeDecodeError):
            reply = None
        if not isinstance(reply, dict):
            raise CloudError(f"Halliday's server answered {path} with HTTP {status} and no JSON reply. It may be down "
                             f"or its API may have changed; try again later.")
        code = reply.get("code")
        return status, code if isinstance(code, int) else -1, reply.get("msg"), reply.get("data")

    def sign_in(self, email, password):
        email = email.strip()
        body = {"codeId": "", "loginType": 2,
                "password": encrypt_password(password, self.server_key, self.random_bytes), "username": email}
        status, code, message, data = self.call("POST", "/auth/app/v2/login", body)
        if status == 200 and code in LOGIN_REFUSALS:
            raise CloudError(LOGIN_REFUSALS[code].format(email=email))
        if status != 200 or code != 200:
            raise CloudError(f"Halliday's sign-in failed (HTTP {status}, code {code}: {message or 'no message'}). "
                             f"Check that you can sign in to the Halliday app with {email}, then try again.")
        consumer = data.get("consumer") if isinstance(data, dict) else None
        token = data.get("accessToken") if isinstance(data, dict) else None
        consumer_id = consumer.get("consumerId") if isinstance(consumer, dict) else None
        if not isinstance(token, str) or not token or consumer_id in (None, ""):
            raise CloudError("Halliday's sign-in succeeded but the reply had no access token or account id. Its API "
                             "may have changed; get the key with --from-phone instead.")
        return Session(token, str(consumer_id).strip())

    def bound_glasses(self, session):
        data = self.request("GET", "/hallidayiot/app/device/bindlist", session=session)
        entries = data.get("records") if isinstance(data, dict) else data
        if not isinstance(entries, list):
            return []
        return [entry["deviceInfo"] for entry in entries
                if isinstance(entry, dict) and isinstance(entry.get("deviceInfo"), dict)]

    def bind_by_bt_mac(self, session, mac):
        path = "/hallidayiot/app/device/bindByBtMac"
        status, code, message, data = self.call("POST", path, {"btMac": mac}, session)
        if status != 200:
            raise CloudError(f"Halliday's server failed while issuing the key (HTTP {status}). Try again in a few "
                             f"minutes.")
        if code != 200:
            raise CloudError(f"Halliday's cloud refused to issue a key for {mac} (code {code}: "
                             f"{message or 'no message'}). Check the MAC (the glasses' classic Bluetooth address, "
                             f"bt_addr in their device info) and that the glasses belong to this account; glasses "
                             f"paired to another Halliday account need that account.")
        data = data if isinstance(data, dict) else {}
        key, echoed, owner = data.get("bondKey"), data.get("btMac"), data.get("consumerId")
        if not (isinstance(key, str) and BOND_KEY_PATTERN.fullmatch(key.strip())
                and isinstance(echoed, str) and normalize_mac(echoed) == mac
                and type(owner) is int and str(owner) == session.consumer_id):
            raise CloudError(f"Halliday's cloud answered {path} for {mac} without a usable key for this account and "
                             f"these glasses. Its API may have changed; get the key with --from-phone instead.")
        return key.strip()


def _listed_macs(info):
    return {mac for mac in (normalize_mac(info[field]) for field in ("btMac", "bluetoothMac")
                            if isinstance(info.get(field), str)) if mac}


def fetch_bond_key(email, password, glasses, client=None):
    client = client or Client()
    session = client.sign_in(email, password)
    listed = client.bound_glasses(session)
    mac = normalize_mac(glasses)
    if mac is None:
        suffix = glasses.strip()[-4:].upper()
        found = {normalize_mac(info["btMac"]) for info in listed if isinstance(info.get("btMac"), str)
                 and re.fullmatch(r"[0-9A-F]{4}", suffix)
                 and any(known.replace(":", "").endswith(suffix) for known in _listed_macs(info))} - {None}
        if len(found) != 1:
            raise CloudError(f"{'No' if not found else 'More than one'} pair of glasses on {email.strip()} matches "
                             f"{glasses.strip()}. Pass the glasses' full classic Bluetooth MAC instead (bt_addr in "
                             f"their device info, such as AA:BB:CC:DD:EE:FF).")
        mac = found.pop()
    for info in listed:
        key = info.get("bondKey")
        if mac in _listed_macs(info) and isinstance(key, str) and BOND_KEY_PATTERN.fullmatch(key.strip()):
            return {f"{session.consumer_id}|MAC:{mac}": key.strip()}, "bindlist"
    return {f"{session.consumer_id}|MAC:{mac}": client.bind_by_bt_mac(session, mac)}, "bindByBtMac"
