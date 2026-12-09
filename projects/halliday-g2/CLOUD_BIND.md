# Getting a G2 bond key from Halliday's cloud

How Halliday Android 1.2.0 (build 200) signs in and gets the bond key for a pair of glasses, read from the Blutter output in `captures/static-1.2.0/aot/` (addresses are `libapp.so` virtual addresses, `pp+` offsets are object-pool entries in `aot/pp.txt`). **Confirmed** means read from code; **Inferred** means a reading of names, shapes or behaviour that the code does not settle. No request has been sent to Halliday's servers while writing this. `glassly_flasher/devices/halliday_cloud.py` implements the flow.

## Server

- One base URL, hard-coded: `https://halliday-gateway.halliday-tech.com` (pp+0x19928), set as dio `baseUrl` in `HttpService` (0x681a28). No flavor, region or test host is selected anywhere; `FlavorConfig` (flavors.dart) only resolves the language. Confirmed. The same host serves the assistant WebSocket `wss://halliday-gateway.halliday-tech.com/hallidayai/ws/live/agent` (pp+0xfcd8). Confirmed.
- Transport is dio with `Http2Adapter` over a plain `HttpClient` (closure 0x6819e4): no `badCertificateCallback`, no pinned certificate. `res/xml/network_security_config.xml` has only a debug override that adds user CAs. Confirmed. The client in this repo speaks HTTP/1.1 through `urllib`; that the gateway accepts HTTP/1.1 is Inferred.
- The app class is `com.pairip.application.Application` (Play automatic integrity protection). No integrity token appears in any request header. Confirmed for headers; whether the server checks anything else is Inferred not to.

## Every request

Interceptors, in order (main.dart 0xd368b4–0xd3692c): `VerifyLoginStatusInterceptor`, `CommonHeaderInterceptor`, `DioLogInterceptor`.

`CommonHeaderInterceptor.onRequest` (0xbf9d44) and `_buildCommons` (0xbfaca8) set, Confirmed:

| Header | Value |
|---|---|
| `X-App-Version-Name`, `X-App-Version-Code` | `PackageInfo` version and build number (`1.2.0`, `200`) |
| `X-Platform` | `android` |
| `X-OS-Version`, `X-OS-Manufacturer`, `X-OS-Model`, `X-OS-SDK` | `androidInfo` release, manufacturer, model, SDK int |
| `X-Device-Id` | `MiscStorage.getDeviceId` (0xbfaefc): a random UUID v4 kept under `random_device_id` |
| `X-Timezone` | IANA zone id from `TimezoneService` |
| `Authorization` | `Bearer <accessToken>`, unless the request's `extra.noAuth` is true (putIfAbsent) |
| `Accept`, `Content-Type` | `application/json` (putIfAbsent) |
| `Accept-Language` | locale language tag, default `en-US` |
| `X-Request-Id` | a fresh UUID v4 |
| `X-Timestamp` | epoch milliseconds |

There is no signature, nonce, app key or client secret: nothing hashes the timestamp or body. Confirmed. The User-Agent is whatever dart:io sends (`Dart/3.12 (dart:io)` on the HTTP/1.1 path); the client copies that. Inferred.

Replies are `{"code": int, "msg": str, "data": any}` (`_$HallidayResponseFromJson` 0x63baa0); the app treats a call as successful only when HTTP status and `code` are both 200 (`saveHttpResult` 0x963198, `classifyPairingDeviceResponse` 0x83155c). Confirmed. Codes from the `HttpDataCode` table (pp+0x36d48), Confirmed: 200 ok, 401 unauthorized, 403, 404, 500, 503 token error, 504, 522 file format, 10102 too frequent, 10103 daily maximum, 10201 phone exists, 10202 email exists, 10203 email registered, 10204 email not registered, 10205 old password mismatch, 10301 wrong password, 10302 account does not exist, 10303 deleted, 10304 stopped, 10305 locked.

## Sign-in

Only email and password. There is no SMS, Google, Apple or other provider in the Dart code or the login module; email codes exist only for registration and password reset. Confirmed.

