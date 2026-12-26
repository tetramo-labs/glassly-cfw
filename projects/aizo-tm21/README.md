# Glassly firmware for Aizo TM21

**v133 (1.3.3) is the current release.** On 2026-12-26 a Mac installed it over stock 4.17.06 on another H25_017: all 162 blocks were acknowledged and FF14 confirmed 1.3.3 after the restart. The owner then used that ring with the Glassly App on an iPhone. macOS had the ring paired from stock, dropped every connection until it was forgotten in Bluetooth settings, and kept the stock GATT table until Bluetooth was turned off and on. The stock restore is still untested. The rest of this file is the development record.

A stock TM21 exposes the FE02 channels used by Glassly. The first custom trial on H25_017 (Bluetrum AB2026) rebooted and advertised FE02, but the Mac could no longer establish a usable connection to install another update. There is no verified recovery path. The replacement ran FE02 continuously for almost six minutes on 1.1.6, but a reset was observed between sessions. On 1.1.6 the Mac received physical touch events over FE02 while the ring was worn. Swipe recognition was unreliable. Background delivery on a phone remains unverified.

## Returning to the dock in 1.3.3

On 1.3.2 the owner confirmed that green went out on removal and that the light stayed dark on return. The same boot reported dock power, a valid sample near 3,920 mV and an idle driver with flags `1D`. These readings do not establish the duration of the lift.

The [SDK charger test](tests/sdk/power.c) reproduced this after a 600 ms lift. Removal immediately cleared the record of normal completion while the one-second removal check kept charging stopped. The new build turns off the light immediately, keeps the ring awake through that check and remembers completion until the check succeeds. A brief lift after normal completion restores green without restarting the charger. After a sustained removal the next session requests red only once the driver resumes charging. A dock error clears completion. The voltage limits, temperature limits, timeouts and one-second restart condition are unchanged.

The default build is 1.3.3. On 2026-12-22 the desktop updater preserved the original 1.3.2 package and confirmed all 162 blocks through `90 A3 FF`. The ring reused boot tag `88A6` so the original postflight check failed. A separate read confirmed FF14 `92 00 01 02 30 13 03 02 00 00 04 02 00 00`. The updated postflight check then confirmed 1.3.3 on the same peripheral with uptime down from 199,609 ms to 51,158 ms. No second transfer was needed. The brief lift scenario passed with the SDK driver in simulation. Visual confirmation of that specific case is pending.

## Automatic charging light in 1.3.2

The [indicator](firmware/bsp_indicator.c) blinks red for 700 ms on and 700 ms off while charging. It shows steady green after normal completion while docked. Removal, invalid or stale measurements, timeouts and updates turn the indicator off. Green marks the end of this firmware’s charge cycle. The [charger](firmware/bsp_charge.c) still stops early at 4,000 mV and does not measure a 100% state of charge. Completion requires a valid charging session and either a normal driver stop or a recent in-range reading followed by a crossing of the voltage target. A cutoff can briefly leave the light dark until a fresh valid reading arrives.

The [optical investigation](research/stock-lighting.md) matched 24 configuration bytes on the replacement’s VC30Fx-compatible controller at I²C address `0x33` on PA6/PA7. The owner confirmed three red pulses on slot 1 in 1.3.0 and three green pulses on slot 0 in 1.3.1. The precise AIZO cadence and full-charge policy remain unknown.

Version 1.3.2 removed manual pulse commands, raw sensor and pad access, GPIO experiments and the old build switches. The updater retains boot information on 010B and the FE02 power and boot checks `39 F1 04` and `39 F1 0A`. The command examples and build flags in the older bench records apply only to those revisions.

## Development update

The development H25_017 supports two updates in sequence, 1.3.1 to 1.3.2 and 1.3.2 to 1.3.3. Keep it on a powered dock until charging stops and disconnect other clients. The [package manifest](../../firmware/aizo-tm21/manifest.json) pins the original install package and the new image. The saved package and installation record cannot restore a failed boot. The Glassly App offers the vendor's stock package too, see below. Nobody has installed it over Glassly firmware yet.

- From a source checkout on the original Mac, set `GLASSLY_TM21_SESSION` to the private directory containing the 1.3.1 device record, transfer log and installed package. For 1.3.2 to 1.3.3 use the output directory from the successful 1.3.2 desktop install instead. From the repository root run `python -m glassly_flasher --cli aizo-tm21 test` before `python -m glassly_flasher --cli aizo-tm21 install --i-accept-the-risk`. The updater matches the saved peripheral and boot, verifies the controller and power, preserves the original package and checks the new boot and version. A lock prevents repeating a transfer after negotiation starts. Inspect the receipt and logs if verification fails.
- All Glassly App build channels offer Controllers → Aizo Ring → Firmware. The app reads the version from the ring and offers v133 and stock 4.17.06 from the [public firmware list](../../firmware/catalog.json), like the glasses. v133 installs over stock on the matching H25_017 and over v131 and v132. Stock installs over v131 and later. v133 over stock has been confirmed on a ring from a Mac with the same steps, not yet from the app. The stock restore is unverified on hardware. The app saves no backup because no saved package can restore a ring that loses Bluetooth. The [TM21 catalog](catalog.json) records the two tested updates between Glassly versions.
- The stock package has the chip, flash layout, staging area and update helper of the Glassly packages, and its 211,456 bytes fit the 315,392-byte staging area. `ble_fota_service.c` in the SDK does not compare versions, so v133 does not refuse the older one. The app announces it as `0x1050`, the updater version stock reports.
- App 0.5.8 pins v133 itself and downloads v132 from [this repository](../../firmware/aizo-tm21), so keep that path. The images are excluded from packaged desktop releases.

The desktop update on 2026-12-22 acknowledged 162 blocks through `90 A3 FF`. The same replacement reconnected with boot tag `88A6` and FF14 `92 00 01 02 20 13 03 02 00 00 04 02 00 00`. It reported active charging at 3,977 mV. At 02:07:39 PST the driver changed from state 4 to state 1 and the flags changed from `17` to `1D`. Ten consecutive samples then confirmed stopped charging on the dock. The host disconnected after the final sample. The owner then confirmed steady green in the inner window. The owner confirmed shutoff on removal. During a second test the ring left the dock at 02:21:19, detected dock power at 02:21:27 and resumed charging at 02:21:29. The owner confirmed the automatic red blink.

## Optical slot verification in 1.3.1

On 2026-12-22 the replacement accepted 169 blocks through `90 AA FF`, rebooted with tag `0D2D` and returned FF14 `92 00 01 02 10 13 03 02 00 00 04 02 00 00`. During each visible green pulse, registers `40–43` held `80 15 0F B5`, registers `44–47` stayed clear and the sensor clock ran. Both slots and the clock cleared between pulses while the charger stayed active.

## Replacement ring, 2026-12-20

A second TM21 advertised 1812, DF31 and 5286. Both mobile clients recognize DF31. A service discovery request on the Mac confirmed FE02 with 0101 (write) and 010A (notify), even though FE02 was absent from the advertisement. This test released its connection without subscribing, binding, configuring touch or accessing the updater. In a subsequent authorized test, Glassly selected mode 8 and received eight valid notifications with zero gestures. The [stock gesture investigation](research/stock-gestures.md) covers both rings and the decompiled vendor app.

## Trial limitations

The first ring’s 1.0.7 trial disables the chip charger and sleep. It may exhaust the battery and be unable to recharge it. The replacement ring’s installed 1.3.3 build enables charging, battery monitoring and idle sleep. The Mac observed charge-state changes on this TM21. Cell limits and actual charge current remain unverified. It replaces the stock HID and health features. The update service accepts the SDK handshake on external power or after local touch confirmation on battery. Neither service authenticates the owner.

**Mira Ring already sends these events on stock firmware. Leave it on stock.** The Flash Tool selects stock devices named TM21 and checks the response for H25_017, AB2026 and AIZO. FE02 alone never selects a device in the flasher.

## Optical light bench, 1.3.0 installed 2026-12-22

Build with `python3 build.py --optical-light`. This experimental image replaces the F7 input tests with fixed optical commands. The default at that time was 1.2.3. The charge driver, idle sleep, gesture service and local confirmation for updates on battery are unchanged from 1.2.9. The optical controller receives no command at boot. Keep this build out of distribution.

Run `python3 tests/live.py --address <verified-peripheral> --boot <010B-hex-tag> --optical-light check` with the replacement close to the host. The [host test](tests/light.py) verifies the boot, idle touch, power, primary ID and sensor pages. After checking the result, use `off`, `pulse` or `blink` in place of `check`. The latter two request one or three timed pulses. The host records the clock and configuration before, during and after the test. A visible change must be confirmed independently.

