# Glassly firmware for Aizo TM21

**Keep working TM21 rings on stock firmware.** A stock TM21 exposes the FE02 channels used by Glassly. The first custom trial on H25_017 (Bluetrum AB2026) rebooted and advertised FE02, but the Mac could no longer establish a usable connection to install another update. There is no verified recovery path. The custom gesture service has only passed host simulations with the iOS and Android sessions.

## Replacement ring, 2026-12-20

A second TM21 advertised 1812, DF31 and 5286. Both mobile clients recognize DF31. A service discovery request on the Mac confirmed FE02 with 0101 (write) and 010A (notify), even though FE02 was absent from the advertisement. This test released its connection without subscribing, binding, configuring touch or accessing the updater. In a subsequent authorized test, Glassly selected mode 8 and received eight valid notifications with zero gestures. The [stock gesture investigation](research/stock-gestures.md) covers both rings and the decompiled vendor app.

## Trial limitations

**Development hardware only.** The installed 1.0.7 trial disables the chip charger and sleep. It may exhaust the battery and be unable to recharge it. The current 1.1.0 bench build enables charging, battery monitoring and idle sleep. Its cell limits and charging behavior have not been verified on a physical TM21. It replaces the stock HID and health features. The update service accepts the SDK handshake on external power. Neither service authenticates the owner.

**Mira Ring already sends these events on stock firmware. Leave it on stock.** The Flash Tool selects stock devices named TM21 and checks the response for H25_017, AB2026 and AIZO. FE02 alone never selects a device in the flasher.

## Bench build 1.1.0, 2026-12-20

**Boot observed on the replacement.** The stock H25_017 reported 4.17.06, dock power and 78% battery. The owner requested proceeding below the earlier 80% bench threshold. The updater accepted all 157 blocks of 512 bytes and returned `90 9e ff`. After reboot, the same Mac peripheral identifier advertised Glassly TM21 and FE02. The initial connection with the old HID pairing failed with CoreBluetooth error 15 before service discovery. Advertising alone does not verify the event channel or charging.

After the Mac forgot the stock pairing, macOS reported both pairing flags clear. Off the dock, the replacement advertised FE02 at −93 and −94 dBm. A 20-second connection attempt and a 95-second direct request timed out. During a separate native scan macOS assigned a GATT handle at 19:57:40.959 and logged a connection timeout at 19:57:42.716. CoreBluetooth never delivered service discovery to the probe. The cause remains unknown. The 78% reading came from stock firmware before the transfer.

This is a replacement application built with the AB202x SDK. It does not retain the stock health or HID functions. The saved identity and vendor OTA cannot recover a device without a working update connection.

- The [charger](firmware/bsp_charge.c) requests 5 mA, a 2.5 mA termination setting and the SDK's 4.2 V hardware limit. Software allows charging only with a valid dock input, a fresh sample strictly between 3.4 and 4.0 V, and a die sensor reading of 834–902 mV. It stops after four hours at the latest under normal polling. A stop latches until a full second off the dock. The sensor measures the chip. Cell temperature, actual current and pre-boot behavior remain unknown.
- The previous bench build could shut down before the charger started. The new shutdown target is 3.6 V, leaving a nominal 200 mV allowance above the lower charge guard. This trades usable runtime for reserve. A cell already at or below 3.4 V still cannot start charging through this application. Battery percentage is a linear estimate over 3.6–4.0 V.
- During boot the SDK takes 20 voltage samples before polling the charger. The shutdown check permits a three-second startup window only with valid power and sensor readings. The BLE charging flag remains false until the driver enters a charging state. After setup and a battery query, the service sends 7901 notifications when that state changes.
- Light sleep is enabled after five idle seconds. Pending gestures, notifications and charger startup or activity keep the ring awake. The sleep timer requests a battery check after 60 half-second callbacks. BLE keeps its connection timing across sleep, uses the 1M PHY and restarts advertising on disconnect. Touch calibration starts only after a client subscribes and completes gesture setup. Physical wake latency and capture of the first touch still need testing.

The local export is `build/tm21-bench-1.1.0.fot` (80,384 bytes), SHA-256 `9ac8532ff72d75b6f7093257eeccbd55ed75a33609b969a07df80b2a4d40de17`. The offline verifier checked all four CRCs, the stock layout and helper, and the installed extent of `0x1b000` below staging at `0x7c000`. The exporter GUI remained open after writing the file and was closed after verification. No desktop install path is enabled.

