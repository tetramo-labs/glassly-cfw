# Halliday Android 1.2.0 static analysis

The captured retail APK contains the bonding and local-file OTA implementation needed for a development updater. A tester APK is not a prerequisite. The local-file path reads the selected ZIP, calculates its CRC32 and invokes the same transport service used by the normal updater. Device acceptance of the changed firmware remains a hardware question.

## Inputs and recovered code

The input is `com.halliday.oasis` version 1.2.0, versionCode 200, ARM64. SHA-256 values are pinned in [the builder](scripts/build_companion.py). REA identified snapshot `ace654289f5abc240509fc941453ebc5`; Blutter identified Dart 3.12.2 and successfully loaded that snapshot using a matching Dart runtime.

Local, ignored evidence lives in `captures/static-1.2.0/`:

| Artifact | Coverage |
| --- | --- |
| `apktool/` | Manifest, resources and all 3,402 smali classes from the base DEX |
| `jadx/` | 3,234 Java files, with 39 reported decompilation errors; smali remains available for those methods |
| `aot/asm/` | 1,923 named Dart modules and 23,308 function records, including 580 application modules under `moody/` |
| `aot/pp.txt`, `aot/objs.txt` | Object-pool references and nested object descriptions |
| `halliday-function-index.json` | Function signatures, virtual addresses, sizes and module paths |
| `halliday-rea-aot.json` | REA artifact identity and static inspection evidence |
| `halliday-blutter-build.log` | Analyzer build and execution log |
| `halliday-patch-verification.json` | Independent disassembly and isolated ARM64 execution checks |

The `.dart` files in the analyzer output are annotated ARM64 disassembly, not recovered compilable Dart source. Two Blutter analysis warnings concern parameter interpretation in `just_audio` at `0x5b1f5c` and `protobuf` at `0x7745d0`. Neither is a modified function. Complete recovery of the original source project is not claimed.

Tool provenance:

