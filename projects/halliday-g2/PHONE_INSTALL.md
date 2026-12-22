# Installing the Glassly module on Halliday G2 from the phone

Status: the drivers use it on both platforms, and it has not run against glasses yet. Sections 1 to 5 describe the installer as built; sections 6 to 8 are the original design notes, and the code is the authority where they differ.

The patcher works from the startup script it finds, so it is not tied to a build. The module is: `glassly.o` holds addresses traced for build 2279 and does nothing on any other build. [firmware/catalog.json](../../firmware/README.md) therefore offers it only for 1.2.0.202610232100. To support another build, trace and build a module for it, upload that file and add an entry; the app needs no change. Removing the module is offered on every build.

## 1. What the phone does

The phone does what `glassly-flash-tool` does on a Mac (`halliday_cfw.install_hook` / `remove_hook`), step for step. It has no separate backup step: it keeps only the sectors it overwrites. On build 2279 it recomputes the stock image from the partition and proves it by its SHA-256. On any other build the originals come from the first backup it saved for that firmware version, or from the copy of the startup script that the install leaves on the glasses as `/data/glassly.rcs`.

The building blocks are pure and platform-identical:

| Piece | iOS (`ios/Source/sgcs/`) | Android (`.../sgcs/`) |
| --- | --- | --- |
| AP image patcher, a port of `halliday_hook.py` plus its inverse | `HallidayG2Hook.swift` | `HallidayG2Hook.kt` |
| Passive-mode FTP client over an abstract socket | `HallidayG2Ftp.swift` | `HallidayG2Ftp.kt` |
| Install/uninstall orchestration over abstract link, Wi-Fi join, FTP network and backup store | `HallidayG2Installer.swift` | `HallidayG2Installer.kt` |

## 2. Step sequence and failure handling

`HallidayG2Installer.install(info)`, where `info` is the device info the driver already has from the handshake:

| # | Step | Checked | On failure |
| --- | --- | --- | --- |
| 0 | Gate, before any request | model `Oasis`, a serial, battery >= 50 (install only) | `notHalliday`, `noSerial`, or `lowBattery` with the level. Nothing has been sent. |
| 1 | BLE `wifi_start` (3/1, flags 0x40, 20 s) | reply has `ssid` (<= 32) and `passwd` (8..63), no control characters | `unusableReply(key)` |
| 2 | BLE `wifi_status` (3/0) up to 40 times, 1 s apart | `mode == "ap"`, `status == "started"` | `accessPointNotStarted` |
| 3 | BLE `ftp_start` (3/5, flags 0x46, payload `fs`, 20 s) | `user == "fs"`, `passwd` (<= 128) | `ftpAccount(user)` |
| 4 | Join the access point | the join hands back a socket factory bound to that Wi-Fi | the join implementation's error |
| 5 | FTP sign-in | greeting 220, `USER fs` 331, `PASS` 230, `TYPE I` 2xx | `signIn(detail)` |
| 6 | `LIST /dev` | `ap` listed once, with a size from 1 to 16 MiB | `listing(name)`, or `noApPartition` |
| 7 | `RETR /dev/ap` twice, the full partition | both reads are exactly the listed size and identical | `shortReads` / `readsDiffer`. A dropped connection gets a fresh session, up to 3 attempts per read (`readFailed`). |
| 8 | Trace to stock | `stockImage(from:)` puts back the stock rcS (current or first hook) and the six stock strings wherever the Glassly bytes are, then on 2279 the first 6,126,500 bytes must hash to `653dd00d…a18d`. On another build the saved backup or `/data/glassly.rcs` supplies the original script, accepted only when hooking it gives exactly the installed one, and a script that is not the known one must parse as one the hook can extend. | `notStock`, naming the SHA-256 seen, the partition size and the About label; `rcsUnknown` or `rcsNoRoom` for a script it cannot extend. Nothing written. |
| 9 | Target and the Mac's mixed check | `target = glasslyImage(stock)`; every sector that differs from stock equals the target or the first-hook image | `mixed`. Nothing written. |
| 10 | Back up | the current bytes of every sector that will change are saved, with the serial and the SHA-256 of the whole read | `backupFailed`. Nothing written. Skipped when no sector changes. |
| 11 | On a build other than 2279, store the original startup script as `/data/glassly.rcs` unless it is there already. Store `/data/glassly.sh`, `/data/glassly.load`, `/data/glassly.o` | each `STOR` answers 226 and a `RETR` of it (limit size+1) equals what was sent | `storeRefused` / `storeMismatch` |
| 12 | Already installed? | `current == target` | returns `sectors: []`, state `installed` |
| 13 | `DELE /data/glassly.boot` | a 550 (no marker) is fine | |
| 14 | For each changed 8 KiB sector, in ascending order: `REST <offset>` + `STOR /dev/ap` with that sector, then read the whole partition twice | the readback equals the image with this sector changed | If the readback still equals the image before the write: `sectorNotTaken` (rerun resumes, see below). Otherwise the sector's previous contents are written back and read back twice: `sectorRestored` if that verifies, `sectorUnrecoverable` if not. |
| 15 | Always, on success or failure | | `QUIT`, BLE `ftp_stop` (3/6) and `wifi_stop` (3/2), errors ignored, then leave the Wi-Fi |