1. The login page first calls `GET /system/app/validateCode/id?codeType=…&account=<email>&accountType=2` with `noAuth` (`getValidateCode` 0x956d14). Code 10203 (already registered) shows the password field; code 200 returns a `codeId` and starts registration (`checkIsRegisterAndGetValidateCode` 0x95689c). Confirmed. Signing in does not need this step. Inferred.
2. `POST /auth/app/v2/login`, `noAuth`, body (`LoginRepository.login` 0x964d8c, called from `LoginLogic.onLogin` 0x962a10 with the trimmed email). Confirmed:

   ```json
   {"codeId": "", "loginType": 2, "password": "<base64 RSA ciphertext>", "username": "<email>"}
   ```

   `password` is `ServerRsaEncryptor.encrypt` (0x964f54): RSA with `OAEPEncoding.withSHA256` (0x974b5c, whose digest factory 0x974ce4 supplies SHA-256 for both the label hash and MGF1), empty label, UTF-8 input of at most 190 bytes, base64 output. The key is the SPKI literal in `_parseSpkiBase64` (0x974fdc), a 2048-bit modulus starting `d123f9af`, exponent 65537; `_loadPublicKeyParameter` (0x974efc) refuses keys under 2048 bits. Confirmed. OpenSSL decrypts the client's output with OAEP SHA-256/MGF1-SHA-256 (test vector in `tests/test_halliday_cloud.py`).
3. Success: `data.accessToken` (string), `data.expiresIn` (int), `data.consumer` (map with `consumerId`, `name`, `email`, `birthday`, `avatar`, `avatarUrl`, `appTestModel`, `ai_data_usage`) (`saveHttpResult` 0x963198, `UserInfoHttp.fromMap`). Confirmed. The token is opaque and goes out as `Authorization: Bearer <accessToken>`. Confirmed.

Session upkeep, Confirmed: `XsHttpTokenService.refreshToken` (0x824900) posts `/auth/app/refresh` with no body once the stored token time is more than a day old, and only updates the local token time from the reply (so the same token stays in use; Inferred). `AccountSessionCheckService` calls `GET /system/app/token/check`; HTTP or code 401 sends the app to the login page, as does `VerifyLoginStatusInterceptor` on 401. Logout is `POST /auth/app/logout`. Whether a new sign-in ends the phone's session is not visible in the client. Unknown.

## bindByBtMac: the bond key

`DeviceHttpApi.bindDeviceByBtMac(token, btMac, consumerId)` (0x83bb34), called by `TutorialPairingSession._requestAndStoreServerIssuedBondKey` (0x83b184, closure 0x83b308) through `PairingOperationCoordinator.runBtMacBinding` (0x7a53ac) before the BLE handshake. Confirmed:

- `POST /hallidayiot/app/device/bindByBtMac`, body `{"btMac": "AA:BB:CC:DD:EE:FF"}`. `formatBluetoothMacForRequest` (0x80b098) trims, upper-cases, strips `:` and `-`, requires `^[0-9A-F]{12}$` (case-sensitive) and rejoins with colons. The MAC is the classic Bluetooth address (`classicBtMac`, from device info `bt_addr`).
- `_pairingAuthOptions` (0x80aec8) sets `Authorization: Bearer <token>` explicitly and puts `authOwnerConsumerId` and `noPrintBody` in dio `extra` (not sent). `_postPairingBindRequest` (0x821568) cancels after 5 seconds.
- Reply `data` (`DeviceBindByBtMacResult.tryParse` 0x83bdac): `btMac` (string, non-empty), `bondKey` (string passing `isValidServerIssuedBondKey`, `^1:<UUID>$`), `consumerId` (JSON integer > 0). `bindDeviceByBtMac` then requires `btMac` to format to the requested MAC and `consumerId` to equal the signed-in account; otherwise the result is "request accepted, no usable key".
- **`data.bondKey` is the `1:UUID` sent as `uuid` in CmdBond.** `_applyServerIssuedBondKeyResponse` (0x83b530) stores it with `PendingPairingDeviceInfoService.saveServerBondKey` (0x80b1f4, field `bondKey`).
- Disposition: HTTP 200 and code 200 is success; HTTP not 200 is "retryable" and the app retries from a network checkpoint; HTTP 200 with another code is a business failure, logged as "bindByBtMac failed or returned invalid device data". Confirmed. Which code the server returns for glasses bound to another account is not in the client. Unknown.
- If the glasses then refuse the key during the BLE handshake, `_rollbackPreBindBeforeFirmwareBond` (0x80a228, closure 0x80aca0) undoes the server side with `unbindDeviceByBtMac`. Confirmed. So bindByBtMac creates a pre-binding on the account. Inferred.

