# Glassly Halliday G2 CFW

Local research on Halliday G2 setup and firmware updates. The Android companion package is `com.halliday.oasis`. The first session used Halliday 1.2.0 (build 200) on a rooted Pixel 9 Pro.

## Capture

Use a phone with a working Bluetooth HCI snoop log. The collector reads it through root ADB and records companion app logcat by Android UID. The HCI log includes other Bluetooth traffic during the capture window. Keep raw sessions inside the Git-ignored `captures/` directory.

```sh
umask 077
python3 scripts/capture_hci_session.py --serial PHONE_SERIAL --output captures/SESSION
```

Choose a fresh output directory. To finish, press Ctrl-C or create a file named `STOP` in the session directory while the phone is connected. The collector takes a final snapshot and writes a SHA-256 manifest. Check `capture-events.jsonl` for errors and possible rotation gaps before interpreting an update trace.

## Mac firmware preflight

Run `./scripts/g2-preflight` to test the build 2279 About-label image offline. Use `--ota FILE` and `--image FILE` to select files. Exit 0 identifies the exact stock AP image, exit 2 identifies the exact label edit outside the stock manifest, and exit 1 indicates an input error or unexpected changes. This command reads local files only.

## Check a G2 update from the Mac

From the monorepo root, use the Glassly Flash Tool CLI. For a live check, attach the paired Android phone over USB, open the Halliday companion and enable root for ADB. The probe reads the timestamp of the last device firmware report. While the companion is on the matching glasses network, it checks the direct phone route and reads the update server's FTP greeting over that interface. The Mac keeps its current Wi-Fi connection.

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 probe --wait 120
```

Use `--serial SERIAL` to select a particular phone. Exit 0 means the NuttX FTP endpoint answered. Exit 2 means the endpoint was unavailable before the timeout. Exit 1 indicates an error. Each run prints its log path to stderr and writes a timestamped JSON Lines file under the flasher backup directory in `halliday-g2-probes/`. It flushes each sample as it runs and records completion, errors or Ctrl-C. The final JSON summary also goes to stdout. At startup the USB probe checks the phone’s Bluetooth power setting and records the timestamp and outcome of the last companion handshake for the same glasses. A historical bond acknowledgement can remain in the log after Bluetooth is turned off. The USB probe also records the companion’s last update eligibility decision and its phone-log timestamp when available. During the captured stock update, the paired companion announced the OTA, started Wi-Fi, waited for the glasses’ access point and started FTP over BLE. Its Android connector then requested the named network and bound the companion process to it. The probe observes that sequence’s Wi-Fi endpoint. Starting the probe alone does not open an OTA session.

If you choose to join the G2 access point with the Mac, start this command first. Replace `en0` with your Wi-Fi interface if different. It waits locally for three minutes, binds the probe to that interface on the expected subnet, and saves the result even while the chat is offline. Rejoin your usual Wi-Fi after the probe finishes.

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 probe --mac-interface en0 --wait 180 > /tmp/halliday-g2-probe.json
```

For a direct Bluetooth check from macOS with the Swift tools installed, pass the exact device name shown in the companion. This discovers the OTA control service, subscribes to its notification characteristic and requests the protocol greeting and device information. It exits after 25 seconds and reports the last stage reached. A firmware result requires a matching response from the named pair.

```sh
swift projects/halliday-g2/scripts/g2-ble-info.swift Halliday-G2-XXXX
```

