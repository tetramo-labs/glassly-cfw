"""Filesystem FTP on a Halliday G2 access point: partition listing, verified reads and bounded writes."""

import ftplib
import hashlib
from io import BytesIO
import re

from .base import FlashError

HOST = "192.168.4.1"
PARTITIONS = ("misc", "bootinfo", "factory", "elevoc_lic", "ota_info", "ota_flag", "smfjson", "updll", "updll1",
              "bes_reserved", "ota_b", "hifi", "apc1", "data", "ap", "bes_flash")
LIVE = ("data", "bes_flash")
ATTEMPTS = 3
WRITE_CHUNK = 512
FLASH_BYTES = 16 * 1024 * 1024


def listed_sizes(lines):
    sizes = {}
    for line in lines:
        fields = line.split()
        if not line.startswith("-") or " -> " in line or len(fields) != 9 or fields[8] not in PARTITIONS:
            continue
        if not fields[4].isdigit() or not 0 < int(fields[4]) <= FLASH_BYTES or fields[8] in sizes:
            raise FlashError(f"The glasses listed /dev/{fields[8]} with an unusable size.")
        sizes[fields[8]] = int(fields[4])
    return sizes


class FileSystem:
    def __init__(self, password, host=HOST, timeout=20, factory=ftplib.FTP):
        self.password, self.host, self.timeout, self.factory = password, host, timeout, factory
        self._connect()

    def _connect(self):
        password, host, timeout = self.password, self.host, self.timeout
        self.ftp = self.factory()
        try:
            greeting = self.ftp.connect(host, 21, timeout=timeout)
            if not greeting.startswith("220"):
                raise FlashError("The glasses FTP server sent an unexpected greeting.")
            self.ftp.login("fs", password)
            self.ftp.voidcmd("TYPE I")
        except (OSError, ftplib.Error) as error:
            self.close()
            raise FlashError(f"Could not sign in to the glasses filesystem ({error}). Stay on the glasses Wi-Fi "
                             "and try again.") from error

    def devices(self):
        lines = []
        self.ftp.retrlines("LIST /dev", lines.append)
        return listed_sizes(lines)

    def read(self, path, limit):
        """Reads are idempotent, so a dropped connection gets a fresh session and another attempt."""
        for attempt in range(ATTEMPTS):
            try:
                return self._read(path, limit)
            except (OSError, EOFError, ftplib.error_temp, ftplib.error_reply) as error:
                if attempt == ATTEMPTS - 1:
                    raise FlashError(f"Reading {path} failed {ATTEMPTS} times ({error}). Move the Mac closer to the "
                                     "glasses and try again.") from error
                self.close()
                self._connect()

    def _read(self, path, limit):
        data = bytearray()

        def take(block):
            if len(data) + len(block) > limit:
                raise FlashError(f"{path} returned more than {limit} bytes.")
            data.extend(block)

        try:
            response = self.ftp.retrbinary("RETR " + path, take, blocksize=65536)
        except ftplib.error_perm as error:
            raise FlashError(f"The glasses refused to read {path} ({error}).") from error
        if not response.startswith(("226", "250")):
            raise FlashError(f"The glasses did not complete the read of {path}.")
        return bytes(data)

    def read_pair(self, path, size):
        first = self.read(path, size)
        second = self.read(path, size)
        if len(first) != size or len(second) != size:
            raise FlashError(f"Reads of {path} stopped early ({len(first)}/{len(second)} of {size} bytes).")
        return first, second

    def read_twice(self, path, size):
        first, second = self.read_pair(path, size)
        if first != second:
            raise FlashError(f"Two reads of {path} differ. Nothing was written.")
        return first

    def write_at(self, path, offset, data):
        """The build 2279 server keeps a REST offset for every later transfer in the session, so a write always
        ends its session and the next command starts a fresh one. Data goes out in flash-page pieces, the only
        way a partition write has been made on hardware."""
        if offset <= 0:
            raise FlashError("Partition writes start after byte 0 so the server never truncates the device.")
        sent, dropped, reply = 0, None, ""
        try:
            connection = self.ftp.transfercmd("STOR " + path, rest=offset)
            try:
                while sent < len(data):
                    sent += connection.send(data[sent:sent + WRITE_CHUNK])
            except OSError as error:
                dropped = error
            finally:
                connection.close()
            reply = self.ftp.voidresp()
        except (OSError, EOFError, ftplib.Error) as error:
            dropped = error
        finally:
            self.reconnect()
        if dropped is not None or not reply.startswith(("226", "250")):
            raise FlashError(f"The glasses refused the write to {path} after {sent} of {len(data)} bytes "
                             f"({dropped or reply}). Read {path} back before restarting them.")

    def write_file(self, path, data):
        """Replace a file on a mounted filesystem and read it back."""
        try:
            reply = self.ftp.storbinary("STOR " + path, BytesIO(data))
        except (OSError, EOFError, ftplib.Error) as error:
            self.reconnect()
            raise FlashError(f"The glasses refused to store {path} ({type(error).__name__}: {error}). Check that "
                             "the glasses have free space and try again.") from error
        if not reply.startswith(("226", "250")) or self.read(path, len(data) + 1) != data:
            raise FlashError(f"{path} did not read back as written. Try again.")

    def rename(self, old, new):
        try:
            self.ftp.rename(old, new)
        except (OSError, EOFError, ftplib.Error) as error:
            self.reconnect()
            raise FlashError(f"The glasses refused to rename {old} ({type(error).__name__}: {error}). Try "
                             "again.") from error

    def names(self, directory):
        lines = []
        self.ftp.retrlines("LIST " + directory, lines.append)
        return {line.split()[-1] for line in lines if line.split()}

    def delete(self, path):
        """The build 2279 server resets the session after it refuses a DELE, such as for a file that is not there,
        so the next command gets a fresh one."""
        try:
            self.ftp.delete(path)
        except ftplib.error_perm as error:
            if not str(error).startswith("550"):
                raise
            self.reconnect()

    def exists(self, directory, name):
        lines = []
        self.ftp.retrlines("LIST " + directory, lines.append)
        return any(line.split()[-1:] == [name] for line in lines)

    def reconnect(self):
        self.close()
        self._connect()

    def close(self):
        try:
            self.ftp.quit()
        except (OSError, ftplib.Error, AttributeError, EOFError):
            self.ftp.close()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def safe_name(text):
    return re.sub(r"[^A-Za-z0-9._-]", "_", text)
