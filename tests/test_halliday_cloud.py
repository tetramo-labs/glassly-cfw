import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from glassly_flasher.devices import halliday, halliday_cfw as cfw, halliday_cloud as cloud
from glassly_flasher.devices.base import FlashError

TEST_KEY = ("MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAlcA6UVDlKav4N7h7Nh8ihs/3LCYBi3KYLHLiAFg8XlOZY41GNrLAAxUunJNz"
            "p6AnG9ce1eg2VWd/pYe/0t/NapGIrbpUdfS5iDxQvJINe8paweF+P7ywRySk6j5x8Q92IH3Bg3a+pISG6odTFVSBmdlu2e4KaDjSQOD7"
            "ggw5c/5tt/SHbPZqRzlF/+MpSHMf2hk73/nFD+W2o5AmgDRudIw4Qr92ahdFoWgKgYx1ptZ6md2XZZOqCMdk6BD+XARPcvpuUd7Y/g9Y"
            "ZzNcaanGmfYVVCqoa1zkFvO1E+0Xnr94j+6rHuF/qhKs63cJMd/miJwUZLFrqiEZWuv/u80RCQIDAQAB")
PASSWORD_CIPHERTEXT = (
    "h6R+rEL6Apie93DZxfHuUswRAPVBqIi8sKFFIKXnrNQtd/qMC6hNm0WGlURte6HshoVSr34wS83nspUh7jJ12XrI5ApGZHb+i51ao1zVMsAMCD"
    "UwG024mcuqieU2SpHJNaJBLJfw03LTYvxX/hirbzvWGgngWm24//87E3ZJIm3wcBnWmFMcs63B6gmNyHfz3/vgpVM4ZkJRrdaMQUC2aVUzK9fWnb"
    "Ttp0yy+AnGATIbgP7JZMtjEMVX5dCsAEDqGyvBjQiY7i4f5uU5R8jNtx8vM2y8mAI/IPVizcrIwf43wsZ1UqTAhZhN0mBTdJxJwuNK4KZ42kjd77"
    "22ne4F5g==")
KEY = "1:3f2c6d1e-8a4b-4c7d-9e2f-0a1b2c3d4e5f"
MAC = "C0:FF:EE:00:06:AE"
HEADERS = {
    "Accept": "application/json", "Content-Type": "application/json", "Accept-Language": "en-US",
    "X-Timezone": "Europe/Oslo", "X-Request-Id": "00010203-0405-4607-8809-0a0b0c0d0e0f",
    "X-Timestamp": "1765300000123", "X-Device-Id": "00010203-0405-4607-8809-0a0b0c0d0e0f",
    "X-App-Version-Name": "1.2.0", "X-App-Version-Code": "200", "X-Platform": "android", "X-OS-Version": "16",
    "X-OS-Manufacturer": "Google", "X-OS-Model": "Pixel 9 Pro", "X-OS-SDK": "36", "User-Agent": "Dart/3.12 (dart:io)",
}
SIGNED_IN = {**HEADERS, "Authorization": "Bearer token-abc"}
LOGIN_REQUEST = ("POST", "https://halliday-gateway.halliday-tech.com/auth/app/v2/login", HEADERS,
                 {"codeId": "", "loginType": 2, "password": PASSWORD_CIPHERTEXT, "username": "owner@example.com"})
LOGIN_REPLY = (200, {"code": 200, "msg": "success", "data": {
    "accessToken": "token-abc", "expiresIn": 2592000, "consumer": {"consumerId": 1042, "email": "owner@example.com"}}})
BINDLIST_REQUEST = ("GET", "https://halliday-gateway.halliday-tech.com/hallidayiot/app/device/bindlist", SIGNED_IN, None)
BIND_REQUEST = ("POST", "https://halliday-gateway.halliday-tech.com/hallidayiot/app/device/bindByBtMac", SIGNED_IN,
                {"btMac": MAC})


def listed(**device):
    return 200, {"code": 200, "msg": "success", "data": [{"deviceInfo": {
        "sn": "G2SN0001", "btMac": MAC, "bluetoothMac": "C0:FF:EE:00:06:AF", "deviceModelName": "Halliday G2",
        **device}}]}