To inspect the captured official ZIP and verify a completed BLE exchange, run the following commands. Capture verification needs TShark on PATH.

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 inspect-ota projects/halliday-g2/captures/initial-setup/ota/ota.zip
.venv/bin/python -m glassly_flasher --cli halliday-g2 verify-update projects/halliday-g2/captures/initial-setup/session/hci-001.btsnoop
```

The verifier checks the OTA filename, request/acknowledgement pairs, archive CRC32, reboot indications and a matching device identity reporting build 2279. Bluetooth records cover the control exchange. The ZIP travels over Wi-Fi. The stock FTP staging routine is available to an established update session and checks the completion reply and staged size before returning the finalization CRC. Installing the development image requires an update path on the glasses that accepts its signer.

On the development pair, the Mac connected to the G2 LE service and received the expected protocol greeting. The device-info request returned reply type `0x21` with status `0x19`. Its meaning is unconfirmed. The paired phone's stock update capture contains the full device-info response reporting build 2279. The 7,218,510-byte stock ZIP also passed a byte-for-byte loopback FTP transfer with finalization CRC32 `6788fd80`.

## App-level Bluetooth pairing

In the captured first pairing, Halliday Android 1.2.0 reports `credentialSource=serverIssued` for `CmdBond`. It marks the BLE session ready after `CmdVersion` and `CmdBond` succeed, then reads device info and synchronizes the binding with the service. On reconnect, the app reports the version acknowledgement, bond acknowledgement and ready flag separately.

REA identified the ARM64 Flutter AOT snapshot in the installed split APK. Its embedded names include `_prepareServerIssuedBondKeyBeforeBle`, `_requestAndStoreServerIssuedBondKey` and `_validateServerIssuedBondKeyForHandshake`. Those names corroborate the credential source recorded in the pairing trace. The capture establishes the phone’s enrollment; it does not establish a desktop enrollment API or the meaning of the Mac’s device-info status `0x19`.

## Recovered updater and modified companion

Static analysis of the captured retail APK recovered 3,402 smali classes and annotated ARM64 code for 23,308 functions across 1,923 Dart modules. The local-file updater is registered at `/engineering/device/ota/loop`. It reads a selected ZIP, calculates its CRC32 and calls the normal OTA transport. It does not use the server-download SHA-256 checker.

The development companion builder redirects the Device settings firmware action to that updater, requires only firmware A, always selects A, and stops after success or a handled failure. It preserves the existing bonding handshake and OTA transport. The original engineering page still shows its A/B controls. The built APK set is in the ignored `captures/companion-local-ota-1.2.0/` directory. All splits pass signature and alignment verification; the native patch also passes isolated ARM64 execution checks. The APKs are installed and running on the rooted Pixel after app-data backup and restoration. Installation required replacing the vendor-signed package and preserving its Play installer attribution. The modified app completed the existing bond handshake and opened the local updater on the development pair. It transferred the 7,224,695-byte label-only ZIP over the Pixel’s Wi-Fi connection, verified the remote size and received the CRC finalization ACK plus reboot indication. After reconnecting, the glasses returned OTA status 2 (`UPGRADE_FAILED`) and reported build 2279. The failure cause is undetermined; see the live-test record in the static-analysis document.

[Static analysis, function addresses, build commands and validation limits](STATIC_ANALYSIS.md) document the recovered handshake, Wi-Fi/FTP sequence and reproducible APK patch. The desktop codec in `glassly_flasher/devices/halliday_protocol.py` constructs the recovered commands and checks packet lengths and checksums. It is an offline component, not an automatic flasher.

## Build the development OTA

From this project directory, use a JDK with `jarsigner` on PATH. Supply an RSA signing key in a development keystore, the keystore password in a private file, and an unused output filename. The default key alias is `glassly-development`. Select a different key with `--alias`.

```sh
python3 scripts/build_dev_ota.py captures/initial-setup/ota/ota.zip \
  captures/patched-2279/nuttx_ap.bin captures/patched-2279/label-test.zip \
  captures/local-dev-signing/glassly-dev.p12 captures/local-dev-signing/store.pass
```

The builder checks the stock archive hash and the exact label edit, signs the archive with the local key, verifies the signature against that key and compares all seven payloads before publishing the output. Retail G2 acceptance of this development identity has not been demonstrated.

For a separate comparison archive that retains every vendor `META-INF` file byte-for-byte, omit signing credentials and pass `--preserve-vendor-meta-inf`:

```sh
python3 scripts/build_dev_ota.py captures/initial-setup/ota/ota.zip \
  captures/patched-2279/nuttx_ap.bin captures/patched-2279/glassly-vendor-meta-block-2279.zip \
  --preserve-vendor-meta-inf
```

This preserves the original manifest, certificate, signature file, and the 4,096-byte APK signing block outside `META-INF`. The edited AP image no longer matches the signed manifest digest; preserving these files does not produce a valid vendor signature for the modified firmware. The builder verifies the exact label edit, ZIP CRCs and equality of every other entry. This mode does not install the archive.

To build the higher-version comparison, add `--bump-version`. This raises the AP's numeric `build_no` and diagnostic value to 2280, all three build labels to 2280, and the six firmware version strings across AP, Bluetooth and Wi-Fi images to `1.2.1.202611240200`. It retains the About-label edit and uses fixed-width, stock-checked patches.

```sh
python3 scripts/build_dev_ota.py captures/initial-setup/ota/ota.zip \
  captures/patched-2279/nuttx_ap.bin captures/patched-2279/ota_2280_glassly_vendor.zip \
  --preserve-vendor-meta-inf --bump-version
