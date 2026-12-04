import argparse
import ftplib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import Mock, patch

from glassly_flasher.devices import halliday, halliday_ota
from glassly_flasher.devices.base import FlashError


class HallidayTests(TestCase):
    def test_controls_match_captured_build_2279_frames(self):
        self.assertEqual(halliday_ota.start_frame(67).hex(), "4246641443144046000b6f74615f6f74612e7a6970")
        self.assertEqual(halliday_ota.finish_frame(78, 0x6788fd80).hex(), "424666144e1441436788fd80")

    def test_transfer_requires_both_completion_reply_and_exact_size(self):
        data = b"123456789"
        for reply, size, ok in [("226 Transfer complete", 9, True), ("226 Transfer complete", 8, False),
                                ("150 Opening data connection", 9, False)]:
            with self.subTest(reply=reply, size=size), patch.object(halliday_ota, "stock_package", return_value=data):
                ftp = Mock(spec=ftplib.FTP)
                def upload(cmd, file, blocksize):
                    self.assertEqual(cmd, "STOR ota_ota.zip")
                    self.assertEqual(file.read(), data)
                    self.assertEqual(blocksize, 65536)
                    return reply
                ftp.storbinary.side_effect = upload
                ftp.size.return_value = size
                if ok:
                    self.assertEqual(halliday_ota.stage_stock(ftp, None), 0xcbf43926)
                    ftp.set_pasv.assert_called_once_with(True)
                    ftp.cwd.assert_called_once_with("/")
                    ftp.size.assert_called_once_with("ota_ota.zip")
                else:
                    with self.assertRaises(FlashError):
                        halliday_ota.stage_stock(ftp, None)

    def test_unknown_file_never_reaches_ftp(self):
        with TemporaryDirectory() as folder:
            path = Path(folder) / "ota.zip"
            path.write_bytes(b"other")
            ftp = Mock()
            with self.assertRaises(FlashError):
                halliday_ota.stage_stock(ftp, path)
            self.assertEqual(ftp.mock_calls, [])

    def test_only_select_phone_address_for_matching_glasses(self):
        status = ('WifiInfo: SSID: "other", IP: /192.168.4.55,\n'
                  'WifiInfo: SSID: "Halliday-G2-000F", BSSID: example, IP: /192.168.4.2,')
        self.assertEqual(halliday.glasses_address(status, "Halliday-G2-000F"), "192.168.4.2")
        self.assertIsNone(halliday.glasses_address(status, "Halliday-G2-00FF"))

    def test_cannot_complete_from_only_control_frames(self):
        frames = ["4246641443144046000b6f74615f6f74612e7a6970", "4246fd14431440520000",
                  "424666144e1441436788fd80", "424607144e144150", "4246ad140e14463100", "4246a2140214463101"]
        with self.assertRaises(FlashError):
            halliday.verify_update(("glasses", i in (0, 2), bytes.fromhex(value)) for i, value in enumerate(frames))

    def test_mac_probe_on_home_wifi_opens_no_socket(self):
        with patch.object(halliday.socket, "if_nametoindex", return_value=3), \
             patch.object(halliday.subprocess, "run", return_value=Mock(returncode=0, stdout="10.0.0.2")), \
             patch.object(halliday.socket, "socket") as connection:
            self.assertEqual(halliday.mac_endpoint("en0"), "mac_off_update_subnet")
            connection.assert_not_called()

    def test_phone_probe_declines_gateway_route(self):
        with patch.object(halliday, "phone_command", side_effect=[
            'WifiInfo: SSID: "Halliday-G2-0001", IP: /192.168.4.2,',
            "192.168.4.1 from 192.168.4.2 via 10.0.0.1 dev wlan0",
        ]) as shell:
            self.assertEqual(halliday.phone_endpoint(["adb", "-d"], "Halliday-G2-0001"), "no_direct_phone_route")
            self.assertEqual(shell.call_count, 2)

    def test_probe_log_persists_samples_and_timeout(self):
        args = argparse.Namespace(serial=None, mac_interface="en0", wait=0)
        with TemporaryDirectory() as folder, patch.object(halliday.paths, "backups_dir", return_value=Path(folder)), \
             patch.object(halliday, "mac_endpoint", return_value="mac_off_update_subnet"):
            result = halliday.run_probe(args)
            records = [json.loads(line) for line in next(Path(folder).rglob("*.jsonl")).read_text().splitlines()]
        self.assertEqual([r["event"] for r in records], ["start", "sample", "result"])
        self.assertEqual(records[1]["wifi_probe"], "mac_off_update_subnet")
        self.assertEqual(result["wifi_probe"], records[-1]["wifi_probe"])

    def test_update_offer_reads_last_timestamp_and_limits_logged_fields(self):
        text = ("2026-11-23 11:35:55.362| UpgradeToInfo{needUpdate: false, targetFirmwareVersionCode: 2279}\n"
                "2026-11-23 11:01:00.000| UpgradeToInfo{needUpdate: true, targetFirmwareVersionCode: 2279}")
        with patch.object(halliday, "phone_command", return_value=text):
            self.assertEqual(halliday.last_update_check(["adb"]), {
                "phone_log_time": "2026-11-23 11:35:55.362", "update_offered": False, "target_build": 2279})

    def test_adapter_off_with_historical_handshake_for_same_pair(self):
        address = "00:11:22:33:44:55"
        logs = ("2026-11-23 11:33:27.063| init handshake summary mac=00:11:22:33:44:55 version=ack bond=ack ready=true\n"
                "2026-11-23 12:44:12.123| init handshake summary mac=ee:ee:ee:ee:ee:ee version=ack bond=ack ready=true")
        with patch.object(halliday, "phone_command", side_effect=["0", logs]):
            self.assertEqual(halliday.companion_bluetooth(["adb"], address), {
                "adapter_enabled": False, "last_handshake": {"phone_log_time": "2026-11-23 11:33:27.063",
                "version": "ack", "bond": "ack", "ready": True}})