`uninstall(info)` runs steps 1–7, then recomputes stock from the read. When a sector is neither stock nor Glassly (an interrupted write whose restore did not verify), it lays each saved backup for this serial over the read, newest first, and takes the first that traces to the stock digest. It backs up the sectors it will change and writes stock back with the same per-sector loop. It deletes `/data/glassly.o` first, so a module that takes the glasses down stops loading even if the rest fails. On a build other than 2279, if neither the phone nor the glasses hold a usable copy of the original script, it restores the texts, also deletes `/data/glassly.sh`, and leaves the hook with nothing to start (state `idleHook`). A later install works as usual.

Resume needs no extra state. Rerunning install after any interruption reads the partition again. Sectors already written equal the target, the mixed check accepts them, and only the rest are written. A test drops the third write and then reruns.

## 3. FTP transcript

One sector write, in the order Python ftplib used on the hardware-verified path (`→` sent, `←` received):

```
connect 192.168.4.1:21             ← 220 …
→ USER fs                          ← 331 …
→ PASS <passwd from ftp_start>     ← 230 …
→ TYPE I                           ← 200 …
→ PASV                             ← 227 Entering Passive Mode (192,168,4,1,p1,p2)
   connect the data socket to 192.168.4.1 (the control host), port p1*256+p2
→ REST 1548288                     ← 320 Restart position ready   (any 3xx accepted)
→ STOR /dev/ap                     ← 150 …
   8192 bytes as sixteen 512-byte writes, then close the data socket
                                   ← 226 Transfer complete
→ QUIT                             ← 221 …   (always after a partition write)
```

A read is the same sign-in, then `PASV`, data connect, `RETR /dev/ap` (← 150), data until EOF, ← 226. `LIST /dev` and `LIST <dir>` work the same way. `DELE /data/glassly.boot` answers 250, or 550 when there is no marker, and the client then ends that session.

Session rules, enforced by the client and by the fake server in the tests:

- After any `REST`, after any 550, after every partition write, and after a ranged read that stops early, the session ends (`QUIT`, close). The next operation signs in again. The server keeps the REST offset for later transfers, and after a 550 it resets the next command.
- Partition writes use `REST` > 0 and `STOR`, in 512-byte writes. Offset 0 is refused before anything is sent, and `store(path:)` refuses `/dev/` paths.
- File writes (`store`) use a plain `STOR` in 8192-byte writes, as `storbinary` did, and then a read back.
- Reads are `RETR` with a limit, retried on a dropped connection or a 4xx reply. A 5xx reply is `refused` and is not retried. `read(path, offset:, length:)` (REST + RETR, stops after `length`) exists and is tested, but the installer does not use it yet (see §8).

## 4. What is verified when

- Identity: before any request (step 0).
- On 2279, that the AP is stock or Glassly-on-stock: the SHA-256 of the reconstructed first 6,126,500 bytes, before any write (step 8). No digest is known for other builds.
- Read stability: every AP read is two reads that must be identical.
- Each sector: a full two-read readback against the exact expected image, so a write that touched any other byte fails too.
- `/data` files: read back byte for byte.
- After a restart, the module itself: see §6, item 6.

## 5. What is stored for recovery

The protocol is `HallidayG2BackupStore` (real implementation to write, §6). It saves before any sector write and returns only once the data is durable.

- Location: `<Documents>/halliday-g2/<serial>/<UTC stamp>-<install|uninstall>/` on iOS, `filesDir/halliday-g2/<serial>/…` on Android. Leave it in the user's device backup (do not set `isExcludedFromBackup`).
- Contents: `manifest.json` (`serial`, `apSha256` of the whole read, `apSize`, operation, app version, build/firmware reported, a list of `{offset, sha256}`) and one `0x<offset>.bin` per sector (8192 bytes). `fsync` the files before returning.
- Backups are never deleted automatically. `backups(serial:)` returns them oldest first. Uninstall uses them only when the partition cannot be traced to stock directly.
- On 2279 the stock image needs no copy on the phone: any partition holding stock or Glassly bytes in the Glassly regions reconstructs to it exactly, and the digest proves it.