```

The filename supplies the local updater's expected-build hint. On the development pair, this package transferred and finalized successfully but returned `UPGRADE_FAILED` (status 2) after reboot; a fresh device report remained on build 2279. The exact installer failure is undetermined, and preserved vendor signatures still do not authenticate the edited images. See the build 2280 hardware-attempt record in [the analysis notes](STATIC_ANALYSIS.md#build-2280-hardware-attempt-2026-11-24).

To check whether the selected file matches the companion’s last recorded server offer for a build, run this from the monorepo root. The check compares the ZIP against the byte count and SHA-256 in the captured response. Exit 0 means both match, exit 2 means the archive differs, and exit 1 indicates missing or unreadable input.

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 check-offer projects/halliday-g2/captures/patched-2279/glassly-development-2279.zip --build 2279 --app-log projects/halliday-g2/captures/initial-setup/ota/app.log
```

## Filesystem backup over Wi-Fi

Build 2279 accepts four FTP accounts in its FTP-start handler (`0x10673414`, a `strcmp` chain over `ota`, `fs`, `record` and `ftp`). The `fs` account opens the whole NuttX filesystem, including the raw flash devices under `/dev`, over the glasses' own access point. The Mac does the whole exchange itself: Bluetooth version and bond, Wi-Fi AP start, a wait for `status: started`, FTP start for `fs`, then a join of the glasses network on `en0`. A heartbeat keeps the Bluetooth session open while FTP runs. The Mac leaves the glasses network, forgets it and power-cycles Wi-Fi when the command ends, so it rejoins its usual network.

The Mac bonds with the Glassly key `1:8c1b155c-fb6b-4083-b732-cbc4374f6ad2`, the same one the Glassly App uses. Glasses accept any `1:` UUID key while they show their pairing screen and then refuse every other key (NCK `0x18`) until they are unpaired in the Halliday app or reset with Unpair & Factory Reset on the glasses. Seen on the developer pair on 2026-12-09: the Glassly key bonded, was granted after a restart, and the Halliday key was then refused.

To keep the Halliday app working on the same glasses, save its key instead; the saved key replaces the Glassly key. It comes from the companion's MMKV store (`app_flutter/mmkv/mmkv.default`, key `device_bond_keys`), read through root ADB or from a copy of the app data:

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 bond-key --from-phone
.venv/bin/python -m glassly_flasher --cli halliday-g2 bond-key --archive projects/halliday-g2/captures/install-20261124T012801Z/credential-data.tar
```

Without a rooted phone, get the key from Halliday's cloud the way the companion does: sign in to the Halliday account the glasses are paired to and name the glasses by their classic Bluetooth MAC (`bt_addr` in their device info) or their Bluetooth name. The command asks for the account password.

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 bond-key --from-account you@example.com --glasses Halliday-G2-XXXX
```

It uses the key the account's device list already holds for those glasses; if there is none, it asks the cloud to issue one with `bindByBtMac`. The output says which (`source`). Glasses keep the first key they bonded with and refuse any other, so a newly issued key works only if it is the one they already hold; a key that differs from the one already saved is not written unless you add `--replace`. The requests, and what is confirmed or inferred about them, are in [CLOUD_BIND.md](CLOUD_BIND.md).

The key is written with mode 0600 to `halliday-g2/bond-keys.json` in the flasher backup directory; delete that file to go back to the Glassly key. Close the Halliday app on the phone (or turn off its Bluetooth) so the glasses accept the Mac, then back up:

```sh
.venv/bin/python -m glassly_flasher --cli halliday-g2 backup Halliday-G2-XXXX
```