class FakeHalliday:
    def __init__(self, *replies):
        self.replies = list(replies)
        self.requests = []

    def __call__(self, method, url, headers, body):
        self.requests.append((method, url, headers, None if body is None else json.loads(body)))
        status, reply = self.replies.pop(0)
        return status, reply if isinstance(reply, bytes) else json.dumps(reply).encode()


def client(fake):
    return cloud.Client(fake, server_key=TEST_KEY, random_bytes=lambda size: bytes(range(size)),
                        clock=lambda: 1765300000.123, timezone="Europe/Oslo")


class PasswordTests(unittest.TestCase):
    def test_password_is_rsa_oaep_sha256_as_openssl_decrypts_it(self):
        self.assertEqual(cloud.encrypt_password("correct horse battery", TEST_KEY, lambda size: bytes(range(size))),
                         PASSWORD_CIPHERTEXT)

    def test_server_key_is_the_apps_2048_bit_key(self):
        modulus, exponent = cloud.public_key(cloud.SERVER_KEY)
        self.assertEqual(modulus.bit_length(), 2048)
        self.assertEqual(exponent, 65537)
        self.assertTrue(f"{modulus:x}".startswith("d123f9afef68bd5f866487ee09ab727b"))

    def test_mac_takes_the_apps_request_form(self):
        self.assertEqual(cloud.normalize_mac(" c0-ff-ee-00-06-ae "), MAC)
        self.assertIsNone(cloud.normalize_mac("Halliday-G2-06AE"))


class FetchTests(unittest.TestCase):
    def test_key_the_account_already_lists_is_used_without_binding(self):
        fake = FakeHalliday(LOGIN_REPLY, listed(bondKey=KEY))
        record, source = cloud.fetch_bond_key(" owner@example.com ", "correct horse battery", MAC, client(fake))
        self.assertEqual((record, source), ({"1042|MAC:C0:FF:EE:00:06:AE": KEY}, "bindlist"))
        self.assertEqual(fake.requests, [LOGIN_REQUEST, BINDLIST_REQUEST])

    def test_cloud_issues_the_key_with_bind_by_bt_mac(self):
        fake = FakeHalliday(LOGIN_REPLY, (200, {"code": 200, "msg": "success", "data": []}),
                            (200, {"code": 200, "msg": "success", "data": {"btMac": MAC, "bondKey": KEY,
                                                                           "consumerId": 1042}}))
        record, source = cloud.fetch_bond_key("owner@example.com", "correct horse battery", "c0:ff:ee:00:06:ae",
                                              client(fake))
        self.assertEqual((record, source), ({"1042|MAC:C0:FF:EE:00:06:AE": KEY}, "bindByBtMac"))
        self.assertEqual(fake.requests, [LOGIN_REQUEST, BINDLIST_REQUEST, BIND_REQUEST])

    def test_bluetooth_name_finds_the_mac_in_the_bound_list(self):
        fake = FakeHalliday(LOGIN_REPLY, (200, {"code": 200, "msg": "success",
                                                "data": {"records": listed()[1]["data"]}}),
                            (200, {"code": 200, "data": {"btMac": "C0FFEE0006AE", "bondKey": KEY, "consumerId": 1042}}))
        record, _source = cloud.fetch_bond_key("owner@example.com", "correct horse battery", "Halliday-G2-06AE",
                                               client(fake))
        self.assertEqual(record, {"1042|MAC:C0:FF:EE:00:06:AE": KEY})
        self.assertEqual(fake.requests[2], BIND_REQUEST)

    def test_unknown_name_asks_for_the_mac(self):
        fake = FakeHalliday(LOGIN_REPLY, listed())
        with self.assertRaisesRegex(FlashError, "No pair of glasses .* Halliday-G2-0000. Pass the glasses' full"):
            cloud.fetch_bond_key("owner@example.com", "correct horse battery", "Halliday-G2-0000", client(fake))

    def test_wrong_password_says_so(self):
        fake = FakeHalliday((200, {"code": 10301, "msg": "password error", "data": None}))
        with self.assertRaisesRegex(FlashError, "Halliday rejected the password for owner@example.com"):
            cloud.fetch_bond_key("owner@example.com", "correct horse battery", MAC, client(fake))

    def test_refused_bind_names_the_glasses_and_the_reason(self):
        fake = FakeHalliday(LOGIN_REPLY, (200, {"code": 200, "data": []}),
                            (200, {"code": 10601, "msg": "device is bound by another user", "data": None}))
        with self.assertRaisesRegex(FlashError, "refused to issue a key for C0:FF:EE:00:06:AE \\(code 10601: "
                                                "device is bound by another user\\)"):
            cloud.fetch_bond_key("owner@example.com", "correct horse battery", MAC, client(fake))

    def test_reply_for_other_glasses_or_account_is_refused(self):
        for data in ({"btMac": "C0:FF:EE:00:06:AF", "bondKey": KEY, "consumerId": 1042},
                     {"btMac": MAC, "bondKey": KEY, "consumerId": 7},
                     {"btMac": MAC, "bondKey": "3f2c6d1e-8a4b-4c7d-9e2f-0a1b2c3d4e5f", "consumerId": 1042}):
            with self.subTest(data=data):
                fake = FakeHalliday(LOGIN_REPLY, (200, {"code": 200, "data": []}), (200, {"code": 200, "data": data}))
                with self.assertRaisesRegex(FlashError, "without a usable key"):
                    cloud.fetch_bond_key("owner@example.com", "correct horse battery", MAC, client(fake))

    def test_html_error_page_is_reported_as_no_json(self):
        fake = FakeHalliday((502, b"<html>Bad Gateway</html>"))
        with self.assertRaisesRegex(FlashError, "HTTP 502 and no JSON reply"):
            cloud.fetch_bond_key("owner@example.com", "correct horse battery", MAC, client(fake))