| FE02 body | Function |
| --- | --- |
| `39 F8 00` | Read both IDs. On first use require `25` and `10` or `30`, then match all 24 captured bytes. |
| `39 F8 01` | Check the initial configuration again and send the two shutdown writes. |
| `39 F8 02` | After successful stop, restore the captured slot 1 configuration and verify all 24 bytes before starting. Stop locally after 1.8 seconds. |
| `39 F8 03` | Return the current diagnostic state without bus activity. |

The nine bytes after `79 F8 <selector>` report operation result, primary and secondary IDs when read, checked flag, stopped flag, active flag, pulse count, latched failure and stop failure count. The 1.3.0 controller allowed up to 16 pulses per boot. A failed start or stop blocks further starts. Loss of subscription, disconnect, a new session, touch activation or stale power during a pulse requests early shutdown. A failed shutdown is attempted up to three times. An ACK reports bus acceptance only.

The 86,016-byte local package has SHA-256 `f0ed5eee034b8861b4ceda146a8f8992c7c65b2cbfb67f14589bfbe4c6bdc6fc`. Offline checks verified the archived 1.2.9 package, source and build outputs, both header checksums, both payload checksums, stock geometry and helper, and all 168 blocks for packet limits 20–244. Linked RV32 tests exercised the I²C waveform, both retained and cleared slot settings, ID and configuration mismatches, NACK, timeout, stale power and disconnect.

### Hardware observations

On the powered dock the charger stopped at 01:41:28 PST. After 12 stable samples and the 1.2.9 version check, the ring acknowledged all 168 blocks ending in `90 A9 FF` at 01:41:58. Kevin rediscovered FE02 and FF12, read boot tag `C2D1` and received FF14 `92 00 01 02 00 13 03 02 00 00 04 02 00 00` twice. The first host comparison incorrectly expected the version to start in the length field. Decoding the two bytes after `01 02` as little-endian gives `0x1300`.

The sensor returned `25 30`. All 24 configuration bytes matched the saved capture. At 01:42:30 the two shutdown writes succeeded on the first attempt. The clock window changed from `8C 64 99 00` to zero and all 24 configuration bytes cleared. The charge driver stayed in state 4 with flags `17` and 3989 mV before and after. No pulls remained enabled.

At 01:49:46 with the charger stopped, one timed pulse restored the full capture and changed the clock window from zero to `35 04 42 00`. At 01:49:48 the ring reported one pulse, stopped, no fault and no retries. A separate read confirmed the clock and configuration were zero again. Boot tag `C2D1` was unchanged. The owner confirmed the inner red light was off before the blink test.

At 01:52:24, 01:52:27 and 01:52:31 the host requested three separate 1.8-second pulses while the charger remained stopped. The owner saw red pulses. The clock reads were `2F 04 3F 00`, `2B 04 39 00` and `AA 06 B8 00`, each followed by zero after timeout. The last pulse reproduced all 24 bytes, then cleared them. At 01:52:34 F8 showed four total pulses including the earlier single test, stopped, no fault and no retries. The final power reading was 3911 mV with flags `1D`. No port A pulls remained applied. This verifies the physical red channel on this unit. The subsequent 1.3.1 test established the color of slot 0.

## Battery bench, 1.2.9 installed 2026-12-22

Build with `python3 build.py --battery-bench`. This opt-in image keeps the F3 sensor reads and F7 commands below. On battery, F7 requires flags `04`, at least one second of stable DC absence, an idle driver and a fresh valid sample of at least 3800 mV. Docked F7 still requires flags `1d`. A power-source change ends an active pull. The host also stops the sequence if the reported source changes. Charge settings and the default 1.2.3 build selection are unchanged.

For a visual test, run `python3 tests/live.py --address <verified-peripheral> --boot <010B-hex-tag> --load-on-lift` on a fresh 1.2.9 boot with the ring on a powered dock. Lift it when prompted and watch the inner window for 25 seconds. After three consecutive valid battery readings, the host takes the four measurements described below. If both inputs qualify it requests two PA2 pulses, pauses for two extra seconds, then requests three PB4 pulses. This consumes the one survey available per boot. Use `--load-pulse` for repeats.

To investigate the 1.2.8 disconnect, the bench build keeps the CPU awake while a subscribed mode 8 gesture stream is ready. This increases power use during streaming. Stop the stream or disconnect to allow idle sleep. This experiment has not established the cause of the disconnect.

The 1.2.8 updater required external power for this installation. For subsequent updates on 1.2.9, the battery path requires stable off-dock power and at least 3850 mV. During mode 8, hold both pads in the center for at least three seconds. Release, stop the stream with `81 63 00` and wait for touch teardown. Keep FE02 subscribed. The same connection may start the SDK handshake once within 15 seconds of the last qualifying hold sample. A new stream, a new opening exchange or loss of the subscription clears permission. This is a physical confirmation step. The public SDK handshake still provides no owner authentication. Docked updater behavior is unchanged. Keep this image out of distribution.

The local 86,016-byte package has SHA-256 `3d9e08030caec477024a1411c345c9e01eecd0d5f547c704cd9867c455c52be4`. Offline checks covered both CRCs in the header, both data regions, stock layout and update helper, and reconstruction of all 168 blocks for payload sizes 20–244. The linked RV32 tests exercised the F7 guards, source changes, touch confirmation, expiry and single use. The updater acknowledged all 168 blocks ending in `90 a9 ff` at 00:23:20 PST. Kevin rediscovered FE02 and FF12 and read version `92 00 01 02 90 12 03 02 00 00 04 02 00 00` and a new boot tag `96f5`. The first samples showed 3959 mV, active charging and driver state 4. Sensor ID was still `25`. The update started on dock power. Starting an update on battery remains untested on hardware.

### Observed on battery

After removal at 00:33:09 PST, three successive samples reported flags `04` with driver state 1. The cell readings during the test ranged from 3905 to 3923 mV. Both passes returned 0, 47, 47 for PA2 and 0, 25, 25 for PB4, matching the docked measurements. The ring acknowledged two PA2 pulses and three PB4 pulses between 00:33:18 and 00:33:31. The port levels returned to idle and the pulls cleared. The owner saw steady red throughout. This rules out a visible change from those weak pulls under the tested conditions. It does not identify the LED wiring.