Every listed partition is read twice: `misc`, `bootinfo`, `factory`, `elevoc_lic`, `ota_info`, `ota_flag`, `smfjson`, `updll`, `updll1`, `bes_reserved`, `ota_b`, `hifi`, `apc1`, `data`, `ap` and the 16 MiB `bes_flash`. A partition whose reads differ stops the backup, except `data` and `bes_flash`, which hold the live littlefs volume; for those both reads are kept and the manifest marks them unstable. A dropped FTP connection during a read gets a fresh session and up to three attempts. The NAND devices (`bes_nand`, `nand0`–`nand2`, 128 MiB) are not read. `check` reports whether `/dev/ap` is stock, hooked or neither, the About label it holds, and the boot marker `/data/glassly.boot`.

On the development pair (2026-12-04) the backup took 75 seconds and every partition, `data` and `bes_flash` included, read identically twice. In `bes_flash`, `ap` starts at `0x190000` (the code runs from XIP at `0x10190000`), `ota_flag` at `0x188000`, `ota_b` at `0x40000`, `data` at `0x810000`, `updll` at `0xa10000`, `apc1` at `0xb10000`, `hifi` at `0xe10000`, `smfjson` at `0xfd0000`, `misc` at `0xfe0000`, `elevoc_lic` at `0xff4000` and `factory` at `0xffc000`. The installed `ap` equals the OTA's `nuttx_ap.bin` except for its first four bytes: the package ships `ffffffff` and the installer stamps the BES boot magic `0xbe57ec1c` there, as it does for `apc1` and `hifi`. The boot header after it reads security 0 and signature length 0, and no hash or CRC of the image appears anywhere in the 16 MiB of NOR.

## Glassly startup hook

The AP image carries its `/etc` as a ROMFS at AP offset `0x2803f8`, and `/etc/init.d/rcS` (324 bytes) sits wholly inside the 8 KiB sector at AP offset `0x282000`. `hook` finds the volume by its `-rom1fs-` magic and refuses an image where no volume, or more than one, holds `init.d/rcS`; build 2279 has one other copy of the magic, in code at `0x198d5b`, which does not parse as such a volume. `rc.sysinit` mounts `/data` (littlefs on `/dev/data`) before `rcS` runs. `hooked_rcs` builds the new script from the one it finds, on any build: it puts the hook at the end of the block that starts `bluetoothd`, drops lines that only print to the console to make room, and refuses a script it cannot parse. On build 2279 the hook rewrites that one sector: `rcS` keeps its length and its stock behaviour, minus three log-only `echo` lines, and after `bluetoothd` and the ADB branch it adds:

```sh
uname -a > /data/glassly.boot
if [ ! -f /data/glassly.off ]
then
insmod /data/glassly.o glassly
fi
```

The marker proves the hooked script ran on the current boot. Until `/data/glassly.o` exists the `insmod` fails harmlessly. Once a module is installed, creating `/data/glassly.off` over filesystem FTP disables it, as long as the glasses still boot to Bluetooth.

`hook` also changes six strings in the UI string table. The table packs strings back to back, so each replacement keeps the stock byte length. Each is found by searching for its whole NUL-terminated entry, and a string the image does not hold exactly once is left unchanged. In build 2279 they fall in four more 8 KiB sectors, at AP offsets `0x17a000`, `0x17e000`, `0x180000` and `0x184000`.

| AP offset | Stock | Glassly |
|---|---|---|
| `0x184d24` | `Halliday Glasses` (device name, About screen) | `Glassly G2 (CFW)` |
| `0x17b0cc` | `Waiting for Halliday AI's response...` | `Awaiting the Glassly AI's response...` |
| `0x17b292` | `Halliday AI is listening...` | `Glassly is listening now...` |
| `0x17ef20` | `Press and hold the Action Button to activate Halliday AI.` | `Press and hold the Action Button to wake your Glassly AI.` |
| `0x17efc8` | `Halliday Al is listening...` | `Glassly is listening now...` |
| `0x1818ae` | `…location in the Halliday app.` (home screen weather card) | `…location in your Glassly app.` |

The `hook` and `unhook` commands write only with `GLASSLY_FLASHER_DEVELOPER=1`, and only from a complete backup of the same glasses whose AP is the installed stock image of a build listed in `halliday_hook.BUILDS`; the Bluetooth session refuses glasses on any other build. The list holds only 2279. A build is added only after the hook and a module traced for it have booted on developer glasses. `hook` needs at least 50% battery. It reads `/dev/ap` twice and refuses unless every sector equals either the backup or the Glassly image, so glasses that already hold one of the two sectors get only the other. It deletes the old marker, then writes each 8 KiB sector with `REST` and `STOR` at a non-zero offset, so the server never truncates the partition. After each sector it reads the whole partition back twice. If the readback differs from the expected image, it writes that sector's previous contents back and verifies that. `unhook` writes the backup's sectors back if the AP holds only stock and Glassly sectors.