## Firmware

- [ble_service.c](firmware/ble_service.c) advertises Glassly TM21 and FE02. Glassly subscribes to 010A and writes to 0101 with response.
- [ble_user_service.c](firmware/ble_user_service.c) handles subscriptions, direct and prepared writes, disconnects and notification backpressure. The app's 76-byte opening frame fits an ATT MTU of 79 or larger. Android requires at least 79, so the negotiated MTU needs a hardware check.
- [ring.c](firmware/ring.c) implements the Glassly setup sequence, ADC battery query, gesture detection and CRC-16 framing. Each gesture produces an 18-byte notification with command 8161, a boot token, a 32-bit sequence and a gesture code. Sequence numbers span reconnects. The queue holds 16 packets and counts overflows. ACKs are accepted without replay.
- [bsp_touch_key.c](firmware/bsp_touch_key.c) assumes two internal capacitive channels, TK0 at the bottom and TK1 at the top. These are development assumptions. If the ring uses a separate controller, replace this adapter to supply the same two-bit contact mask.

| Contact pattern after 15 ms debounce | Event | Code |
| --- | --- | --- |
| Tap, then 280 ms without a second contact | single_tap | 0101 |
| Second tap within that window | double_tap | 0102 |
| Hold for 600 ms | long_press | 0103 |
| Bottom to top | swipe_up | 0104 |
| Top to bottom | swipe_down | 0105 |
| Release after hold | tap_end | 0106 |

## Build

