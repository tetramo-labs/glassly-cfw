"""Build-200 Halliday BLE control codec recovered from the ARM64 companion."""

from dataclasses import dataclass, field
import json
import re


SERVICE_UUID = "04000400-0000-1000-8000-009078563412"
NOTIFY_UUID = "05000500-0000-1000-8000-009178563412"
WRITE_UUID = "06000600-0000-1000-8000-009278563412"
SCALAR_LENGTHS = (0, 1, 2, 4, 8)
FTP_USERS = ("ota", "fs")
GLASSLY_BOND_KEY = "1:8c1b155c-fb6b-4083-b732-cbc4374f6ad2"
BOND_KEY_PATTERN = re.compile(r"1:[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}")


@dataclass(frozen=True)
class Packet:
    session_id: int
    business: int
    command: int
    flags: int
    payload: bytes = field(default=b"", repr=False)
    version: int = 0x14
    channel: int = 0x14

    @property
    def message_type(self):
        return (self.flags >> 4) & 3

    @property
    def data_type(self):
        return self.flags & 15

    @property
    def nck_code(self):
        return self.payload[0] if self.message_type == 2 and self.payload else None

    def encode(self):
        if not 0 <= self.business <= 7 or not 0 <= self.command <= 31:
            raise ValueError("Halliday business or command is outside its wire field.")
        if not 0 <= self.flags <= 255:
            raise ValueError("Halliday flags must be one byte.")
        if self.data_type < 5:
            if len(self.payload) != SCALAR_LENGTHS[self.data_type]:
                raise ValueError("Halliday scalar payload has the wrong length.")
            length = b""
        else:
            length = len(self.payload).to_bytes(2, "big")
        body = bytes((self.version, self.session_id, self.channel,
                      self.business << 5 | self.command, self.flags)) + length + self.payload
        return b"BF" + bytes((sum(body) & 255,)) + body

    @classmethod
    def decode(cls, data):
        if len(data) < 8 or data[:2] != b"BF":
            raise ValueError("Halliday packet header is incomplete or invalid.")
        kind = data[7] & 15
        if kind >= 5:
            if len(data) < 10:
                raise ValueError("Halliday variable-length header is incomplete.")
            start, size = 10, int.from_bytes(data[8:10], "big")
        else:
            start, size = 8, SCALAR_LENGTHS[kind]
        if len(data) != start + size:
            raise ValueError("Halliday packet length does not match its payload.")
        if sum(data[3:]) & 255 != data[2]:
            raise ValueError("Halliday packet checksum does not match.")
        return cls(data[4], data[6] >> 5, data[6] & 31, data[7], data[start:], data[3], data[5])


def version_request(session_id):
    return Packet(session_id, 0, 0, 0).encode()


def bond_request(session_id, credential, *, os_version, timestamp_ms, timezone_minutes):
    credential = credential.strip()
    if not BOND_KEY_PATTERN.fullmatch(credential):
        raise ValueError("Use a bond key in 1:UUID form.")
    payload = {"uuid": credential, "type": "android", "model": "android-" + os_version,
               "timestamp": timestamp_ms, "timeZoneOffsetInMinutes": timezone_minutes}
    return Packet(session_id, 0, 1, 7, json.dumps(payload, separators=(",", ":"), ensure_ascii=False).encode()).encode()


def heartbeat_request(session_id):
    return Packet(session_id, 0, 3, 0).encode()


def device_info_request(session_id):
    return Packet(session_id, 1, 0, 0).encode()


def ota_start(session_id, filename="ota_ota.zip"):
    if not filename.startswith("ota_") or not filename.endswith(".zip") or any(c in filename for c in "/\\\r\n\x00"):
        raise ValueError("Use an OTA ZIP basename beginning with ota_.")
    return Packet(session_id, 2, 0, 0x46, filename.encode()).encode()


def wifi_start(session_id):
    return Packet(session_id, 3, 1, 0x40).encode()


def wifi_status(session_id):
    return Packet(session_id, 3, 0, 0).encode()


def ftp_start(session_id, user="ota"):
    if user not in FTP_USERS:
        raise ValueError("Use the ota or fs FTP account.")
    return Packet(session_id, 3, 5, 0x46, user.encode()).encode()


def ota_finish(session_id, crc32):
    return Packet(session_id, 2, 1, 0x43, crc32.to_bytes(4, "big")).encode()


def ftp_stop(session_id):
    return Packet(session_id, 3, 6, 0x40).encode()


def wifi_stop(session_id):
    return Packet(session_id, 3, 2, 0x40).encode()


def json_reply(packet):
    if packet.data_type != 7:
        raise ValueError("Halliday reply carries no JSON payload.")
    value = json.loads(packet.payload)
    if not isinstance(value, dict):
        raise ValueError("Halliday reply JSON is not an object.")
    return value


def chunks(frame, size):
    return [frame[start:start + size] for start in range(0, len(frame), size)]


class Reassembler:
    """Splits notification bytes into whole packets; a bad checksum drops one byte and resynchronizes."""

    def __init__(self, limit=8192):
        self.limit = limit
        self.buffer = bytearray()
        self.rejected = 0

    def feed(self, data):
        self.buffer += data
        packets = []
        while True:
            start = self.buffer.find(b"BF")
            if start < 0:
                del self.buffer[:-1 if self.buffer.endswith(b"B") else len(self.buffer)]
                return packets
            del self.buffer[:start]
            if len(self.buffer) < 8:
                return packets
            kind = self.buffer[7] & 15
            if kind > 7:
                self._skip()
                continue
            head = 10 if kind >= 5 else 8
            if len(self.buffer) < head:
                return packets
            size = int.from_bytes(self.buffer[8:10], "big") if kind >= 5 else SCALAR_LENGTHS[kind]
            if size > self.limit:
                self._skip()
                continue
            if len(self.buffer) < head + size:
                return packets
            try:
                packets.append(Packet.decode(bytes(self.buffer[:head + size])))
            except ValueError:
                self._skip()
                continue
            del self.buffer[:head + size]

    def _skip(self):
        self.rejected += 1
        del self.buffer[:1]
