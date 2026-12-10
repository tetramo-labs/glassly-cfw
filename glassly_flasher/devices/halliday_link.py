"""Bluetooth control session with a Halliday G2, authenticated with the companion's existing bond key."""

import asyncio
import itertools
import platform
import random
import time

from .base import FlashError
from . import halliday_hook as hook
from . import halliday_protocol as protocol


def _string(record, key, limit):
    value = record.get(key)
    if not isinstance(value, str) or not value or len(value) > limit or any(ord(c) < 32 or ord(c) == 127 for c in value):
        raise FlashError(f"Glasses sent an unusable {key}. Restart the glasses and try again.")
    return value


class Link:
    def __init__(self, client, name):
        self.client = client
        self.name = name
        self.reassembler = protocol.Reassembler()
        self.replies = asyncio.Queue()
        self.indications = []
        self.ids = itertools.cycle(range(1, 256))
        for _ in range(random.randrange(255)):
            next(self.ids)
        self.chunk = 20
        self.write_response = True

    @classmethod
    async def open(cls, name, timeout=20):
        from bleak import BleakClient, BleakScanner

        def matches(device, advertisement):
            return (advertisement.local_name or device.name or "") in (name, name + "-LE")

        device = await BleakScanner.find_device_by_filter(matches, timeout=timeout)
        if device is None:
            raise FlashError(f"{name} is not advertising. Close the Halliday app on your phone, wake the glasses "
                             "and try again.")
        client = BleakClient(device)
        await client.connect(timeout=timeout)
        link = cls(client, name)
        try:
            characteristic = client.services.get_characteristic(protocol.WRITE_UUID)
            if characteristic is None:
                raise FlashError(f"{name} has no Halliday control service. Check the device name.")
            link.write_response = "write" in characteristic.properties
            link.chunk = max(20, min(client.mtu_size - 3, 509))
            await client.start_notify(protocol.NOTIFY_UUID, link._notified)
        except BaseException:
            await client.disconnect()
            raise
        return link

    def _notified(self, _characteristic, data):
        for packet in self.reassembler.feed(bytes(data)):
            if packet.message_type in (1, 2):
                self.replies.put_nowait(packet)
            else:
                self.indications.append(packet)

    async def request(self, build, timeout=10):
        session_id = next(self.ids)
        frame = build(session_id)
        sent = protocol.Packet.decode(frame)
        for piece in protocol.chunks(frame, self.chunk):
            await self.client.write_gatt_char(protocol.WRITE_UUID, piece, response=self.write_response)
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise FlashError(f"Glasses did not answer business {sent.business} command {sent.command}. "
                                 "Move them closer and try again.")
            try:
                packet = await asyncio.wait_for(self.replies.get(), remaining)
            except asyncio.TimeoutError:
                continue
            if (packet.session_id, packet.business, packet.command) != (session_id, sent.business, sent.command):
                continue
            if packet.message_type == 2:
                raise FlashError(f"Glasses refused business {sent.business} command {sent.command} "
                                 f"(code 0x{packet.nck_code or 0:02x}).")
            return packet

    async def handshake(self, bond_key):
        await self.request(protocol.version_request)
        await self.request(lambda sid: protocol.bond_request(
            sid, bond_key, os_version=platform.mac_ver()[0] or platform.release(),
            timestamp_ms=int(time.time() * 1000), timezone_minutes=time.localtime().tm_gmtoff // 60))
        info = protocol.json_reply(await self.request(protocol.device_info_request))
        if info.get("model") != "Oasis" or not isinstance(info.get("sn"), str):
            raise FlashError("These glasses did not report a Halliday G2 identity.")
        if info.get("bt_name") != self.name:
            raise FlashError(f"Connected glasses report {info.get('bt_name')!r}, not {self.name}.")
        return info

    async def access_point(self):
        record = protocol.json_reply(await self.request(protocol.wifi_start, timeout=20))
        ssid, password = _string(record, "ssid", 32), _string(record, "passwd", 63)
        if len(password) < 8:
            raise FlashError("Glasses sent an unusable Wi-Fi password. Restart the glasses and try again.")
        await self.wait_access_point()
        return ssid, password

    async def wait_access_point(self, timeout=40):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            record = protocol.json_reply(await self.request(protocol.wifi_status))
            if record.get("mode") == "ap" and record.get("status") == "started":
                return
            await asyncio.sleep(1)
        raise FlashError("The glasses Wi-Fi did not start. Restart the glasses and try again.")

    async def heartbeat(self, interval=4):
        while True:
            await asyncio.sleep(interval)
            await self.request(protocol.heartbeat_request)

    async def filesystem_ftp(self):
        record = protocol.json_reply(await self.request(lambda sid: protocol.ftp_start(sid, "fs"), timeout=20))
        if record.get("user") != "fs":
            raise FlashError("Glasses opened FTP for a different account. Restart the glasses and try again.")
        return _string(record, "passwd", 128)

    async def stop_services(self):
        for build in (protocol.ftp_stop, protocol.wifi_stop):
            try:
                await self.request(build)
            except FlashError:
                pass

    async def close(self):
        try:
            await self.client.disconnect()
        except Exception:
            pass


def require_build(info):
    if not any(info.get("build_no") == build.number and info.get("firmware") == build.firmware for build in hook.BUILDS):
        known = ", ".join(f"{build.number} ({build.firmware})" for build in hook.BUILDS)
        raise FlashError(f"These glasses run build {info.get('build_no')} ({info.get('firmware')}). Supported builds: "
                         f"{known}; install one of those in the Halliday app first.")