class CommandTests(unittest.TestCase):
    def test_saves_the_key_privately_in_the_phone_record_shape(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(cfw, "folder", return_value=Path(folder)):
            (Path(folder) / "bond-keys.json").write_text(json.dumps({"1042|SN:G2SN0001": KEY}))
            os.chmod(Path(folder) / "bond-keys.json", 0o600)
            fake = FakeHalliday(LOGIN_REPLY, listed(bondKey=KEY))
            result = halliday.bond_key_from_account("owner@example.com", MAC, "correct horse battery", client(fake))
            path = Path(folder) / "bond-keys.json"
            self.assertEqual(json.loads(path.read_text()), {"1042|MAC:C0:FF:EE:00:06:AE": KEY})
            if os.name == "posix":
                self.assertEqual(os.stat(path).st_mode & 0o777, 0o600)
            self.assertEqual(result, {"saved": str(path), "devices": 1, "source": "bindlist",
                                      "glasses": "C0:FF:EE:00:06:AE", "matches_previous_key": True})
            self.assertEqual(cfw.bond_key(), KEY)

    def test_a_different_key_does_not_replace_the_saved_one_unless_asked(self):
        other = "1:00000000-0000-4000-8000-000000000001"
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(cfw, "folder", return_value=Path(folder)):
            path = Path(folder) / "bond-keys.json"
            path.write_text(json.dumps({"1042|SN:G2SN0001": other}))
            with self.assertRaisesRegex(FlashError, "gave a different key .* nothing was saved. .* Add --replace"):
                halliday.bond_key_from_account("owner@example.com", MAC, "correct horse battery",
                                               client(FakeHalliday(LOGIN_REPLY, listed(bondKey=KEY))))
            self.assertEqual(json.loads(path.read_text()), {"1042|SN:G2SN0001": other})
            result = halliday.bond_key_from_account("owner@example.com", MAC, "correct horse battery",
                                                    client(FakeHalliday(LOGIN_REPLY, listed(bondKey=KEY))),
                                                    replace=True)
            self.assertFalse(result["matches_previous_key"])
            self.assertEqual(json.loads(path.read_text()), {"1042|MAC:C0:FF:EE:00:06:AE": KEY})


if __name__ == "__main__":
    unittest.main()