The nine sampled optical pages differed between charging and battery operation only at `07–09` and `0f`. These bytes also varied without a power transition in earlier captures. ID stayed `25` and `10–20` stayed zero. The [LC12S datasheet](https://www.szgsensor.com/products/resource/LC12S.pdf#page=9) specifies ID `27` at this address. The [stock lighting investigation](research/stock-lighting.md) covers the mismatch, comparison firmware and app commands.

## PA2 and PB4 settling test, 1.2.8 installed 2026-12-21

The replacement acknowledged 170 blocks ending in `90 ab ff` and rebooted with tag `6128`. Kevin rediscovered FE02 and FF12, read `92 00 01 02 80 12 03 02 00 00 04 02 00 00` on FF14 and saw the charge driver advance from state 3 to 4. The local 87,040-byte package has SHA-256 `701d3549c4b96030aeb05bce02fa29bc261703a791f33aa5c24873fb832c76a1`. Build this test separately with `python3 build.py --load-trace`. The default at that time was 1.2.3. Keep the diagnostic image out of distribution.

PA2 and PB4 are the two external inputs with small but repeatable nonzero readings under a 10 kΩ pull-up. The earlier 40 µs measurement alone could not show whether their voltage kept rising. The F7 test keeps both pins as inputs. It never selects PB0, the shared PB1/PB3 pad, the touch inputs, VUSB or the flash port. The fixed F3 optical reads are still available. This build rejects F4, F5 and F6.

After confirming the device version, use `python3 tests/live.py --address <verified-peripheral> --boot <010B-hex-tag> --load-trace` once per boot. Four `39 f7 00` requests cover PA2 then PB4 twice. A `79 f7 <selector>` reply contains status, step or pulse count, pin number and three big-endian ADC counts. The first count is idle. The next two are taken after 40 µs of pull-up time and a further 360 µs plus conversion time. Both passes must start at 0–3 counts, rise to within eight counts of 47 on PA2 or 25 on PB4 and settle within five counts of that first pulled reading.

With the same address and boot tag, `--load-pulse PA2 PB4` sends selectors 1 and 2. The firmware rechecks the three readings on each request. A qualifying input keeps its 10 kΩ pull-up for up to 750 ms. The foreground releases it early on an unexpected high input, a new request, link loss or loss of valid stopped dock power. It permits up to six pulses per input and at least 1600 ms between starts. The host checks both port levels and all pull registers after each pulse. Measurements and pulses require idle touch, a fresh sample of at least 3650 mV, power flags `1d` and driver state 1.

Charging stopped at 23:57 PST. On both passes PA2 returned 0, 47, 47 and PB4 returned 0, 25, 25. Two PA2 and three PB4 pulses from 23:57:46 to 23:57:58 returned the same measurements. Both ports returned to their idle levels and all pulls cleared. The observer missed that sequence. The later report of steady red off the charger does not tell us whether either pulse affected the light.

At 23:58:11 the last mode 8 replies showed touch flags `fb`, 3935 mV, charge flags `1d`, driver 1 and no active pulls. Kevin lost the link about eight seconds later during an idle test. The time of removal from the dock is unknown. A repeat pulse sequence never connected. Subsequent scans and direct connection attempts did not find the replacement.

The owner confirmed the inner window was still red off the dock while the ring was unreachable. The light can stay on without external power. There was no simultaneous BLE reading of the power or touch state. For recovery, the SDK enables long-touch wake and selects VUSB insertion when entering sleep off the dock. The firmware only initializes the touch controller during gesture setup, and the 128-count hardware threshold exceeds the earlier observed single-pad peaks. A tap may not wake it. The separate WK0 long-press reset was disabled in the last mode 8 snapshot. Neither wake path guarantees recovery from an unresponsive controller.

Following a five-second touch and a return to the powered dock, the ring advertised again at 00:21:53 PST. The two actions were too close together to determine which restored communication. Kevin read the same boot tag `6128`, touch flags `80`, WK0 reset field 0 and no active pulls or output routes. The first FE02 token was 166. Power flags `0d` meant stopped without a charge session. These flags blocked a repeat of the 1.2.8 pulses. Before updating, 14 fresh samples showed 3899–3917 mV with driver 1. FF14 still reported 1.2.8.

## Combined bench diagnostics, 1.2.7 installed 2026-12-21

Build with `python3 build.py --bench`. The default at that time was 1.2.3. Keep this experimental image out of distribution. The replacement acknowledged 170 blocks ending in `90 ab ff`. The Mac rediscovered FE02 and FF12, read `92 00 01 02 70 12 03 02 00 00 04 02 00 00` on FF14 and recorded boot tag `f62f`. The package is 87,040 bytes with SHA-256 `fffef180dbc0c6d062d776b4b06944d1d9ed3a1c7cc9d53de9391974281658c6`.

Run each diagnostic separately over FE02 after the opening exchange, with gesture streaming off. For the voltage and pull tests, use `python3 tests/live.py --address <verified-peripheral> --boot <hex-tag-from-010B>` with one of the options below. The ring must be docked with charging stopped and a fresh valid battery sample of at least 3650 mV. The host also requires the charge session flag to remain set (power flags `1d`). Reconnecting preserves the counters.

- `--line-voltage` runs one pass of four `39 f5 00` measurements as in 1.2.6.
- `--weak-survey` sends `39 f6 00` sixteen times. The two passes cover PA4, PA5, PB1, PB2, PB5, PB6, PB7 and PB8 in that order. The reply starts with `79 f6 00`, followed by status, step, pin, route, four traces and a reserved byte.
- `--weak-pulse PA4 PA5` requests two separate pulses. The installed firmware accepts selectors `01` through `08` in survey order. The host now allows only `01` and `02` for timed pulses. Both passes must show all seven samples high with the pull-up and after its release. The input must return low by the last sample of both pull-down phases. Each `79 f6 <selector>` reply includes status, pulse count, pin, route, rise trace and two big-endian 16-bit port levels (A then B).

The firmware leaves these pins as inputs and uses only the 200 kΩ pulls for F6. Each pulse lasts up to 750 ms, with at least 1500 ms between starts and six pulses per pin per boot. A new command, disconnect or loss of valid stopped dock power ends the pulse early. The old F4 selectors are disabled.

The fixed optical reader from 1.2.2 uses `39 f3 <page>` and also works during charging. It sends no sensor configuration writes. A full `python3 tests/live.py --address <verified-peripheral> --optical-map` run uses 57 of the 60 allowed reads per dock state per boot.

### What the ring showed on 1.2.7

The owner identified the steady red light as the one the stock software blinks when the ring connects to a charger. The Mac saw the driver change from active to stopped at 22:53 PST. Both passes on each F6 input returned `7f 7f 00 00`. The first pulse sequence stopped at PB1 when port B changed from `0200` to `020a`. PB3 read low in twelve subsequent idle checks. A second sequence pulsed PA4, PA5, PB2, PB5, PB6, PB7 and PB8 individually. The owner saw steady red throughout. A separate PB1 pulse reproduced `020a` with steady red. Both ports returned to idle and both weak pull masks cleared after every pulse.

The [TM21 specification](https://www.yutuwear.com/pages/products_info_en.aspx?id=43) lists the AB2026B3. [Bluetrum's AB2026B3 datasheet, table 3-1](https://www.bluetrum.com/upload/file/202511/1762243808909779.pdf#page=7) explains why two bits changed. PB1 and PB3 share package pin 14, which also supports the update interface. PB2 and PB5–8 have no external pins in this QFN20 package. Their digital responses tell us nothing about the lamp. PA4 and PA5 reach pins 19 and 18. The host now checks PB3 before the shared step in the fixed survey and stops a timed sequence on any unexpected port change. These host checks do not change what the installed firmware accepts over BLE.

Two voltage passes repeated the 1.2.6 readings on PA2, PB0 and PB4. PA5 returned (37, 1023, 1023) and (38, 1023, 1023). The three loaded lines reach pins 1, 13 and 15. Their loads remain unidentified. There is no basis here for actively driving them. The [manufacturer's model declaration](https://fccid.io/m/04093c4ee1ff808765a0ffa550933a11a901a74df7bc2a6c80da7fe664493fbc.pdf) groups TM21 and TM22, but the [public filing](https://fccid.io/2BBT2-TM22/Internal-Photos/Internal-Photos-8269276) provides only metadata for the schematic.

Of nine optical pages sampled during charging, after cutoff and after the pulses, only bytes `07–09` changed. A subsequent 118-byte capture differed from six earlier docked snapshots on 1.2.1 and 1.2.2 only at `07–09` and `0f`. Sensor ID remained `25` and bytes `10–3a` were zero. No sensor settings were written. The lamp's control remains unknown.

On the dock, mode 8 survived a 36-second idle interval. After stopping the stream, touch flags returned to `80`, INPCON to `8000` and the WK0 field to zero. Another 13 seconds of silence and reconnect preserved the boot tag and packet sequence. The charge flags later changed from `1d` to `0d` between sessions. Both indicate fresh samples, dock power and charging stopped. In `0d` the charge session bit is clear. The host charger simulation can reproduce this state with a DC error before session start. The intervening hardware state was not recorded. Only read-only checks followed. At 23:09 PST the ring still reported boot `f62f`, flags `0d`, driver 1 and 3911–3917 mV. FE02 and FF12 were present and the last token was 405.

## Analog wiring survey, 1.2.6 installed 2026-12-21

The replacement acknowledged 162 blocks, ending in `90 a3 ff`. After reboot the Mac found FE02 and FF12 and read `92 00 01 02 60 12 03 02 00 00 04 02 00 00`. The package is 82,944 bytes with SHA-256 `69b3d764eec9eca610c65f45e058b1d8cc55e0cf9ec4fc0ae706a499cdd98ac0`. Build with `python3 build.py --line-voltage`. Keep this diagnostic build out of distribution. The default at that time was 1.2.3.

With touch idle, valid dock power and charging stopped, a `39 f5 00` request samples the next fixed input. The reply begins with `79 f5 00`, then status, zero-based step, pin and three big-endian 10-bit samples. These measure the input with no pull, a 200 kΩ pull-up and a 10 kΩ pull-up. The firmware discards the first conversion at each setting, releases the pull, discharges the input briefly and restores the digital receiver. It limits sampling to three passes per boot. An ADC timeout, changed battery channel or failed release ends the survey. The build omits the visual pulse test and sensor access.

The Mac recorded all twelve replies with status zero on the powered dock after the charge driver stopped. All three passes returned the same readings on PA2 (0, 2, 47), PB0 (0, 0, 0) and PB4 (0, 1, 25). The comparison input PA5 gave (35, 1023, 1023), (72, 1023, 1023) and (35, 1023, 1023). These counts do not identify an LED or justify driving those three lines high. The next connection retained boot tag `d2f2` and returned two fresh stopped readings of 3947 mV. No physical LED control has been established.

### Docked reconnect and indicator check, 2026-12-21

A second Mac found one Glassly TM21 advertising FE02. The original Mac ended at token 49. More than two hours later, the second Mac read boot tag `d2f2` on 010B, received token 50 on opening FE02 and confirmed the same 1.2.6 version on FF14. The first three cell readings were 3887, 3899 and 3899 mV. The ring reported dock power, a latched stop and no red request. No firmware was transferred.

Five sets of port readings matched across a 13-second idle interval, mode 8 startup and stream shutdown. PA6, PA7 and PB9 read high. Both direction registers showed inputs. The reported pull masks and the output routes for PA0–7 and PB0–7 were zero, including the previously observed PB3 UART route. These snapshots cannot show the pin levels during sleep or which component supplies the light.

Two mode 8 sessions each included 36 seconds without requests, a stream stop and a further 13 seconds of idle time after the shutdown checks. The first touch status after the long wait was `fa` in the first session and `fb` in the second. Only the second session checked the pad counters at that point. It returned 227 samples on TK1 and 263 on TK0. Both sessions restored touch flags `80`, INPCON `8000` and the WK0 reset field to zero. The first four connections on the second Mac kept the same boot tag and consecutive packet tokens 50–142. These docked tests did not measure gesture accuracy.

The owner saw **steady red in the inner optical window** with the ring still on the charger. At 21:53 PST the Mac reconnected on the same boot with tokens 143–168. Three fresh readings showed 3887, 3887 and 3893 mV, all with flags `1d` and driver state 1. Dock power was present, charging had stopped and the red request was clear. Both port snapshots matched the previous five. In 1.2.6, [ring_charge_snapshot](firmware/bsp_charge.c) reports the desired state over BLE. It has no physical LED output. The visible light cannot be used to infer charge state.

## Indicator investigation, 1.2.5 installed 2026-12-21

The replacement acknowledged all 162 blocks, ending in `90 a3 ff`. The rebooted ring returned `92 00 01 02 50 12 03 02 00 00 04 02 00 00`. The 82,944-byte package has SHA-256 `35faa0869a2f65f2f3433045d364efc928eddab7c99a16c8b1d7cd21d643cc35`. The normal build remains 1.2.3. Only `python3 build.py --indicator-probe` includes the pulse test. Keep this bench image out of distribution. It does not authenticate the caller.

The same `39 f4 00` survey now uses 10 kΩ pulls on PA0, PA1, PA2, PB0 and PB4 only. PA0 and PA1 returned `7f 7f 00 00` twice. PA2, PB0 and PB4 returned all zeros twice and were excluded from visual testing. A client cannot select an output drive level or duration. A pulse requires two responsive passes, no active touch session, a fresh battery sample at or above 3650 mV and a stopped charge session with DC still present.

`39 f4 01` through `39 f4 05` refer to the five inputs in the order above. The `79 f4` reply echoes the selector and includes status, pulse count, pin number, route byte and the sampled rise trace. Each qualifying request enables the 10 kΩ pull-up for a nominal 240 ms. The foreground releases the pull on timeout, new command, link loss or loss of valid stopped dock power. It then applies a 100 µs pull-down to discharge the originally low line. The firmware allows a maximum of ten pulses per pin per boot and enforces a 600 ms interval between starts.

With the charge driver stopped the Mac ran two groups of two pulses on PA0 and two groups of three on PA1, interleaved. All ten reported high on the sampled rise trace. The next connection retained boot tag `454a`, both pins read low and the pull registers were clear. Charging remained stopped. This confirms electrical control of these inputs. During a second observation the ring acknowledged two PA0 pulses, three PA1 pulses and two more PA0 pulses. The observer saw steady red throughout. Neither sequence identified the LED.

## Dock wiring survey, 1.2.4 installed 2026-12-21

Build with `python3 build.py --input-probe`. The replacement acknowledged 163 blocks, ending in `90 a4 ff`, and reported `92 00 01 02 40 12 03 02 00 00 04 02 00 00`. The 83,456-byte package has SHA-256 `361b4afd02941f6ff0ac62cc48beec354ceb7277cc96cf17155179d060a0745d`.

A `39 f4 00` request tests one initially low, unmapped digital input on dock power with touch off. The fixed sequence excludes WK0, PA3, PA6, PA7, PB3, PB9 and the flash port. It tries the 200 kΩ pull-up, releases it, then tries the 200 kΩ pull-down and releases it. Each phase samples after nominal cumulative delays of 1, 3, 7, 15, 31, 63 and 127 µs. The `79 f4 00` reply carries status, step, pin (PB0 starts at 16), route, four traces and one reserved byte. Bit 6 is the earliest sample. There are two passes per boot. No pin is configured as an output.

The Mac read 42 successful results while the ring reported 3959 mV and active charging. Both passes gave `00 00 00 00` on PA0, PA1, PA2, PB0 and PB4. The other 16 gave `7f 7f 00 00`. The pinned AB202X SDK FAQ, questions 5 and 6, states that PA0 and PA1 only support 10 kΩ pulls and PB0 shares the microphone input. These readings alone cannot establish which pin controls an LED.

## Sleep after gesture shutdown, 1.2.3 installed 2026-12-21

At this revision the default build produced 1.2.3. This version tests a possible cause of the restart on 1.2.2. The SDK's `touch_key_isr_init` enables the timer, exception and press-timeout interrupts. Its `touch_key_sw_reset` clears the RC2M enable without explicitly disabling those interrupts or returning the clock selector to its original state. Hardware reset side effects on those registers are unknown.

The new stop path masks only touch sources on the shared interrupt, acknowledges timer and exception pending flags, disables the touch analog and clock gates, and restores the previous clock selection and RC2M enable. It keeps the WK0 fix from 1.2.2. Firmware settings for the charger, watchdog and five-second sleep delay are unchanged. This build omits the optical reader and does not drive the red LED.

Use `tests/live.py --probe-sleep --address <peripheral-id>` for streaming diagnostics. The new page `39 f1 0a` also works after the FE02 opening exchange without gesture setup. Its `79 f1 0a` response carries one flag byte, a 16-bit boot tag, the 32-bit SDK tick in milliseconds and the low 16 bits of INPCON, all big-endian. Flag bits 0–7 indicate initialized, owns WK0, restoring, TK enabled, analog enabled, touch clock enabled, variance clock enabled and RC2M enabled. This exposes the boot tag and clock even when the Mac's cached GATT table omits 010B. Continuous polling keeps the ring awake. For the sleep test, leave the link idle for 36 seconds, stop with `81 63 00`, verify WK0 and the touch status, then wait at least ten seconds without sending packets. Check continuity on the next request and after reconnect.

The 83,456-byte local package has SHA-256 `2d3e1df72c15028e3766f4ac33b36f977d28dde12ca548fe58af08b1dc0c224a`. The linked RV32 test checks both initial clock states, failed startup, immediate stop after wake, resumed sampling, unsubscribe and disconnect. The SDK power tests, client replays, stock layout, helper, checksums and 163-block reconstruction passed. The replacement accepted all 163 blocks and reported `92 00 01 02 30 12 03 02 00 00 04 02 00 00` after reboot.

The 36-second test on the dock began with active charging and the driver reported stopped before the gesture session ended. During scanning the touch flags were `fb` with INPCON `a1e1`. After shutdown the flags were `80` and INPCON was `8000`. The boot tag stayed `4b99` across 15 seconds of idle time, disconnect and two later connections. Tokens continued through 38. The last reconnection was about four minutes after boot. This is a docked pass of the previously failing test. It does not establish the result on battery.

## Wake and touch teardown bench build 1.2.2, installed 2026-12-21

The replacement accepted all 162 blocks with final status `90 a3 ff`. After reboot FF14 returned `92 00 01 02 20 12 03 02 00 00 04 02 00 00`. The 82,944-byte package has SHA-256 `7f9b5a3dd68f156465c4ab95178aa67b14b025d9d44148b2a8de84932a579076`. The Mac saved the package, transfer log and version response. Use `python3 build.py --optical-map` for this bench version. The 1.2.2 reader remains available separately from the default build.

The SDK calls `bsp_touch_key_init` again on wake. This cleared the controller state, so a stop could skip restoration or a restart could save the already disabled WK0 reset setting. This revision retains the original settings until the touch session releases WK0. The linked RV32 tests cover both paths. Charger settings and sensor requests are unchanged.

On 1.2.1, WK0 still read `a1` at the last check 12 seconds after stopping the stream. On 1.2.2 the same 36-second idle test started at `01`, reached `a1` while scanning and returned to `01` on the same connection. The first response showing restoration arrived four seconds after the first zero-sample response. BLE batching limits the timing precision. Power flags were `1d` (dock present, stop latched). On the next connection the first packet token had restarted at 1, the boot reason was `00010039` and power flags were `17` (charging). This suggests a separate watchdog restart between sessions. The boot reason alone cannot distinguish a new reset from the previous boot.

The first idle test ended with two unanswered diagnostic writes. Three later FE02 connections with touch off and all replies drained had consecutive packet tokens 108–122. The first session recorded a transition from active at 3989 mV to stopped at 4001 mV, then a valid 3995 mV sample with the stop still latched. Subsequent connections kept that latch and WK0 was restored. These are ADC and driver readings. Current was not measured.

A repeat with gesture setup continued at token 123. After another 36-second idle period, the reset field returned to normal on the same connection. The Mac received the last power reply at token 140, waited six seconds and disconnected. The next opening token was again 1 with boot reason `00010039` and charging active. Thus unanswered requests are unnecessary for the failure. The following two sessions with touch off continued at tokens 6 and 11. At 17:48:48 the ring reported the stop latched again at 3929–3935 mV. The software charge latch does not survive a reboot. Keep this build out of distribution until the restart is understood.

The Mac read three more 118-byte snapshots while the charger reported stopped at 3911–3923 mV. Across these and the three active-charging snapshots from 1.2.1 only bytes `07–09` varied. No physical light output is assigned. The red target in the power report is a calculation, and the Mac cannot measure the light.

### Off-dock comparison on 1.2.2

The wearer saw steady red off the dock. All three off-dock snapshots had ID `25`. The charge driver was idle with flags `04` (fresh reading, no DC and no red request) and the Mac recorded 3911–3923 mV. All 57 fixed page reads completed. Of the 118 sampled addresses, 113 had the same value in all six snapshots on this build. The remaining addresses are shown below.

| Address | Powered dock, charging stopped | Off dock |
| --- | --- | --- |
| 03 | 00, 00, 00 | 20, 00, 00 |
| 07–09 | fb b4 08, d9 4b e7, 53 e1 61 | 4b 40 59, e0 e3 ee, 13 8c 21 |
| 0f | 03, 03, 03 | 0b, 33, 30 |

Three additional reads of the same window off the dock returned `07` at address `0f` each time. That byte changed without a change in dock state. Bytes `10–3a` remained zero. PA6 and PA7 remained high, PB9 went low and PB3's UART output route was clear. All observed port directions remained inputs. These observations do not establish an LED driver or a safe sensor write.

With touch off, a 36-second idle period followed by a power query, a seven-second pause and a reconnect preserved consecutive tokens 136–143. With gesture setup on the next connection the Mac observed tokens 144–161. The stream stopped, the pad count went to zero, and WK0 returned to normal. At 18:22:17, five seconds after the last power reply and before the planned disconnect, CoreBluetooth reported a timeout. The next connection started at token 1 with boot reason `00010039`. The reboot can therefore occur on battery with no charger attached. The five-second interval matches the sleep delay. The exact point of failure is unknown.

## Extended optical sensor bench build 1.2.1, installed 2026-12-21

The replacement acknowledged all 162 blocks, ending in `90 a3 ff`. After reboot FF14 returned `92 00 01 02 10 12 03 02 00 00 04 02 00 00`. The 82,944-byte local package has SHA-256 `27daf2e7e1747e357ed1693a2f383a1ccee7ff977165f11a1c92cd830468b6a1`. The Mac saved the previous and installed packages, transfer logs and version replies. These are not full flash readbacks.

The Mac recorded three snapshots of 118 bytes across 19 fixed requests each. Dock power was present and charging active at 3995 mV. Each ID read was `25`. Only bytes `07–09` varied. The difference between bytes `09` and `07` was always 14 modulo 256. These changing values establish activity on the chip but do not identify the light's source.

| Register | Docked bytes, hexadecimal |
| --- | --- |
| 07–0a | b9 96 c7 00, then 38 2c 46 00, then 1e bd 2c 00 |
| 0f | 03 |
| 10–3a | all zero |
| 44–47 | 80 55 0f b5 |
| 4e, 52, 56 | c8, 20, 7c respectively |

This revision introduced the bench-only `--optical-map` reader. The Mac option `tests/live.py --optical-map --address <peripheral-id>` keeps touch off and requires ID `25`. Additional fixed windows are `0b–0f`, `21–3a` and `40–7f`. Firmware checks the ID separately for each power state. The cap is 60 attempts per state per boot. The reader sends no configuration data. No extra pages are enabled in the normal firmware.

When charging later stopped on the powered dock at 3923 mV, bytes `10–17` and `40–47` stayed the same. Bytes `07–0a` read `ea 72 fa 00`.

The [VC32S application example](https://github.com/OpenSiFli/SiFli-SDK/blob/e848a99165606e3ada56c34d51742106976e978c/customer/peripherals/sensor/vc32s/vc32_heart_vc_int.c#L18-L22) expects ID `21` for the listed parts. Their control register assignments are unverified for this chip.

## Optical register bench build 1.2.0, installed 2026-12-21

The replacement accepted all 162 blocks ending in `90 a3 ff` and reported `92 00 01 02 00 12 03 02 00 00 04 02 00 00` after reboot. On the powered dock it reported 3959 mV and active charging. Register zero at address `0x33` was consistently `0x25`. Register `03` returned `20`, `50` and `00`. Bytes `07–0a` were `6e 6b 7c 00`, `3e c4 4c 00` and `c4 1a d2 00`. Bytes `10–20` were all zero. These results differ from the expected VC9202 ID and give no evidence that writing its sampling control register would stop the light. The charger reported stopped with dock power still present before the next transfer.

`python3 build.py --optical-read` builds the fixed register reader separately from the ordinary build and the 1.1.9 address test. The 82,944-byte package has SHA-256 `9e16e436f1ee080f62f7012db8d429ef8a323ef04d1f1b1184c0714602d1996c`. The stock layout, helper and all four checksums passed. The reader makes no change to charging or sensor configuration.

This build only reads address `0x33` with PA6 clock and PA7 data. Each `39 f3 <page>` request sends an address and a fixed register pointer, repeated START and a read with a final NACK and STOP. The `79 f3 <page>` reply contains one status byte and eight bytes of zero-padded data. Pages 0 through 5 respectively read `00` (1 byte), `03` (1), `07` (4), `10` (8), `18` (8) and `20` (1). Their possible meanings come from related VCare devices. Neither an ID match nor a static control byte establishes which component drives the light.

The explicit Mac test `tests/live.py --optical-read --address <peripheral-id>` opens FE02 without starting touch, records three snapshots and checks power between them. Sensor reads require idle touch, valid fresh ADC data at or above 3650 mV, and the same pin guards as 1.1.9. The bench firmware accepts up to 24 attempts per dock state per boot. A line fault blocks further attempts in that state. No unsolicited probes run at startup. Keep this diagnostic out of distribution. The service does not authenticate the caller.

## Optical sensor bench build 1.1.9, installed 2026-12-21

The owner located steady red in the same inner window cluster as green during heart-rate measurement. The [TM21 listing](https://www.yutuwear.com/pages/products_info_en.aspx?id=43) identifies an LC12S. The [supplier description](https://szgsensor.com/news/show-180.aspx) associates green and red outputs with that sensor. The [LC12S specifications summary, section 4](https://www.sohu.com/a/1016973066_122312298) gives a seven-bit I²C address of `0x33`. Several sensors share this address. It does not establish the part number or the correct shutdown register.

The replacement acknowledged 162 blocks, ending in `90 a3 ff`. After reboot FF14 returned `92 00 01 02 90 11 03 02 00 00 04 02 00 00`. The one-shot address test returned `79 f2 33 07`, an ACK with PA6 as SCL and PA7 as SDA. The ring reported dock power and active charging at 3947 mV before and after the request. On two more connections it still reported active charging. At 17:09:49 the ring reported charging had stopped at an indicated 92%. Subsequent power snapshots showed dock power present and the stop latched. The actual current and the visible light were not measured by the Mac. The test sent no register index or sensor setting. It does not switch the red light. The charge code and limits are unchanged.

The Mac also tested touch shutdown after 36 seconds of streaming. The link survived the stop request, and the next TK0 snapshot had zero samples and clear flags. WK0 still read `a1` 12 seconds after the request. On reconnect it read `01` with the same boot reason, baseline and a continuing packet counter. This is evidence of restored reset configuration on reconnect. The expected 250 ms restoration was not observed while connected.

At 17:11 PST the owner reported steady red off the dock. The five power snapshots all showed flags `04`, driver state 1 and 3899–3905 mV. The boot reason was then `0x00050039` and the first token was 1. The linked SDK identifies bit 18 as wakeup reset. The earlier on-dock recording had `0x00010039`. The LED remained on across this transition.

The [VC9202 sensor definition](https://github.com/lvgl/lv_port_actions_technology/blob/master/action_technology_sdk/zephyr/framework/sensor/sensor_hal/devices/sensor_hr_vc9202.h) also uses address `0x33`. Its ID byte at register zero is `0x21`. The [Espruino VC31 driver](https://github.com/espruino/Espruino/blob/master/libs/misc/hrm_vc31.c) interprets that same ID byte as VC31B. Never treat either the ACK or a single ID byte as sufficient evidence for a sensor write. No part ID or operating registers were read on 1.1.9.

Only `python3 build.py --optical-probe` enables this separate revision. Its 82,944-byte local FOT has SHA-256 `3efd210ac6857985092d3d4c11f841ab814c76491f9f935af5898b401f8a0071`. Rebuilding without that option reproduced the 1.1.8 application byte for byte. The normal firmware rejects the test command.

The explicit bench request `39 f2 33` requires an open FE02 session with touch disabled, fresh valid power readings and dock power. It briefly switches PA6 and PA7 input pull-down resistors. No output direction or mux changes. Only an address byte (`66`) and ACK slot appear between START and STOP. A clean NACK allows one attempt with the lines reversed. The first electrical test result is cached until reboot. A nearby BLE client can trigger this request on a docked test unit. Keep it out of distribution. The ordinary diagnostic pages remain passive.

| Reply code | Meaning |
| --- | --- |
| 1–3 | No fresh dock power, touch busy or pin configuration mismatch, respectively |
| 4–5 | Weak pull-down check failed or unexpected bus levels |
| 6 | No device acknowledged either clock order |
| 7–8 | ACK with PA6 or PA7 as clock, respectively |

## Bench build 1.1.8, offline only

The replacement's measured peaks were about 100 counts on TK0 and 80 on TK1. The detector scales each pad accordingly and recognizes movement through the overlapping contact area. In the hold trial the other pad registered up to 13 counts, so the software uses a minimum threshold of 20. Moving between the two ends and the center restarts the one-second hold timer. The existing event codes and the TK0 to TK1 convention are unchanged. The tests reconstruct slow and fast strokes in both orders from observed ranges. The snapshots are too sparse to recreate every interrupt or establish absolute orientation.

The local 82,944-byte package has SHA-256 `483fdd93937eacd88ee228c762ff87503212d0c7b3ad18d03e9726252cfd6465`. The stock layout, helper and checksums passed. The build includes the 1.1.7 shutdown changes. Both changes are included in 1.1.9. Physical gesture accuracy and shutdown timing still need verification.

## Bench build 1.1.7, offline only

The candidate stops the touch controller before resetting it, ignores interrupts after teardown begins and waits 250 ms before restoring the long-press reset field. The delay is an experimental margin over the late samples seen on 1.1.6. The foreground continues servicing BLE and charging while it waits. The linked RV32 test exercises late samples, failed initialization, rapid restarts, normal shutdown, disconnect, timer wraparound and preservation of unrelated reset fields. Hardware shutdown timing and physical gestures remain unverified.

The local 82,944-byte package has SHA-256 `17367943d83285879587f6ae337709e2699379335767ab2a60ccde9de4ddc37d`. The stock layout, helper and checksums passed. This revision has not been installed.

## Bench build 1.1.6, installed 2026-12-21

The replacement acknowledged all 163 blocks with final status `90 a4 ff`. After reboot the FF14 reply was `92 00 01 02 60 11 03 02 00 00 04 02 00 00`. The first FE02 session confirmed mode 8 and returned the reset byte `a1` during scanning. The ring reported 83%, dock power present and the charger stopped. The first cell reading was 3935 mV. The charger limits and LED wiring did not change.

The 83,456-byte package has SHA-256 `9c29aedf2ea928530347f599771ce0d57bb3a19d1d337e3f319ac853d763a9b7`. While the touch peripheral owns WK0, the firmware suspends its long-press reset using just the low four bits of RTCCON12. It preserves the other reset and watchdog fields. The foreground stops the sensor and restores the original WK0 pull, reset source and long-press configuration on setup failure, session replacement, disable, unsubscribe or disconnect. Boot and updater-only connections retain the SDK startup configuration. The high nibble of the first byte in reset page 9 now reports the WK0 reset field.

The Mac received 1718 consecutive CRC-valid FE02 frames between 16:09:18 and 16:15:16 PST. All 108 power samples showed DC present. Both inputs stayed near their idle counts and there were no 8161 events during this docked session. On reconnect, the boot reason had changed from `0x00010039` to `0x00080039`, indicating a long-press reset between sessions.

A second connection stayed alive without polling for 35 seconds. The link dropped immediately after the Mac sent the stream-off command. In a third connection the Mac stopped the stream after only three seconds. The reset byte returned from `a1` to `01` and the link survived for another 49 seconds. A TK0 snapshot with flags clear contained eight samples after shutdown. A subsequent session without touch setup returned 50 consecutive valid replies. The longer test did not establish a reliable shutdown procedure.

During a later off-dock session starting at 16:31 PST, the wearer moved across the touch strip and held it while the Mac recorded both pads. The first controlled traversal was reported as a hold and release. A separate sustained touch was reported correctly as a hold and release. Subsequent strokes in the other direction were reported as a hold and a tap. Neither direction was assigned an absolute orientation by the wearer.

The Mac received 1747 consecutive CRC-valid frames off the dock. The final 4 minutes 44 seconds contained no gesture events. All 107 power snapshots reported flags `0x04` (fresh reading, no DC, charging inactive). The wearer still saw steady red. The calculated indicator request was clear in both this recording and the docked recording (`0x1d`, charger stopped). The firmware has no physical output bound to that request.

In all 54 off-dock port B samples PB9 was low. It was high in all 54 docked samples. This is the VUSB input. Port A read `0x00c0` in both runs except for one off-dock reading of `0x00d0`. PB3's output route was clear at the start of the off-dock capture and read `0x11` on reconnect. These readings do not identify the light's driver or polarity.

The Mac received 31 gesture records on FE02/010A, each with code `8161`, and sent an `8152` acknowledgement for each. [The replay fixture](tests/offdock-116.hex) includes the setup and event replies and omits diagnostic traffic. Both unmodified Glassly client decoders recognized and acknowledged all 31 records in replay. The two hold/release packets count separately. The Mac logged six `swipe_up`, no `swipe_down`, seven `single_tap`, six `double_tap`, six `long_press` and six `tap_end` notifications. These counts measure delivery. They do not count intentional gestures.

Run `python3 tests/run.py` with the normal toolchain to replay the captured packets in addition to the simulated tests. This only exercises the mobile session decoders. The physical recording used a Mac and frequent diagnostic requests, so a phone still needs to be tested with its screen locked and the app in the background.

## Bench build 1.1.5, installed 2026-12-21

This build uses 823 cycles for TK0 and keeps 595 cycles for TK1. It separates the shared hardware press and release thresholds (128 and 64 counts) from the adaptive software gesture thresholds. The long-press reset source and battery settings remain enabled as before. The 83,968-byte package has SHA-256 `d1707eed95013060008bb87bd096baef722b407a279acaa0dfdc193659b788d1`. Host sessions, linked RV32 tests, SDK power checks and package verification passed. The emulator does not simulate the physical reset timer.

The ring acknowledged 164 blocks and returned `92 00 01 02 50 11 03 02 00 00 04 02 00 00` after reboot. The inputs rested near 2538 and 2541. The session still dropped 15 seconds after setup. A new connection requested only the diagnostic pages after the handshake. It reported boot reason `0x00080039` (long-press reset) and remained connected for the full 35-second test window. The active session's threshold register read back zero despite a packed SDK threshold of 128. The reported hardware baseline of 2342 also differed from the two software baselines. Do not infer the hardware state from the compiled configuration.

Use `--probe-reset` on 1.1.5 and later to include page 9. The payload reports the touch reset selection bit, the 32-bit boot reset reason saved by the SDK, the shared hardware baseline and the 12-bit hardware press threshold. The SDK lists reset reason bit 19 for a long key press and bit 16 for the watchdog. The selection bit alone cannot show what caused a restart.

## Bench build 1.1.4, installed 2026-12-21

The offline package is 83,968 bytes with SHA-256 `c29dde3325a0cff153b9f76e4efdbdbaec89ebef260646d3b963af4165cbeba0`. It passed the host, linked RV32, SDK power and stock helper checks. The replacement acknowledged all 164 blocks with final status `90 a5 ff` and reported `92 00 01 02 40 11 03 02 00 00 04 02 00 00` on reboot.

This build lengthens the touch measurement period on the same two inputs. The starting estimate for each period is 16 cycles times the target count of 2304 divided by the measured resting count, rounded to the nearest whole cycle. CDPR stores one less than the cycle count. On the dock the inputs measured about 2586 and 2540. Four touch sessions ended 15–16 seconds after setup. Notification tokens and sample counts started over on reconnection. A separate updater connection without touch setup returned 11 successful reads across 44 seconds. The 46-count resting difference exceeds the SDK shared 18-count hardware threshold, and the SDK selects touch as the long-press reset source. A false long press is plausible. No reset reason was available on this build. There is no change to battery current or charge cutoffs.

The docked snapshot had no enabled 200 kΩ, 10 kΩ or 300 Ω pulls. PB3 had the only nonzero peripheral output mapping (0x11, UART TX). Its direction was configured locally as input. This does not establish the LED pin. PB9 followed dock power, so it must remain reserved for VUSB.

Use `--probe-routes` in place of `--probe` only on 1.1.4 and later. Selectors 5 and 6 add the weak 200 kΩ pull masks, direction override and drive settings. Selectors 7 and 8 read output routing for PA0–7 and PB0–7 in pin order. These observations can help separate peripheral drive from external circuitry before any physical LED output is assigned.

## Bench build 1.1.3, installed 2026-12-21

The replacement accepted 164 blocks, returned `90 a5 ff` and rebooted. FF14 returned `92 00 01 02 30 11 03 02 00 00 04 02 00 00`. The installed package is 83,968 bytes with SHA-256 `89908da44d52c5f7ae32d28d7c4b7ac1d1f48ef61ed1b6559c5f9e0b9c6acece`. This is an unshipped test build.

The first post-reboot FE02 session reported 88% and active charging, then confirmed mode 8. The first charger reading was 3971 mV with the die sensor at 867 mV. The percentage is an estimate from terminal voltage and may change when charge current changes. The measured resting counts were 44 on TK0 and 62 on TK1 at CDPR 15. Both interrupt counters advanced. The SDK guide section 6.12.5 suggests tuning the count near 2304 before setting thresholds. A completed calibration does not establish that either channel is wired to a touch surface.

The first capture contained 736 consecutive, checksum-valid FE02 notifications. A second session collected 608 diagnostic replies. All dock samples showed external power and no physical swipe was confirmed in either window. Neither capture contained a gesture.

During the second session the charger went from active (state 4) to stopped (state 1) while DC stayed present. The battery notification stayed at 95% and changed its charging flag to zero. The indicator request cleared at the same transition. The last active sample was 3989 mV and the first reported stopped sample was 3953 mV. The stop flag does not record which stop condition occurred between those snapshots. Port readings stayed the same.

A subsequent off-dock capture during repeated swipes and a hold showed TK0 at 44–46 and TK1 at 62–64. Both peaks reached 2 counts, below their respective thresholds of 7 and 6. No gesture was decoded. The owner saw the red light stay on with DC and the indicator request both clear. PB9 changed from high on the dock to low off the dock. No other port level changed.

After building the Swift client, use `../../.venv/bin/python tests/live.py --probe --address <peripheral-id> --seconds 90` on a development ring. This starts the regular FE02 session, then polls measurements through 0101 and 010A. Polling keeps the chip awake. In probe mode the test reports zero gestures as an observation. Use the normal gesture test separately to assert delivery.

| Request body | Reply after the 79, command and selector bytes |
| --- | --- |
| `39 f0 00` or `01` | Flags for attempted, initialized, calibrated, down and clipped in bits 0–4, followed by 16-bit sample count, raw count and baseline, then one byte each for threshold and peak since last read |
| `39 f1 00` or `01` | Charging flag, then the level, direction, digital enable and function enable masks of port A or B |
| `39 f1 02` or `03` | Charging flag, then the 10 kΩ up and down and 300 Ω up and down masks of port A or B |
| `39 f1 04` | Flags for DC present, calculated red target (no LED output), fresh valid sample, cutoff latched and session active in bits 0–4, then cell mV, die sensor mV, sample age in ms, driver status byte and sample validity byte |

All 16-bit values are big-endian. Red is requested only on a powered dock while the charger is active with valid, fresh measurements and no latched stop. This bit describes the intended indicator state. **The physical LED remains unmapped.** With the dock connected both port direction masks read as all inputs, peripheral selection was enabled and both reported pull strengths were clear. The high inputs were PA6, PA7 and PB9. PB9 is also VUSB. These observations do not identify an LED output or its polarity. The diagnostics never change a pin or the charge limits.

## Bench build 1.1.2, installed 2026-12-21

**Boot, battery reply and touch-mode setup verified on the replacement.** On December 21 at 15:05 PST the docked ring reported 1.1.1 over FF12. It acknowledged all 156 blocks and returned `90 9d ff`. After reboot its FF14 version reply was `92 00 01 02 20 11 03 02 00 00 04 02 00 00`, confirming 1.1.2.

The first 3030 write received its ATT acknowledgement after 75 ms and a valid 7070 notification after 105 ms. The 3901 request returned 7901 with the charger flag set and a battery estimate of 84%. On a fresh connection the Swift session repeated the handshake, sent 8118, 8104, 8163, 3901 and 8103, and received 7901 and `82 03 01 08` on 010A. This confirms setup through mode 8. The charger flag reports software state and does not measure charging current.

The full setup link stayed open for 160 seconds after READY and ended when the Mac stopped the listener. There were no 8161 notifications in that window and no confirmed physical input. A third connection succeeded at 15:10 and returned 7070 and 7901 with the charger flag still set and the estimate at 92%. The seven 010A packets across these connections had valid checksums and consecutive tokens 1–7. The standalone 010B request again returned no matching characteristic. No further firmware was transferred.

### Off-dock input test, 15:12–15:14 PST

The owner tested physical gestures while the Mac listened on 010A. The ring acknowledged mode 8 and reported 83% with the charging flag cleared. Starting 42 seconds after setup, the Mac sent 24 more 3901 requests about two seconds apart to keep the five-second sleep timer from expiring. All 24 returned 7901. The entire session yielded 27 valid frames with consecutive tokens 8–34, including the opening reply, mode acknowledgement and 25 battery reports. No 8161 frame arrived.

The 8203 response reflects the mode and stream flags. The firmware calls `ring_touch_start` after sending that response. It does not report whether calibration succeeded or either input changed. The BLE link worked during polling. Touch initialization, sensor wiring and threshold detection remain unverified. Before changing thresholds, measure per-channel samples and baseline values and confirm the controller on this board. The AB202x SDK guide section 6.12 maps TK0–TK3 to WKO, PA3, PA4 and PA5. This firmware assumes the ring uses TK0 and TK1.

### Failure reproduced before the update

On 1.1.1 on the Mac, a valid 3030 followed immediately by disabling notifications received both write acknowledgements. Three seconds later, resubscribing on that same link succeeded. Repeating the identical 3030 without cancellation lost the link after 762 ms. A second connection acknowledged the opening write after 44 ms and dropped after 846 ms without a 7070. FF12 subsequently confirmed 1.1.1. These results implicate the reply path but do not identify a faulting instruction.

The 1.1.1 foreground loop masked interrupts on every subscribed pass and could call flash-resident `ring_pop` while masked. Version 1.1.2 keeps FE02 code and literals in SRAM, masks only short queue and state updates, and explicitly wakes the SDK Bluetooth thread for each queued notification. The 80 ms opening delay and the existing handles 1–12 are unchanged. The firmware still uses the same charger driver, voltage limits, touch mapping and FF12 updater.

The local `build/tm21-bench-1.1.2.fot` is 79,872 bytes, SHA-256 `ec784d84a6733b9542643e5d607f0f74fb483d9a0c0bb641b020c1c3b7c25f44`. It passed all four checksums and the stock geometry and helper checks. The linked RV32 test verifies the SRAM placement, checks that SDK calls run with interrupts enabled, and rejects data fetches from flash in the exercised FE02 paths. The successful hardware tests cover 7070, 7901 and 8203. Physical 8161 gesture events remain a separate check.

### Read-only diagnostics

On the first post-update connections, Bleak and an explicit CoreBluetooth discovery request on the same Mac returned 0101 and 010A only. The 010B read is verified in emulation. Battery reporting via 7901 works independently of 010B.

Run `../../.venv/bin/python tests/live.py --status-only --address <peripheral-id>` on a development ring with 1.1.2 or later. This reads FE02 characteristic 010B without starting a session or subscribing. It uses the existing ADC cache and driver flag. Neither value measures current flowing into the battery.

| Bytes | Value, big-endian |
| --- | --- |
| 0 | Format version 1 |
| 1 | Last transmit stage, 0 idle, 1 open queued, 2 processing, 3 sending, 4 retry pending, 5 accepted by SDK |
| 2 | Most recent SDK transmit result, 0 for success |
| 3 | Bit 1 indicates a snapshot is available, bit 0 is the charger flag |
| 4–5 | Cached battery millivolts |
| 6–7 | Random boot token |
| 8–11 | SDK millisecond tick |

The stage survives disconnects in RAM. Compare the token and tick before and after a dropped link to look for a restart. An SDK success alone cannot establish delivery to the central.

## Dock test on the replacement, 2026-12-21

The Mac connected to the replacement for 24 seconds after docking, with RSSI between −83 and −81 dBm. Both FE02 and FF12 exposed the expected characteristics. FF15 read back `FOTA` followed by a zero byte. An identification query returned `92 00 01 02 00 11 03 02 00 00 04 02 00 00` on FF14. This identifies version 1.1.0 and confirms dock input detection at the start of the query. The installed FF15 handler checks for external power before accepting the initial handshake. The reply carries no battery level or charging status. No installation was requested or transferred.

The owner reports a steady red light on the ring even off the dock. There is no LED indication in the custom charge state machine. The 1.1.0 linker map shows the SDK LED controller code was discarded. The wiring and source of the red light remain unidentified. Do not use it to infer charge state or assign an output pin based on color.

One connection timed out after subscription before sending a command. On the next connection the ring rejected an unsupported 76-byte frame type, a 76-byte opening message with a valid checksum and cleared start flag, and a 10-byte power query before session setup. That connection stayed up through all three rejections. Two further valid 3030 requests on separate connections both timed out before 7070, preventing the power query. FF14 notifications work independently of the FE02 failure.

## Bench build 1.1.1, installed 2026-12-21

**Boot and version verified on the replacement. The gesture session still disconnects.** At 12:42 PST the docked H25_017 reported 1.1.0 over FF12. The updater accepted all 156 blocks of 512 bytes, ending with `90 9d ff`. At 12:43 the same peripheral returned `92 00 01 02 10 11 03 02 00 00 04 02 00 00` on FF14, confirming 1.1.1. The previous 1.1.0 package is saved with the original device identity and vendor image. It is a copy of the installed package, not a flash readback.

The Mac confirmed 010A subscription on two connections at −87 and −80 dBm. On the first, the 3030 write succeeded at the ATT layer. Both links timed out before any 7070 reply, so there was no battery report, touch setup or gesture delivery. The Mac then reconnected and verified 1.1.1 again via FF12. This demonstrates that a successful ATT write can precede the disconnect. It does not establish which instruction or radio event failed.

Charging, voltage limits, touch wiring and the updater are unchanged. There is no verified way to recover the replacement if a new image cannot connect. Keep it off the charger when unattended.

### What failed on 1.1.0

In three paired tests on the same connection, the Mac wrote the same 76-byte opening message before and after subscribing to 010A. Before subscription the ring returned ATT error 3 and stayed connected. After subscription the link timed out. Three more attempts sent the opener within a second of connecting and also timed out. The ATT transport could carry the request and the failure did not require five seconds of idle time.

Two other tests used subscribed 76-byte requests designed to fail validation. With an unsupported frame type, macOS reported CBInternalErrorDomain 13 and stayed connected for another two seconds. With a valid CRC and the start flag cleared, it reported the same error and then a link timeout at −95 dBm. The latter request cannot enter the reply path in this build. The error alone does not establish where the connection failed. Two final scans from 22:39 to 22:43 saw no advertisements from the replacement, so the combined comparison could not run. No updater writes were made during diagnosis.

The 1.1.0 ELF was inspected with Ghidra and the vendor compiler listing to check instructions specific to Bluetrum. At `0x10005dd6`, `write_attr` checks subscription before sampling power and calling `ring_write` at `0x100067ee`. The latter calls the CRC routine at `0x10006842`, checks the command, size and start flag, then calls `reply` at `0x100068a8`. The foreground copies the 21-byte packet with interrupts masked, passes a payload at stack offset 5 to the SDK at `0x10003862`, then compares the payload to the queue head before removing it. The copy and comparison use ROM routines. No crash trace establishes that an unaligned address, callback latency or notification timing caused the failure.

### Changes and checks

- The callback validates the frame, resets idle sleep and queues one decoded command. It retains no pointer to the Bluetooth receive buffer. The foreground handles battery requests, session state and framing. The first notification waits 80 ms to give the ATT response time to leave. The delay does not confirm that the central received an acknowledgement.
- The transmit queue keeps aligned payloads in place across busy retries. A new opening request, unsubscribe or disconnect invalidates old work. Touch calibration waits for the setup reply to leave the queue.
- The exported `build/tm21-bench-1.1.1.fot` is 79,872 bytes, SHA-256 `92fc2c6689ef3804117b00ca379edd06f6dc2a484303283757bca6902a34fe94`. All four checksums, stock helper and layout passed offline verification. Installed extent is `0x1b000`. It is excluded from the desktop bundle.
- Hardware acceptance still requires a stable 7070 response, 7901 power report, 8203 mode confirmation, physical 8161 events in both directions and successful reconnects. The emulator cannot establish electrode wiring, RF performance, background delivery or safe charging.

## Bench build 1.1.0, 2026-12-20

**Boot observed on the replacement.** The stock H25_017 reported 4.17.06, dock power and 78% battery. The owner requested proceeding below the earlier 80% bench threshold. The updater accepted all 157 blocks of 512 bytes and returned `90 9e ff`. After reboot, the same Mac peripheral identifier advertised Glassly TM21 and FE02. The initial connection with the old HID pairing failed with CoreBluetooth error 15 before service discovery. Advertising alone does not verify the event channel or charging.

After the Mac forgot the stock pairing, macOS reported both pairing flags clear. Off the dock, the replacement advertised FE02 at −93 and −94 dBm. A 20-second connection attempt and a 95-second direct request timed out. During a separate native scan macOS assigned a GATT handle at 19:57:40.959 and logged a connection timeout at 19:57:42.716. CoreBluetooth never delivered service discovery to the probe. The cause remains unknown. The 78% reading came from stock firmware before the transfer.

At 22:17:04 an off-dock positional retest saw the same ring at −85 dBm. CoreBluetooth discovered FE02 (handles 7–12) and FF12 (handles 1–6). A second connection reported MTU 512 and confirmed the expected characteristic properties on both services. That link timed out after about 1.1 seconds during the opening Glassly write. No firmware transfer was attempted during the retest.

Subsequent native CoreBluetooth tests saw advertisements as strong as −71 dBm. In five runs the client subscribed to 010A, waited two seconds, then sent the 76-byte 3030 opening message to 0101. Each link timed out within roughly a second of that write. A sixth link failed before the write. Three further tests at 22:21:52–22:22:29 sent the 10-byte 3901 query first. The firmware rejects this query before session setup. Each query returned a write error, the link stayed up for another six seconds, then timed out immediately after 3030. No 7070 reply, battery value or gesture arrived. These tests localize the repeatable failure to the exchange around 3030. They do not distinguish packet length, command processing and the first notification. FF12 was discovered only, so recovery remains unverified.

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
- [bsp_touch_key.c](firmware/bsp_touch_key.c) samples TK0 and TK1. The labels below describe protocol direction. The physical direction depends on how the ring is worn.

| Contact pattern after 15 ms debounce | Event | Code |
| --- | --- | --- |
| Tap, then 280 ms without a second contact | single_tap | 0101 |
| Second tap within that window | double_tap | 0102 |
| Steady hold for 1 second | long_press | 0103 |
| TK0 to TK1 | swipe_up | 0104 |
| TK1 to TK0 | swipe_down | 0105 |
| Release after hold | tap_end | 0106 |

## Build

Use [Bluetrum's tools](https://gitee.com/bluetrum-tech/bluetrum_tool) at commit `2f036afec72e0a6688ef8115acb1a3a3b7bcbce7`. The vendor archive is `编译器及开发环境/RV32-Toolchain_v1.5.3.zip`, SHA-256 `4bd6674c366d507e4790e517bc8d871597e16d22c7d5f0cf633cf81da5e3451e`. Use the RV32-V2 compiler (GCC 10.2.0, rv32imacxbs1, 4-byte stack alignment). The script accepts the installed compiler path via `--cc` or the extracted setup files under `.tools/rv32/app/RV32-V2`. Non-Windows hosts need Wine. The SDK checkout defaults to `.tools/ab202x` at the revision pinned in [build.py](build.py).

On a Mac with the extracted tools and a dedicated CrossOver bottle under `.tools/bottles`, run these commands from the project directory.

```sh
export CX_BOTTLE_PATH="$(pwd -P)/.tools/bottles"
export CX_BOTTLE=tm21-build
export WINE="/Applications/CrossOver Preview.app/Contents/SharedSupport/CrossOver/bin/wine"
python3 build.py
```

The build recreates the SDK copy in `build/app`, skips the SDK programming hook, and produces `build/tm21.elf`, `build/tm21.map`, `build/tm21-dev.bin` and `build/tm21-dev.dcf`. Neither the raw application nor the DCF is a BLE update. For offline DCF conversion and integrity checks see [packaging notes](research/README.md). There is no install or restore image in the desktop bundle.

## Test

Run `JAVA_HOME=/opt/homebrew/opt/openjdk@21 python3 tests/run.py` on this Mac. The test uses a C compiler, Swift, Kotlin and a JDK. It defaults to the adjacent glassly-monorepo checkout. Set `GLASSLY_BLUETOOTH_SDK` to the app's mobile/modules/bluetooth-sdk directory to override the path.

After the build and host tests, run `python3 tests/rv32.py` with `unicorn==2.1.4` and `pyelftools==0.33`. The two FE02 modules use the RV32IMAC subset of the vendor toolchain. The emulator verifies the application binary against the ELF, loads its code at the linked runtime addresses, feeds a Swift opening packet at an odd address and captures outgoing packets at the SDK boundary. It checks invalid frames, timer wrap, busy retries, setup, battery, two swipe directions, queue saturation and reopening. It substitutes the clock, power, touch and radio functions. The linked indicator test simulates the PA6/PA7 transactions for startup, blinking, steady green, removal, a firmware update and a failed bus transaction.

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