Use [Bluetrum's tools](https://gitee.com/bluetrum-tech/bluetrum_tool) at commit `2f036afec72e0a6688ef8115acb1a3a3b7bcbce7`. The vendor archive is `编译器及开发环境/RV32-Toolchain_v1.5.3.zip`, SHA-256 `4bd6674c366d507e4790e517bc8d871597e16d22c7d5f0cf633cf81da5e3451e`. Use the RV32-V2 compiler (GCC 10.2.0, rv32imacxbs1, 4-byte stack alignment). The script accepts the installed compiler path via `--cc` or the extracted setup files under `.tools/rv32/app/RV32-V2`. Non-Windows hosts need Wine. The SDK checkout defaults to `.tools/ab202x` at the revision pinned in [build.py](build.py).

This Mac has the extracted tools and a dedicated CrossOver bottle in the ignored project directory. From this directory run

```sh
export CX_BOTTLE_PATH="$(pwd -P)/.tools/bottles"
export CX_BOTTLE=tm21-build
export WINE="/Applications/CrossOver Preview.app/Contents/SharedSupport/CrossOver/bin/wine"
python3 build.py
```

The build recreates the SDK copy in `build/app`, skips the SDK programming hook, and produces `build/tm21.elf`, `build/tm21.map`, `build/tm21-dev.bin` and `build/tm21-dev.dcf`. Neither the raw application nor the DCF is a BLE update. For offline DCF conversion and integrity checks see [packaging notes](research/README.md). There is no install or restore image in the desktop bundle.

## Test

Run `JAVA_HOME=/opt/homebrew/opt/openjdk@21 python3 tests/run.py` on this Mac. The test uses a C compiler, Swift, Kotlin and a JDK. It defaults to the adjacent glassly-monorepo checkout. Set `GLASSLY_BLUETOOTH_SDK` to the app's mobile/modules/bluetooth-sdk directory to override the path.

After building, run `python3 tests/sdk/run.py` to compile the generated battery ADC code, the board logic and Bluetrum's charger driver against simulated registers. With a simulated 3.5 V cell the driver enabled its output on poll 17 (1.7 seconds) on the dock. Off the dock, at 3.4 V, or with a missing reference the simulated boot requested shutdown. Tests also cover the 4.0 V stop, re-docking and loss of the ADC reference while charging. No physical current flows in these tests.

The host radio shim runs the firmware GATT callbacks, injects logical contacts and passes real packets to both native Glassly sessions. Each decoder generates its own opening write, setup commands and gesture acknowledgements. The test checks all six events, CRC rejection, cancellation of prepared writes, charging transitions, bounce, timer wrap, TX retry and reconnect, including 100 subscription cycles with delayed disconnect events. It does not exercise the physical sensor, BLE controller or RF link.

From the repository root, `python3 -m glassly_flasher --cli aizo-tm21 backup` subscribes and requests stock identity with 3838 03. This needs Bluetooth access and one nearby TM21. On macOS the tool also checks rings already connected to the system, which can stop advertising. It never binds the ring, changes the touch mode or enters FOTA. The saved record cannot restore flash. The desktop tests use a captured reply format. The query has also succeeded on a previously paired Mac without a new binding command.

For a read-only check, run `../../.venv/bin/python tests/live.py --services-only`. This checks FE02 and FF12 and their characteristic properties, then disconnects. It needs no Swift build, subscriptions, application writes or update handshake. Seeing FE02 in a scan is only the first step.

For a live check after the host test, run `../../.venv/bin/python tests/live.py --seconds 60`. It selects only a peripheral advertising both Glassly TM21 and FE02. Use `--address` to select one if several are present. It feeds 010A notifications through the Swift client, sends the client's setup and acknowledgements on 0101, and prints decoded events. No firmware writes are involved. If a Mac paired to the stock HID device reports CoreBluetooth error 15, forget its old pairing in Bluetooth settings before trying again.

The optional `--stock-gestures` test requires an explicit `--address` and checks the stock identity before using Glassly’s normal setup. This can bind the ring and change its touch mode. It only requests FE02, and never opens the updater. `--trace` prints timing and selected notifications. A live test now fails if no gesture is decoded within the listening window. The read-only `--services-only` check remains separate.

## Verification record, 2026-12-16

The vendor build produced 87,040 application bytes with SHA-256 `700b904c2d2ce10929cdefe08b6cdb1d4907c90eb9ef9e3393348462f277efa0`. The ELF reports RV32IMAC XBS1 and 4-byte stack alignment, matching the SDK libraries. The linker resolved all symbols. The only compiler warnings were unused diagnostic variables in the SDK with UART logging off.

The host test passed with both native sessions. The desktop parser decoded a real 149-byte 010A notification captured from this ring as H25_017, AB2026, version 4.17.06. After Bluetooth permission was granted, macOS returned nearby advertisements but no TM21. The Mac remembered the prior TM21, but it was disconnected and a direct reconnect timed out after 60 seconds. No firmware was sent to the ring.

## Live stock verification, 2026-12-17

With the TM21 on its charger, the macOS CLI recorded model `H25_017`, platform `AB2026`, hardware `HW-V0.0.0.3.0.1.0.1.0.0-A:17` and firmware `4.17.06`. A second connection to the same peripheral returned the same identity. Both sessions used the FE02 identity query without sending 3030. This Mac had previously paired with the ring. First-time pairing remains untested.

The stock peripheral exposed 0101 for writes, 010A for notifications and FF12 for updates. Bleak reported an MTU of 512 on macOS. The CRC-checked battery response reported 98% and charging. Neither session entered update mode.

## Development trial, 2026-12-17

The same peripheral reported 100% battery and external power before the trial. The update service reported version `0x1050` and accepted a 512-byte block size. The first information query after a previous connection returned sequence error 64. A new session succeeded. All 146 blocks transferred over FF15 with FF14 status notifications. The final status was `90 93 ff`. After reboot the same macOS peripheral identifier advertised Glassly TM21 and FE02. macOS then attempted the old HID encryption and reported CoreBluetooth error 15. An advertisement proves that the new firmware booted, but does not verify the event channel.

| Trial artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| Application | 92,672 | `f7821e16dfe142b9e21f95e0eb59d12d9398c952ec72834075647e5f7e1be00f` |
| DCF | 158,740 | `07831d9bba6f4835e186d416234cd051823be019c787e495664cea0f7dd2cf0b` |
| Compressed FOT | 74,752 | `b6c533d51a07c5d9c47af799549051cf3ae0e885629b22caf6d4a9c652289af9` |

## Charging build 1.0.8, 2026-12-17

The [TM21 manufacturer](https://www.yutuwear.com/pages/products_info_en.aspx?id=43) specifies a 17 mAh lithium-polymer battery. The [FCC filing](https://fcc.report/FCC-ID/2BBT2-TM11/7433993.pdf#page=6) lists TM21 and a 3.7 V nominal battery, but the test unit was a TM11 with H22 hardware. Neither source establishes charging limits for this H25 unit.

The superseded 1.0.8 build used the lowest AB202x selectable startup, trickle and constant current (5 mA), 2.5 mA current cutoff and the lowest hardware voltage setting (4.2 V). Its software stopped at 4.0 V and disallowed charging under 3.0 V. Both charging builds stop on stale ADC samples, out-of-range die temperature readings, input errors or a four-hour timeout. The die sensor is separate from the battery. Charge completion requires removal from power before restarting. The 7901 response reflects the SDK charge state. These are engineering choices for testing, not measurements of the original settings.

The uninstalled 77,824-byte export `build/tm21-charge-1.0.8.fot` has SHA-256 `426975fb45a09d460dadbbd330fd4c44de26a82ef8f1adb7ddd2c90c288319a7`. The installed trial's artifacts are preserved under `build/first-trial`. Do not install 1.0.8.

## Bench build 1.0.9, 2026-12-17

The SDK's `driver_charge.c` selects a 3.1 V VUSB-to-VDDIO supply during constant-current charging. Section 6.15.1 of the AB202X SDK guide warns against enabling this path when the cell is below VDDIO. The [board charger code](firmware/bsp_charge.c) now requires a measured voltage strictly above 3.4 V and below 4.0 V. The low-voltage shutdown check now uses active charge status instead of dock presence. These software limits apply only while the application runs. Pre-boot behavior, calibration, actual current, cell specifications and termination still need bench verification.

The host tests exercised both voltage boundaries, temperature, stale samples, input faults, timeout and the BLE charging flag. The uninstalled 77,824-byte export `build/tm21-charge-1.0.9.fot` has SHA-256 `cd93650f1174fe2dbd5a77498ecdc0c96303c5a0a4435048ba0f377f4428c591`. Verify it with `python3 research/verify_fot.py --compare-stock build/tm21-charge-1.0.9.fot`.

## Connection results after the trial

After the Mac forgot the old pairing, the name and FE02 advertisement remained visible. The connection repeatedly dropped before service discovery, including direct CoreBluetooth attempts. No new image was sent and no physical charge behavior was verified. With the ring on its charger and the old pairing removed, the Mac logged 29 short connections in the 13:54–13:55 retry window. The median duration was 207 ms and the longest was 751 ms. None reached service discovery. The DC input check is in the FF15 write callback, which runs only after a connection and service discovery. This test could not read the DC input state.

A subsequent native CoreBluetooth scan filtered on FE02 saw two connectable advertisements at −67 and −66 dBm. Connecting immediately on the second advertisement led to 15 disconnects between 14:10:44 and 14:11:19 local time. No service discovery callback was delivered. The Mac logged seven disconnects with reason 708 and eight with reason 762. It had reached a usable connection on stock firmware at 13:31:20 and logged a timeout on the first reconnect following reboot. These records do not establish the root cause. An independent BLE controller would help distinguish Mac interoperability from a peripheral failure. The SDK guide describes a serial XLink programmer in section 2. Access to the required signals on the sealed H25_017 has not been established.

Between 14:17:57 and 14:19:31 the Mac logged 17 more disconnects before service discovery, including an attempt initiated at −53 dBm. Per-connection requests for 1M initiation and low latency left the effective interval at 30 ms with a 720 ms supervision timeout. All requests were canceled at their time limits. No GATT writes were made.

With the ring off the charger beside the Mac, a single read-only check from 14:28:11 to 14:28:39 saw the FE02 advertisement. macOS made seven link attempts during the 20-second connection window. They lasted 178–740 ms (median 202 ms). All dropped before service discovery. The Mac canceled the request and no writes were made. The failure reproduces both on and off the dock.

## Outstanding hardware work

1. Confirm pad mapping, threshold polarity, swipe order and gestures on the actual ring. Verify reconnection and MTU on both mobile platforms.
2. Confirm the exact board's cell and charger specifications before installing the charging build. The SDK demo uses 100 mA and 4.35 V. Measure current, termination, voltage calibration and dock startup with a controlled supply and a recoverable test board.
3. Check standby current, sleep and wake behavior, ownership and update security. FF12 uses handles 1–6 and FE02 uses 7–12. The SDK update handshake is gated on the chip's DC input detector, which still needs testing on this board.
4. Follow the [hardware verification rules](../../AGENTS.md) before adding desktop install or restore support. The trial proceeded without a restorable unit backup. The archived stock OTA requires working firmware to install.