```sh
GLASSLY_FLASHER_DEVELOPER=1 .venv/bin/python -m glassly_flasher --cli halliday-g2 hook Halliday-G2-XXXX --backup BACKUP_FOLDER
.venv/bin/python -m glassly_flasher --cli halliday-g2 check Halliday-G2-XXXX
GLASSLY_FLASHER_DEVELOPER=1 .venv/bin/python -m glassly_flasher --cli halliday-g2 unhook Halliday-G2-XXXX --backup BACKUP_FOLDER
```

Restart the glasses after `hook`, then run `check`: `boot_marker` holds the `uname -a` line written during that boot. Both modes are the way back only while the stock OS boots far enough for Bluetooth and Wi-Fi. There is no independent recovery path for an AP that does not boot.

### First hook attempt, 2026-12-04

On the development pair, `hook` read `/dev/ap` twice, matched it to the backup, and sent `REST 0x282000` and `STOR /dev/ap` with the 8 KiB sector. The server reset the connection (`ECONNRESET`). A fresh session then read `/dev/ap` twice: both reads were identical and equal to the stock backup, sector included, so nothing was written. The cause of the reset is not known.

A follow-up test on a scratch file in `/tmp` showed that `REST` and `STOR` write at the requested offset on this server, but the offset stays set for every later transfer in the same session. A plain `RETR` afterwards starts at the old offset. `write_at` now ends its session after every write. A write that drops is followed by a fresh read of `/dev/ap`, which reports an unchanged AP instead of a socket error. The hook has not been written.

### Hook written, 2026-12-06

Three more attempts failed the same way, each with nothing sent and `/dev/ap` still stock. The cause was the step before the write. `hook` deletes the old boot marker first, and this server answers `550 Can not delete file !` for a file that is not there and then resets the session, so the `STOR` that followed went to a dead connection. A probe confirmed it: `PWD` answers, `DELE` of a missing file returns 550, and the next `PWD` gets a connection reset. `delete` now starts a fresh session after a refused `DELE`. The first write that worked skipped the delete and sent the sector in 512-byte pieces: `320 Restart position ready`, `150`, `226 Transfer complete`, and two reads of `/dev/ap` equal to the hooked image. `write_at` still sends 512 bytes at a time, since every write made on hardware went out that way, and it reports the server's reply when a write is refused. A single 8 KiB send has not been tested on its own. After a restart the glasses started normally and `check` reported `ap: hooked` with the boot marker `NuttX BES NuttX EVB 1.2.0.202610232100 2279 Oct 23 2026 21:03:06 arm ap`, which the hook writes at startup. The marker was absent before the restart. `/data/glassly.o` does not exist yet, so nothing is loaded.

The About label sector at `0x184000` was written the same way later that day: `hook` found the startup sector already in place, wrote only the label sector and read the partition back twice as the full Glassly image. `check` reports `about_label: Glassly G2 (CFW)`. The two sectors with the assistant strings followed, each read back twice as expected. The weather card sector at `0x180000` followed. After a restart a capture of `/dev/fb0` showed the home screen's weather card reading "location in your Glassly app.", and `check` read the boot marker again. The About screen and the assistant prompts have not been looked at. All six strings are entries of the same two translation tables in the AP (pointers at `0x109acc`–`0x109ffc` and `0x10a58c`–`0x10aae0`), the weather text included.

`/dev/fb0` is readable over filesystem FTP: a `RETR` returns 2,724,480 bytes, 688 pixels wide, 3 bytes per pixel, with the visible home screen in the top 440 rows. It holds the last frame drawn, so with the display asleep it showed the clock and weather card from before the weather sector was written.

A one-byte rewrite of `/dev/misc` at offset 611 with its existing value also returned `226` and left the partition equal to the backup.

On macOS the app that launches the tool needs Local Network access (System Settings, Privacy & Security). Without it the Mac joins the glasses Wi-Fi and gets an address, but every connection to 192.168.4.1 fails with "No route to host".