Whether bindByBtMac hands back the same key for glasses the account already has, or a new one: not in the client. The glasses keep one key (NV `app_bond`, DETAILS.md) and answer CmdBond with NCK 24 for any other (`AlreadyBindOtherPerson`, device_service.dart, string pp+0x15068: "already bound by another phone ... require re-pair"); that NCK comes from the glasses, not the server. Confirmed. The point of a server-issued key is that any phone on the owning account gets the same one. Inferred, and the main thing the first live run settles.

## Other device endpoints

| Endpoint | Request | Evidence |
|---|---|---|
| `GET /hallidayiot/app/device/bindlist` | no body, normal auth | `getDeviceBindList` 0x81d3f0. Confirmed |
| `POST /hallidayiot/app/device/bind` | `DeviceUpdateModel.toHttpUpdateMap` (`sn`, `bluetoothMac`, `bluetoothProtocolVersion`, `deviceName`, `deviceModelName`, `firmwareVersion`, `firmwareVersionCode`, `deviceType`) plus `bondKey`; pairing auth options, 5 s | `bindDevice` 0x82145c, the final bind after CmdBond succeeds. Confirmed |
| `POST /hallidayiot/app/device/unbind` | `{"sn": …}` | `unbindDevice` 0x7ce56c. Confirmed |
| `POST /hallidayiot/app/device/unbindByBtMac` | `{"btMac": …}`, pairing auth options | `unbindDeviceByBtMac` 0x80ad98. Confirmed |
| `POST /hallidayiot/app/device/update/info` | device upsert map | `deviceUpdateInfo` 0x793c38. Confirmed |

bindlist `data` is a list, or a map whose `records` is the list (`MoodyDevicesRepository.getDeviceList` 0x81c438). Each entry goes to `DeviceUpdateModel.fromHttpMap` (0x5e035c), which reads `deviceInfo` and from it `bluetoothMac`, `btMac`, `bluetoothProtocolVersion`, `deviceName`, `firmwareVersion`, `firmwareVersionCode`, `sn`, `deviceType`, `deviceModelName` and `bondKey`. `BondKeyService.reconcileBindListCredential` (0x817334) writes keys from the list into the local store. Confirmed. That the server fills `deviceInfo.bondKey` for bound glasses, and that `btMac` there is the classic address and `bluetoothMac` the LE one, is Inferred.

The local store (`device_bond_keys`) keys records as `<consumerId>|SN:<sn>` and `<consumerId>|MAC:<mac>` (`_deviceIdentityKeys` 0x7d3b1c, `_saveBondKey` 0x7d5ea4). Confirmed. `bond-key --from-account` writes `<consumerId>|MAC:<classic MAC>`; which MAC the app uses in that key is Inferred.

## What the client does

`bond-key --from-account EMAIL --glasses MAC_OR_NAME` prompts for the password, signs in, reads bindlist, and uses `deviceInfo.bondKey` if the account already lists one for that MAC (no server change). Otherwise it calls bindByBtMac and checks the reply as the app does. A Bluetooth name such as `Halliday-G2-06AE` is matched against the last two bytes of the listed MACs. It never calls bind, unbind or logout. It reports `source` (`bindlist` or `bindByBtMac`) and whether the key equals the one already saved, and it does not overwrite a different saved key without `--replace`.

## Fragility

- The phone headers copy app 1.2.0/200 on a Pixel. A server-side minimum app version would refuse them; the client code read here does not handle such a refusal. Inferred.
- No certificate pinning and no captcha anywhere in the sign-in path. Confirmed. Rate limits exist (codes 10102, 10103). Confirmed.
- The password key and the endpoints are fixed in the app build; a later app version may change them.
- bindByBtMac on glasses that are not bonded yet leaves a pre-binding that the app would finish with `bind` or undo with `unbindByBtMac`. Inferred.
