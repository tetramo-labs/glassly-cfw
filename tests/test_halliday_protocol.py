import unittest

from glassly_flasher.devices import halliday_protocol as protocol


class HallidayProtocolTests(unittest.TestCase):
    def test_requests_match_captured_stock_session(self):
        cases = [
            (protocol.version_request(1), "4246291401140000"),
            (protocol.device_info_request(5), "42464d1405142000"),
            (protocol.ota_start(67), "4246641443144046000b6f74615f6f74612e7a6970"),
            (protocol.wifi_start(68), "42460d1444146140"),
            (protocol.wifi_status(69), "4246cd1445146000"),
            (protocol.ftp_start(71), "424661144714654600036f7461"),
            (protocol.ota_finish(78, 0x6788FD80), "424666144e1441436788fd80"),
        ]
        for actual, expected in cases:
            with self.subTest(expected=expected):
                self.assertEqual(actual, bytes.fromhex(expected))

    def test_captured_response_fields(self):
        ack = protocol.Packet.decode(bytes.fromhex("4246fd14431440520000"))
        self.assertEqual((ack.session_id, ack.business, ack.command, ack.message_type, ack.data_type), (67, 2, 0, 1, 2))
        self.assertEqual(ack.payload, b"\x00\x00")
        result = protocol.Packet.decode(bytes.fromhex("4246a2140214463101"))
        self.assertEqual((result.business, result.command, result.message_type, result.payload), (2, 6, 3, b"\x01"))

    def test_bond_payload_matches_recovered_field_names_and_types(self):
        frame = protocol.bond_request(2, "1:00000000-0000-0000-0000-000000000001", os_version="test",
                                      timestamp_ms=1700000000000, timezone_minutes=-480)
        self.assertEqual(frame[6:8], b"\x01\x07")
        self.assertEqual(frame[10:], b'{"uuid":"1:00000000-0000-0000-0000-000000000001","type":"android",'
                         b'"model":"android-test","timestamp":1700000000000,"timeZoneOffsetInMinutes":-480}')
        self.assertNotIn("00000000-0000", repr(protocol.Packet.decode(frame)))

    def test_bond_requires_existing_server_credential_shape(self):
        for key in ("", "uid:123", "00000000-0000-0000-0000-000000000001", "1:invalid"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                protocol.bond_request(2, key, os_version="test", timestamp_ms=0, timezone_minutes=0)

    def test_checksum_and_lengths_fail_closed(self):
        for data in (b"", b"BF", bytes.fromhex("4246281401140000"),
                     bytes.fromhex("424639140114001000"), bytes.fromhex("4246641443144046000b6f7461")):
            with self.subTest(data=data.hex()), self.assertRaises(ValueError):
                protocol.Packet.decode(data)

    def test_scalar_size_is_enforced(self):
        with self.assertRaises(ValueError):
            protocol.Packet(1, 2, 1, 0x43, b"short").encode()

    def test_filename_cannot_change_ftp_directory_or_command(self):
        for name in ("ota_../escape.zip", "ota_a\r\nDELE data.zip", "other.zip", "ota_a\\b.zip"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                protocol.ota_start(1, name)


if __name__ == "__main__":
    unittest.main()


class HallidayFilesystemCodecTests(unittest.TestCase):
    def test_filesystem_ftp_start_uses_the_fs_account(self):
        self.assertEqual(protocol.ftp_start(9, "fs"), bytes.fromhex("4246b7140914654600026673"))
        with self.assertRaises(ValueError):
            protocol.ftp_start(9, "record")

    def test_reassembler_joins_fragments_and_skips_noise(self):
        frame = protocol.ftp_start(9, "fs")
        reassembler = protocol.Reassembler()
        self.assertEqual(reassembler.feed(b"\x00B" + frame[:5]), [])
        packets = reassembler.feed(frame[5:] + protocol.heartbeat_request(3))
        self.assertEqual([(p.session_id, p.business, p.command) for p in packets], [(9, 3, 5), (3, 0, 3)])
        self.assertEqual(reassembler.buffer, b"")

    def test_reassembler_drops_a_corrupt_packet_and_keeps_the_next(self):
        bad = bytearray(protocol.heartbeat_request(4))
        bad[2] ^= 1
        packets = protocol.Reassembler().feed(bytes(bad) + protocol.heartbeat_request(5))
        self.assertEqual([p.session_id for p in packets], [5])

    def test_json_reply(self):
        reply = protocol.Packet.decode(protocol.Packet(9, 3, 5, 0x57, b'{"user":"fs","passwd":"x"}').encode())
        self.assertEqual(protocol.json_reply(reply), {"user": "fs", "passwd": "x"})
        with self.assertRaises(ValueError):
            protocol.json_reply(protocol.Packet.decode(protocol.heartbeat_request(1)))