## 6. Integration points (wiring pass)

### Bluetooth link adapter (`HallidayG2InstallLink`)

- iOS: `HallidayG2Session.request(_:now:completion:)` already queues post-handshake requests and keeps the heartbeat running. It needs a per-request timeout, because `wifi_start` and `ftp_start` take up to 20 s and `requestTimeout` is 10. The adapter (new file `HallidayG2InstallLink.swift`, `@MainActor`) wraps it in `withCheckedThrowingContinuation`. `.acknowledged(packet)` becomes `HallidayG2Protocol.jsonReply(packet)`, or `[:]` when `dataType != 7`. `.refused(code)`, `.timedOut` and `.unavailable` become errors that say which request and what to do ("Restart the glasses and try again").
- Android: `HallidayG2Session.exchange(outgoing, onReply)`, with the same timeout change. The adapter uses `suspendCancellableCoroutine` and parses `Reply.payload` as a `JSONObject` when it is non-empty.
- Heartbeats: the existing 4 s heartbeat keeps the BLE session up during the transfer, so nothing new is needed. The driver must not tear the link down on Wi-Fi changes.

### Wi-Fi join (`HallidayG2WifiJoin`) and sockets (`HallidayFtpNetwork` / `HallidayFtpSocket`)

- iOS: new `HallidayG2WifiJoinApple.swift`.
  - Join with `NEHotspotConfiguration(ssid:passphrase:isWEP: false)`, `joinOnce = true`, applied through `NEHotspotConfigurationManager.shared.apply`. Treat `alreadyAssociated` as success and remove a stale saved configuration first. `AppleMediaJoinPlatform` already does this for Meta glasses.
  - After `apply` succeeds, poll a TCP connect to `192.168.4.1:21` for up to 30 s before declaring the join done, because `apply` can succeed before association.
  - Sockets: `NWConnection` to `192.168.4.1` with `NWParameters.tcp`, `requiredInterfaceType = .wifi`, `prohibitExpensivePaths = true`, and `noDelay`. Without `.wifi`, a phone whose default route is cellular (the AP has no internet) sends the connection to the wrong interface. `TransferTCPDialer.parameters(for:)` shows the pattern, but it is iOS 17-gated and the SDK targets 15.1, so write a small NWConnection wrapper.
  - Every read and connect times out at 20 s (the Mac's `timeout=20`).
  - `leave` calls `removeConfiguration(forSSID:)`.
  - The `joinOnce` configuration is dropped when the app goes to the background. The flash screen already holds keep-awake and blocks navigation, so the user must stay in the app during install. Say so in the confirmation text.
- Android: new `HallidayG2WifiJoinAndroid.kt`.
  - `WifiNetworkSpecifier.Builder().setSsid(ssid).setWpa2Passphrase(pw)`, in a `NetworkRequest` with `TRANSPORT_WIFI` and with `NET_CAPABILITY_INTERNET` removed, passed to `ConnectivityManager.requestNetwork`. Reuse `AndroidMediaJoinPlatform.request()`, which also waits for `ScopedNetworkReadiness`.
  - Sockets come from `network.socketFactory.createSocket()`, connected with a 20 s timeout and `soTimeout = 20 s`. Reads go through a 64 KiB buffer, and `write` is `outputStream.write` + `flush`.
  - Never `bindProcessToNetwork`: the app's cloud traffic must stay on the default network.
  - `leave` calls `unregisterNetworkCallback`.
  - API 29+ only. `minSdk` is 28, so on 28 refuse with "Installing the Glassly module needs Android 10 or later."
  - The system shows its "connect to device" dialog every time. The progress message for `joiningWifi` should say to accept it.

### Driver

- iOS `HallidayG2` (`HallidayG2.swift`), as an extension in a new file `HallidayG2Firmware.swift`, conforms to `FirmwareFlashable`.
  - `availableFirmwareArtifacts()` returns two entries. `glassly-cfw` is "Glassly module", with version `module r<N>`, `fileName: glassly.o`, and the pinned `sha256`/`size`. `stock` is "Stock firmware (remove the Glassly module)", version `2279`. This reuses the `FirmwareTarget` union (`"stock" | "glassly-cfw"`) and the whole JS flow unchanged.
  - `startFirmwareFlash(target:)` stops scene rendering (`renderFrames`) and the mic, and builds a `HallidayG2Installer` with the link adapter, Wi-Fi join and file store.
  - It maps each `Step` to `Bridge.sendTypedMessage("firmware_flash_progress", {message, progress: step.fraction, done: false, ok: true})`. Errors become a final `{done: true, ok: false, message: errorDescription}` event and are rethrown.
  - On install success it sends BLE reboot (business 1, command 13: `CmdReboot`, seen restarting healthy glasses in under a minute). It waits up to 30 s for the link to drop and up to 180 s for it to return, then up to 90 s more for a module status indication (`onModule`, `{"glassly":"1",…}`). The loader runs `insmod` 45 s after startup. The final event is `"Glassly module running"`, or a message saying the glasses restarted without the module and to remove it from the same screen.
  - Uninstall finishes the same way, but succeeds when no module status arrives within 90 s.
  - The result is `{ok, target, version, sha256}`.
- Android `HallidayG2` (`HallidayG2.kt`) implements `FirmwareFlashable` the same way, in `HallidayG2Firmware.kt`. It runs the installer on `Dispatchers.IO`, because the FTP client blocks. The cleanup (`ftp_stop`, `wifi_stop`, leave) runs under `withContext(NonCancellable)`.
- `DeviceManager.startFirmwareFlash` on both platforms already dispatches to any `FirmwareFlashable` SGC, so it needs no change.
- Module bundling, the same pattern as Nimo (replaced: the app now downloads the module like every other image):
  - iOS `ios/Source/Resources/HallidayG2Module/glassly.o` + `README.md`, added to `Package.swift` (`.copy("Resources/HallidayG2Module")`) and the podspec (`'BluetoothSDKHallidayG2Module' => [...]`).
  - Android `android/src/main/assets/HallidayG2Module/glassly.o`, with the README as a symlink.
  - A `HallidayG2ModuleCatalog` on both platforms pins `sha256` and `size`, like `NimoFirmwareCatalog`. The flash tool's current `glassly.o` is 5,112 bytes, `ef2463b5…bb2b`; it changed after the 2026-12-08 hardware run (4,444 bytes then). Bundle only a build that has been loaded on the developer pair, per the flash tool's rule "Only hardware-verified images ship".

### JS and UI (super mode only)

- `mobile/src/components/settings/GlassesSettingsGroup.tsx`: show the Custom firmware row when `features?.hasCustomFirmware || (superMode && model === DeviceTypes.HALLIDAY_G2)`. Do not flip `hasCustomFirmware` in `capabilities/halliday-g2.ts`: it also turns on the scene canvas, the volume gate, page eligibility and the connect logo for that model.
- `custom-firmware.tsx` and `useFirmwareFlash.ts` work as they are: they list the two artifacts, confirm, flash, and show progress. Add a Halliday-specific confirmation message (i18n key, all locales, `check-i18n`) that says:
  - only build 2279 is supported;
  - the phone joins the glasses Wi-Fi for 2 to 4 minutes, must stay in the app, and must be near the glasses with them charged above 50%;
  - a backup of the changed parts is kept on the phone.
- The pairing-time flash offer (`pairing/success.tsx`) keys on `hasCustomFirmware` and stays off for Halliday.
- `FirmwareFlashReport` already reports failures with the message.

### Entitlements, permissions and copy

- iOS: `com.apple.developer.networking.HotspotConfiguration` is already in `mobile/app.config.ts`, and Meta glasses use it. Confirm the App ID in the developer portal has Hotspot capability enabled (it must, for Meta sync to work).
- iOS: `NSLocalNetworkUsageDescription` exists but names only Mentra Live. Change it to cover glasses generally, for example "Glassly uses your local network to exchange photos, media and verified software updates with your glasses." That is UI copy, so update every doc that quotes it in the same change. Connecting to `192.168.4.1` triggers the Local Network prompt the first time. If the user declines, the connect fails, and the join step must map that to "Allow Local Network access for Glassly in Settings, then try again."
- Android: `CHANGE_WIFI_STATE`, `CHANGE_NETWORK_STATE`, `ACCESS_WIFI_STATE`, `NEARBY_WIFI_DEVICES` and `ACCESS_FINE_LOCATION` are already declared. `WifiNetworkSpecifier` needs location on API 29–32 and `NEARBY_WIFI_DEVICES` on 33+, so request at runtime before the join.
- Docs: add the Halliday G2 row ("Glassly module install: iOS and Android, super mode") to `docs/agents/glasses/` for Halliday, per AGENTS.md.

## 7. Choices that differ from the Mac tool, and why

1. **No full backup.** The Mac reads all 16 partitions into a backup folder first. The phone only needs `/dev/ap`, read twice, plus the sectors it overwrites. The stock image is recomputable from any stock-or-Glassly AP read and pinned by its digest, so the safety property (a verified way back) is kept without a 30 MB backup.
2. **The inverse (`stockImage(from:)`)** replaces the Mac's "load the stock backup of these glasses". It is no weaker: every byte outside the Glassly regions must hash to the pinned stock image.
3. **`/data/glassly.dev` is not written.** It turns on the developer command loop in `glassly.sh` (FTP-dropped shell scripts). The phone writes `glassly.sh` byte-identical to the Mac's, so both tools leave the same files apart from that switch. Owner decision: confirm users should not get the developer loop.
4. **Uninstall writes stock over a sector that matches nothing** when a saved backup of these glasses explains it and the result hashes to stock. The Mac's `unhook` refuses in that state, although its own error message tells the user to run it. Within a sector, uninstall also accepts a mix of hooked and stock strings that the per-sector mixed check would refuse.
5. **Access point stop always runs**, even when `wifi_start` failed part way. The Mac skips `stop_services` if `access_point()` raises.
6. **After install, the phone restarts the glasses over BLE (1/13)** and waits for the module's status indication. The Mac tells the user to restart them.

## 8. Only hardware can verify

- That the phone joins the `Halliday-G2-xxxx` AP:
  - iOS: `NEHotspotConfiguration` with WPA2, the AP's DHCP lease, the Local Network prompt, and `requiredInterfaceType = .wifi` while cellular is up.
  - Android: the `WifiNetworkSpecifier` dialog on the target devices, and `socketFactory` routing.
- Throughput and timing. A full `/dev/ap` read is about 6.8 MB (Mac: about 75 s for every partition, about 30 MB). Install does 2 + 2 per sector + file readbacks, about 12 full reads for 5 sectors. Estimate 3 to 5 minutes on a phone, and confirm. If it is too slow, measure a ranged per-sector readback (`read(path, offset:, length:)`) on the developer pair first. How this server handles a RETR closed early has not been observed; the client ends the session after one.
- That the 20 s BLE timeouts and the 40-poll AP wait are enough from a phone, whose BLE timing differs from the Mac's.
- That the BLE session (heartbeats) survives the phone switching Wi-Fi. The iOS Bluetooth stack and Wi-Fi share a radio on some phones.
- The 512-byte partition writes from a phone's TCP stack. Segmentation differs from macOS, and the Mac's first 8 KiB `STOR` attempts were reset by the server (the cause turned out to be the DELE/550 reset, but chunking has only been proven from the Mac).
- BLE 1/13 reboot right after install, and the module's status indication arriving after the 45 s load delay.
- Background behaviour: what happens to `joinOnce` and the sockets if the user locks the phone mid-write. The recovery path is then rerun install (resume) or uninstall.
- The whole flow once on the developer pair: install, restart, module status, uninstall, restart, stock label. Do that before the super-mode entry ships, and record it in the flash tool's `projects/halliday-g2/README.md`.

## 9. Tests in this pass

- Shared vectors in `mobile/modules/bluetooth-sdk/test-vectors/halliday/`, generated from the flash tool's Python by `/tmp/halliday-installer/gen_vectors.py`:
  - `ap-hook.json`: the synthetic stock-sized AP built as `tests/test_halliday_cfw.py` builds it, given as a recipe; hooked/stock rcS; classify; install/uninstall sectors and result digests; refusals.
  - `module-files.json`: the `/data` scripts byte for byte.
  - `install-requests.json`: the five BLE requests.
  - `ftp.json`: the partition listing and PASV parsing.
- Both platforms replay them (`HallidayInstallVectorTests.swift`, `HallidayInstallVectorTest.kt`), and both coverage tests pass.
- FTP client tests against a scripted fake of the build 2279 server, which keeps REST per session and resets the session after a 550. They cover:
  - sign-in;
  - REST then write, followed by a fresh session;
  - 512-byte pieces;
  - the 550 write refusal message;
  - DELE of a missing file;
  - dropped read retry and give-up;
  - refused read not retried;
  - ranged read;
  - store and read back;
  - refusing `/dev` stores and offset 0.
- Installer tests:
  - happy path;
  - backup failure writes nothing;
  - build 2280 refused before any request;
  - low battery;
  - non-stock AP refused, naming its digest;
  - already installed;
  - verify mismatch, then restore;
  - restore that does not verify;
  - dropped write, then resume on rerun;
  - uninstall;
  - uninstall of stock;
  - uninstall repairing a garbled sector from the phone's backup, and refusing without one;
  - AP never starting;
  - FTP opened for another account.