- REA checkout `d48e472fa6a664cacbb400560e673533005795ce` at `~/dev/rea`.
- [Blutter](https://github.com/worawit/blutter) checkout `4a60ac648bf448c5a7596437243bcd0b9376fdf0`.
- Apktool 3.0.3, Android build-tools 36.0.0, OpenJDK 21.

## Bonding handshake

`HallidayBleTransport.negotiateVersion` at `0x7d28cc` sends business 0, command 0, flags 0. It requires an ACK message type before proceeding.

`buildCmdBondPayload` at `0x7d5754` constructs this JSON shape:

```json
{
  "uuid": "<existing server-issued bond key>",
  "type": "android",
  "model": "android-<Platform.operatingSystemVersion>",
  "timestamp": 1700000000000,
  "timeZoneOffsetInMinutes": -480
}
```

The timestamp is current UTC epoch milliseconds and the offset is the phone's local time-zone offset in minutes. The initializer encodes this as UTF-8 JSON and sends business 0, command 1, flags 7, with a ten-second timeout at `0x7b6ffc–0x7b7010`. Device information is requested after version and bond readiness.

`BondKeyStorage.recordsJson` at `0x79ac50` reads `device_bond_keys` from the app's key-value store, with legacy MMKV fallbacks `device_bond_key_records_v1` and `device_bind_token_records_v1`. `BondKeyService.resolveForDevice` at `0x7d595c` resolves a credential for device identities. `isValidServerIssuedBondKey` at `0x5e0238` checks the `1:UUID` format using the regular expression at `0x5e02b8`. Format validity alone does not make a credential valid on the glasses. The development APK retains these implementations and their existing credential handling.

This explains why a BLE connection and version ACK alone did not reproduce the paired phone's ready state. The meaning of the earlier device-info NCK `0x19` has not been established merely by this handshake discovery.

## Wire format and OTA sequence

`HallidayPacket.encode` at `0x61504c` and `decode` at `0x7c3b9c` establish the packet format. [The Python codec](../../glassly_flasher/devices/halliday_protocol.py) implements the recovered control frames without opening a hardware connection.

| Offset | Meaning |
| --- | --- |
| 0–1 | ASCII `BF` |
| 2 | Sum of bytes from offset 3 through the payload, modulo 256 |
| 3 | Version/header byte, `0x14` in the captured session |
| 4 | Request/session ID |
| 5 | Channel/header byte, `0x14` in the captured session |
| 6 | `(business << 5) | command` |
| 7 | Flags; message type is `(flags >> 4) & 3`, data type is `flags & 15` |
| 8 onward | Scalar data, or a two-byte big-endian length followed by data for types 5 and above |

Scalar types 0–4 have lengths 0, 1, 2, 4 and 8. Message types 1, 2 and 3 identify ACK, NCK and indication packets. The codec accepts complete packets; it is not a fragmented-notification reassembler.

After the app has established the bond and acquired its OTA operation guard:

| Stage | Business / command / flags | Evidence |
| --- | --- | --- |
| Announce OTA ZIP basename | 2 / 0 / `0x46` | `requestCmdOtaStart`, `0x919de4` |
| Start Wi-Fi AP | 3 / 1 / `0x40` | `requestWifiAP`, `0x940b7c` |
| Poll AP state | 3 / 0 / `0x00` | `requestWifiStatus`, `0x937b48` |
| Start FTP for scene `ota` | 3 / 5 / `0x46` | `requestFtpServer`, `0x929638` |
| Connect phone to returned AP | Android `WifiNetworkSpecifier` | Decompiled `s7/o.java`, `s7/l.java` |
| Transfer ZIP and verify remote size | Passive FTP | `_uploadFileToFtp`, `0x91ebc0`, and captured update |
| Finalize using whole-ZIP CRC32, big-endian | 2 / 1 / `0x43` | `requestOtaStop`, `0x9177a0` |
| Stop FTP / Wi-Fi as appropriate | 3 / 6 / `0x40`; 3 / 2 / `0x40` | `0x9181bc`, `0x917fe4` |
| Confirm reboot and result | OTA indications and device info | Captured successful 2089 → 2279 update |

`FirmwareOtaTransportService.run` at `0x914a50` calls `_runTransfer` at `0x915028`. That function selects the device-negotiated Wi-Fi/FTP or BLE transport. `_prepareFirmwareWifiFtpServer` at `0x93fba0` starts Wi-Fi, waits for AP state, then starts FTP for the current firmware path. It has a separate legacy branch for positive version codes at or below `0x500`; build 2279 takes the explicit Wi-Fi-start path. SSID and FTP credentials come from device responses and must not be hard-coded from the private capture.

The native Android connector requests the AP network without the internet capability and binds app traffic to the returned network. The companion therefore performs the Wi-Fi hop on the phone, leaving the Mac's network available.

The normal downloader has a server-offer SHA-256 comparison at `_computeFileSha256` (`0x91079c`) and `_normalizeCheckCode` (`0x911030`). The local-file path does not call that downloader. This does not prove that the device ignores ZIP signatures or accepts a development signer.

## Development APK patch

The builder changes 33 bytes of `libapp.so` across five instruction ranges. All non-signing ZIP entries outside that library are compared byte-for-byte against the captured APK set.

| Address | Change |
| --- | --- |
| `0xafd2e4` | The Device settings firmware action loads the registered `/engineering/device/ota/loop` route from object-pool entry `0x279c0` |
| `0x9af100` | Once firmware A is present, skip the requirement for firmware B; repurpose the unreachable B-check instructions as a tail-call trampoline to `stopLoop` |
| `0x9c3270` | Choose firmware A for the attempt |
| `0x9b3ebc` | After successful result handling, call the stop trampoline instead of scheduling the next round |
| `0x9c4988` | After recording failure details, call the stop trampoline and return without scheduling a retry |

The trampoline loads the existing default-argument descriptor at object-pool offset `0x90` and branches to `stopLoop` at `0x9afeac`. Calls retain their original instruction addresses and return PCs, preserving the locations used by Dart safepoint metadata. No new allocating call site is inserted. The normal handshake, battery check, transfer logic, ZIP bytes, CRC generation and result handling remain in the existing code. Transport-level retries within one attempt remain stock behavior.

`_runNextLoop` reads the selected file at `0x9af958`, calculates CRC32 at `0x9afa10` and enters OTA at `0x9afbd0`. `startOtaInteraction` calls `FirmwareOtaTransportService.run` at `0x9bd3b8`. The local selector normalizes the filename to an `ota_` prefix and `.zip` suffix. Only firmware A is used by the development patch; the engineering page still displays its original A/B controls and wording.

Build from the project directory, with `JAVA_HOME` pointing to OpenJDK 21:

```sh
python3 scripts/build_companion.py captures/apk-1.2.0 captures/companion-local-ota-1.2.0 \
  captures/local-dev-signing/glassly-dev.p12 captures/local-dev-signing/store.pass \
  --build-tools "$HOME/Library/Android/sdk/build-tools/36.0.0"
```

Choose a fresh output directory for subsequent builds. The builder refuses any input APK or native library with a different hash. It strips obsolete signing metadata, aligns native libraries for 16 KiB pages, signs all three splits with the supplied development identity, verifies each APK and writes `patch-manifest.json`. It never installs an APK.

The current output is `captures/companion-local-ota-1.2.0/`. Patched `libapp.so` SHA-256 is `b5ad651c99c7322579cc0952504eebb88584779cf95dcd038e38b569e41150cf`.

To repeat the offline instruction checks in a Python environment with `capstone` and `unicorn` installed:

```sh
python3 scripts/verify_companion_patch.py \
  captures/apk-1.2.0/split_config.arm64_v8a.apk \
  captures/companion-local-ota-1.2.0/split_config.arm64_v8a.apk
```

These checks execute the changed ARM64 fragments with synthetic registers and object-pool pointers. They verify route selection, file-A selection, argument registers, preserved call return PCs, and stopping instead of scheduling another round. They do not execute the complete Dart VM, app UI or firmware.

All three APKs pass APK Signature Scheme v3 verification and alignment checks. The development signature differs from the vendor app. The static-analysis task did not install the APK or transfer firmware.

## Pixel installation verification

The APK set was installed on the rooted Pixel 9 Pro on 2026-11-23 after backing up both credential-encrypted and device-encrypted app directories. The vendor package was replaced, data ownership and SELinux labels restored, and previously granted runtime permissions restored. The first launch exited through the Play installer check because ADB was the recorded installer. Reinstalling the same development-signed splits with `adb install-multiple -r -i com.android.vending` resolved that startup failure. All three installed APK hashes match the build manifest.

The app remained running with its restored account and Halliday glasses entry. The initial launch occurred while the glasses were disconnected. Backups, startup logs, screenshots and `result.json` are retained under `captures/install-20261124T012801Z/`.


## Development-pair live transfer, 2026-11-23

After the glasses powered on, the patched companion completed CmdVersion and CmdBond using its restored local credential and reported the session ready at 17:44:31 PST. The redirected firmware action opened the local updater. File A alone was sufficient to start an attempt.

The package was `captures/patched-2279/glassly-development-2279.zip`, SHA-256 `4d08f709aacfd2d84d0c035829afbb6f1984781be3209d1a483aab52efc091df`, 7,224,695 bytes, CRC32 `c91ff832`. Offline comparison confirmed that all seven payloads matched the captured stock package except the 16-byte About label in `nuttx_ap.bin` at `0x184d24`: `Halliday Glasses` became `Glassly G2 (CFW)`, preserving its terminating NUL. The development signature verified against its local key, and the phone copy matched the archive hash.

The first attempt opened the glasses AP and FTP server, then stopped with `ap_connect_permission_denied_location` before transferring any bytes. It sent CmdOtaCancel, stopped FTP/Wi-Fi, and stopped the patched loop after recording one failure. Granting the companion coarse and fine location permissions enabled Wi-Fi discovery on the second attempt. The Android storage provider exposed the ADB-copied ZIP immediately; the Downloads provider did not list it.

The second attempt used the normal companion transport:

| Phone time (PST) | Observation |
| --- | --- |
| 17:54:04.895 | CmdOtaStart ACK, transport 0 |
| 17:54:06.801 | FTP-start success indication |
| 17:54:24.067 | Pixel bound to the glasses network on `wlan1`, address `192.168.4.100`; FTP reachable at `192.168.4.1:21` |
| 17:54:36.250 | FTP `226 Transfer complete` |
| 17:54:36.265 | Remote SIZE and local size both 7,224,695 |
| 17:54:41.513 | CmdOtaStop ACK for CRC32 `c91ff832`, request ID 231 |
| 17:54:41.559 | OTA status indication 0, rebooting |
| 17:54:55.451 | Post-reboot protocol greeting ACK |
| 17:55:05.464 | Post-reboot CmdBond timed out |
| 17:59:35.434 | After restarting the companion, version and bond ACKs restored session readiness |
| 17:59:35.819 | Fresh device info reported build 2279, firmware `1.2.0.202610232100` |
| 17:59:36.939 | OTA business 2 / command 6 indication, payload `02`: update failed |

The transfer, finalization and terminal status are confirmed by both app logs and the captured BLE exchange. `_handleOtaStatusNotify` at `0x9b29b0` handles 0 as rebooting, 1 as success, and other values as failure; `_otaStatusDesc` at `0x9bab78` labels 2 `UPGRADE_FAILED`. The device-side cause is undetermined: this result alone does not distinguish signature rejection, archive validation, or another installer failure. The glasses reconnected and reported battery 100%, but the changed About label has not been verified. Keep this failed test image out of the consumer firmware bundle.

The first post-reboot connection exposed a separate MTU problem: the app logged a 157-byte bond payload and an MTU-ready value of 509, while HCI showed a 20-byte write and no fresh Exchange MTU transaction on that connection. The greeting still succeeded because it fits in 20 bytes. Restarting the companion allowed its reconnect flow to complete the bond and receive the pending terminal OTA result. A future standalone flasher must establish the effective MTU for each connection and handle packet fragmentation; a greeting ACK alone is insufficient readiness evidence.

Private evidence, including HCI captures, app logs, UI screenshots, `package-preflight.json`, `ota-control-events.json` and `result.json`, is retained under `captures/development-live-20261124T0134Z/`. The directory name predates the actual capture start; use event timestamps for chronology. The Mac kept its Wi-Fi connection throughout.


## Preserved vendor metadata experiment and version investigation

The comparison builder now accepts `--preserve-vendor-meta-inf`. This copies all three original `META-INF` entries and the external 4,096-byte APK signing block without changing their bytes. The stock block is at file offset 7,213,785, immediately before the central directory, and contains v2 (`0x7109871a`), v3 (`0xf05368c0`) and padding (`0x42726577`) records. The earlier development-signed rebuild omitted this external block in addition to replacing the JAR signature metadata; its failure therefore cannot isolate signer identity alone.

The resulting `captures/patched-2279/glassly-vendor-meta-block-2279.zip` has SHA-256 `c14c0e62a643c71a5f2da179be6a4d11c5f0cf4dd077ffd00a52b1a58b6ebacb`, size 7,227,962 bytes and CRC32 `ea638593`. Only the uncompressed `nuttx_ap.bin` entry differs from stock, by the exact 16-byte About-label replacement. ZIP compression and offsets are rebuilt. All other entry contents, entry order, ZIP comment, and signing-block bytes were compared against stock; ZIP member CRCs passed. No hardware transfer of this comparison package has been performed. The earlier intermediate `glassly-vendor-meta-2279.zip` retained only the `META-INF` entries and is superseded for this comparison.

The vendor manifest still contains the original SHA1 digest for `nuttx_ap.bin`; it cannot authenticate the changed image. The retained APK v2/v3 signatures also cover bytes changed by repacking and editing. Retaining signature material is a controlled comparison, not a valid vendor signature on custom code. Independent artifact checks passed, the existing development-signing mode still signed and verified successfully, and a candidate with an additional unexpected byte change was rejected before publishing output. Evidence is in `captures/patched-2279/vendor-meta-verification.json`.

Version strings found in the uncompressed stock images:

| Image | Firmware version string offset | Build text offset |
| --- | --- | --- |
| `nuttx_ap.bin` | `0x1377d8`: `1.2.0.202610232100` | `0x111fc4`: `2279 Oct 23 2026 21:03:06` |
| `nuttx_bth.bin` | `0x14f528`: `1.2.0.202610232100` | `0x18d7a3`: `#2279 Oct 23 2026 21:01:45` |
| `nuttx_apc1.bin` | `0xa3a67`: `1.2.0.202610232100` | `0xd8620`: `2279 Oct 23 2026 21:02:06` |

Additional copies appear in the NuttShell banners. These offsets identify strings, not a proven authoritative anti-rollback counter. The archive has no separate firmware-version manifest: `Manifest-Version: 1.0` and `Signature-Version: 1.0` describe signing formats. Its `ota.sh` writes and verifies partitions, without a version comparison in the script.

On the phone, `_extractBuildNoFromOtaFileName` at `0x9c30b8` reads build hints from names such as `ota_2279.zip` or `build_2279.zip`. `_selectFirmwareForLoopAttempt` at `0x9c3168` passes current build and A/B hints to `selectLoopOtaFirmware` at `0x9c34ec`, which compares equality and chooses a slot or falls back to attempt parity. It does not require the selected build to be greater than the current build. Our patch always selects A. The live transfer independently confirms the app accepted the same-build local package, and the filename `ota_ota.zip` produced `expectedBuild=0`, so no filename-derived target build was available for post-reboot confirmation.

A higher version requirement inside the glasses' installer or boot path remains unconfirmed. The version strings are unchanged in the comparison package. Renaming the archive or changing a display-version string alone would not establish that an installer version check was satisfied. The device-side acceptance checks need to be traced before deciding which version field, if any, to raise.


## Higher-version comparison: build 2280

At the owner's request, `--bump-version` now creates a separate experiment with numeric build 2280 and version `1.2.1.202611240200`. It also retains the About-label edit. The previous build 2279 comparison remains unchanged.

The numeric value was traced in the AP image before editing:

- At file offset `0x4f3ef0`, a Thumb function executes `push {r7, lr}; movw r0, #0x8e7; add r7, sp, #0; pop {r7, pc}`. Its immediate at `0x4f3ef2` supplies 2279.
- The call at `0x4e2102` takes that return value, converts it to a JSON number, and adds it under the key loaded at `0x4e2112`. Its literal at `0x4e21d0` is `0x180906d8`, the mapped address of the `build_no` string at file offset `0x1a3edc`.
- The adjacent version getter uses a literal at `0x4f3f04` of `0x18023fd4`, mapping to the version string at `0x1377d8`. Both references have the same address/file delta `0x17eec7fc`.
- A diagnostic `movw r1, #0x8e7` at `0x4f411e` supplies the value for the `build_no: 0x%x` format. The format literal at `0x4f41a0` is `0x18096115`, again matching that delta and file offset `0x1a9919`.

The two MOVW immediates become `0x8e8` (2280), without changing instruction widths or control flow. The three build-label strings listed above become `2280`; the six version strings, including NuttShell banners, become `1.2.1.202611240200`. All replacements preserve their lengths and NUL terminators. These changes cover the reported build number; they do not establish that a separate installer anti-rollback field exists or has been changed.

The output `captures/patched-2279/ota_2280_glassly_vendor.zip` is 7,227,955 bytes, SHA-256 `acae79caa66d6bdb3cb5b2ec9c6ff9b1cf108714a53eb02a7cd18df670f7b893`, CRC32 `2ee1210a`. Its filename supplies the local updater's expected-build hint of 2280. The vendor `META-INF` and APK signing block remain unchanged; their signatures still do not authenticate the edited images. The subsequent hardware attempt is recorded below; it returned OTA status 2 and did not advance the reported build.

Verification compared every uncompressed byte against an independent patch list: AP changes 30 bytes including the About label, AP-C1 changes 12 bytes, BTH changes 12 bytes, and every other entry is unchanged. ZIP CRCs pass. Capstone confirmed the altered Thumb instructions; Unicorn execution returned 2279 for the original getter and diagnostic instruction, and 2280 for both patched forms. The builder without `--bump-version` reproduced the prior comparison ZIP hash exactly. Unexpected baseline instructions or version strings were rejected for all three images. The machine-readable record is `captures/patched-2279/version-2280-verification.json`.


## Build 2280 hardware attempt, 2026-11-24

The owner requested another flash attempt after the previous evening's connection-only attempt timed out without transferring firmware. The Pixel connected to the same Oasis development pair on build 2279. The selected package was `ota_2280_glassly_vendor.zip`, SHA-256 `acae79caa66d6bdb3cb5b2ec9c6ff9b1cf108714a53eb02a7cd18df670f7b893`. The phone copy matched that hash, and the local updater recognized the filename's build hint as 2280.

| Phone time (PST) | Observation |
| --- | --- |
| 12:59:53.276 | OTA-start ACK, request ID 40, Wi-Fi transport |
| 13:00:09.814 | FTP `226 Transfer complete` |
| 13:00:09.825 | Remote and local sizes both 7,227,955 bytes |
| 13:00:15.169 | Finalization ACK, request ID 50, CRC32 `2ee1210a` |
| 13:00:15.170 | OTA status 0, prepare reboot |
| 13:00:32.713 | Greeting ACK after reboot; the following bond request reached HCI as only 20 bytes |
| 13:00:42.727 | Bond timeout; the companion was restarted to establish a fresh session |
| 13:01:31.320 | Fresh device info confirmed build 2279, firmware `1.2.0.202610232100` |

After the fresh handshake, HCI recorded business 2 / command 6 / indication type 1 with payload `02`, the app's `UPGRADE_FAILED` result. The glasses remained connected at 98% battery. This experiment therefore did not install the requested build 2280. Transfer integrity and finalization succeeded; the device-side installation failure is still not attributed to a specific check. Raising the reported build and version strings while preserving the vendor signature material did not resolve it.

Evidence is in `captures/flash-2280-20261124T205828Z/`: `result.json`, `ota-control-events.json`, package preflight, app log, HCI trace and screenshots. The Mac kept its Wi-Fi connection throughout. The capture was finalized after the terminal result and fresh device report.


## Untouched stock reinstall, 2026-11-24

The unmodified captured stock archive (SHA-256 `c256001627be789a2ccff9e9665df9cee4cbec0733c08df4d879747fe0632e2a`, 7,218,510 bytes, CRC32 `6788fd80`) was transferred through the same local updater. The phone copy matched the archive hash. App logs recorded FTP completion, matching remote size, finalization acknowledgement and reboot. After reconnecting, the attributed BLE result was status 1 (`UPGRADE_SUCCESS`), and fresh device information reported Oasis build 2279, firmware `1.2.0.202610232100`, battery 97%.

This establishes that the recorded path accepts a same-build stock reinstall. It does not isolate the check responsible for either modified-package failure. Evidence and its finalized capture manifest are under `captures/flash-stock-2279-20261124T211511Z/`. The fixed-address trace reader did not associate the pre-reconnect frames with the target; transfer/finalization claims therefore rely on app logs, while terminal status and post-reconnect identity are attributed in HCI. Do not describe this capture as a fully passing end-to-end HCI verifier result.
