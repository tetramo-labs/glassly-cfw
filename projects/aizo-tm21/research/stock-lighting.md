# TM21 charging light investigation

## What controls the inner red light

The replacement H25_017 drives the inner red LED through **slot 1 of a VCare VC30Fx-compatible optical controller** at seven-bit I²C address `0x33` (PA6 clock, PA7 data). Two R09 releases reproduce the TM21's entire captured indicator configuration. The reference firmware controls the optical engine as a unit. A stop can also interrupt measurements. The [1.3.0 hardware test](../README.md#hardware-observations) confirmed visible shutdown and red pulses. Three visible green pulses on 1.3.1 confirmed slot 0. The exact part number and AIZO blink timing remain unverified.

| Operation | Evidence from the R09 indicator path |
| --- | --- |
| Stop | Write `A5` to `7B`, then write `00` to `7B` in a separate transaction. On the wire these are `66 7B A5` and `66 7B 00`, each with its own START and STOP. |
| Start | Enter configuration with `7B=00`, then `7B=A5`. Configure timing, trim and slot as below. Finish with `7B=5A`. A standalone `5A` restart has not been established. |
| Select slot | Bit 7 of `40 + 4 × slot` enables the slot. The low seven bits of `42 + 4 × slot` set its drive code. Only slot 1 is enabled in the captured TM21 configuration, with `44–47 = 80 55 0F B5`. |

Glassly 1.2.9 only reads the sensor. Its [charge snapshot](../firmware/bsp_charge.c#L54) reports a diagnostic bit for active charging. Clearing that bit never commands the optical chip. A sensor left running across an MCU update could explain why the [light stayed red on battery](../README.md#observed-on-battery). The electrical state across the update was not recorded.

## Why the match is specific

Thirteen complete TM21 captures of `40–57` agree byte for byte across 1.2.1 (3), 1.2.2 (3), 1.2.7 (4), 1.2.8 (1) and 1.2.9 (2), including docked and battery operation. The F3 pages are `0B`, `0C` and `0D` respectively.

```text
40   00 00 00 00  80 55 0F B5
48   00 00 00 00  00 00 C8 00
50   00 00 20 00  00 00 7C 00
```

I ran the R09 indicator routine with blank configuration registers, primary ID `25`, slot 1 selected, and two values taken from the TM21, drive `0F` and valid oscillator trim `7C`. Both supported secondary IDs produced the 24 bytes above in both firmware releases. Changing only the drive to `0E` changed only `46`. Selecting slot 0 moved the active group to `40–43 = 80 15 0F B5` and cleared the match. With ID `27`, trim appeared at `53` instead of `56`. These differences explain why the exact observed ID matters.

The reference driver performs read-modify-write operations. The following trace uses blank configuration registers. Each token is a separate register access with hexadecimal data in wire order.

```text
R00=25 R01=30 W7B=00 W7B=A5 W56=7C W4D=00C8 W52=20
R46=00 W46=0F R46=0F W46=0F R44=00 R47=00 W44=10 W47=B0
R44=10000FB0 W44=00550FB5 R44=00 W44=80 W7B=5A
```

If the model retains the captured bytes through stop, the intermediate writes become `W44=90 W47=B5 W44=80550FB5` before the same final enable and start. The model does not simulate reset effects, LED output or electrical timing. Avoid blindly replaying the blank-register trace. The R09 charging routine uses drive `29`, higher than the observed TM21 code `0F`. No physical current in mA was inferred.

## Following the charger through the driver

The [R09 optical notes](https://github.com/gdwrd/circa-health/blob/8b40ae675809c16d2558215eca5debd0e3a91700/emu/R09-optical.md) identify the VC30Fx driver family and control register. I traced the dedicated charging indicator in [3.10.22](https://github.com/gdwrd/circa-health/blob/8b40ae675809c16d2558215eca5debd0e3a91700/emu/firmware/RT09_3.10.22_260420/RT09_3.10.22_260420.bin) and repeated the replay with [3.10.21](https://github.com/gdwrd/circa-health/blob/8b40ae675809c16d2558215eca5debd0e3a91700/emu/firmware/RT09_3.10.21_251107/RT09_3.10.21_251107.bin). These are comparison images for a different board. Addresses below refer to 3.10.22 Thumb code. Subtract `0x826000` and add `0x50` for file offsets.

- `0x8294A4` reads bits 4–3 of charger register 8. States 1 and 2 request mask 2 for 2,000 ms. State 3 keeps mask 2 until the full flag is set and the level is at least 100%, then requests mask 1. State 0 requests shutdown with mask FF.
- `0x829BC2` schedules a 100 ms callback at `0x829A9A`. The dispatcher at `0x829A3A` maps mask 2 to slot 1 and mask 1 to slot 0. Twenty callback invocations cause shutdown. This establishes the R09 duration for one request. The TM21 test confirms the color of slot 0. The AIZO repetition interval and stock full-charge policy are unknown.
- `0x83562A` takes enable and drive for slots 0 and 1 in order. It passes rate 100 to `0x83705E`, giving a divider of 20,000 / 100 = 200 at `4D–4E`. The ID reader at `0x83753E` reads `00` and `01`. The driver accepts `25` or `27` and `10` or `30`. With ID `25` and no saved trim, revisions `10` and `30` use defaults `40` and `7F` respectively. Slot enable and drive setters are at `0x837B70` and `0x837DE6`.
- `0x8355D4` calls `0x836CC2`, which invokes `0x8382AE` first with 2 and then 0. That helper maps 2, 0 and 1 to `A5`, `00` and `5A` at register `7B`. The I²C wrappers are `0x834C76` and `0x834CAE`.

### Reproduce the indicator replay

Run from this directory with Python and Unicorn 2 installed. [The verifier](verify_vc30fx.py) checks the image hashes, supplies charger status, battery level, mutexes and a memory-backed I²C device, captures timer registration and invokes the firmware callback. It checks both the emitted transactions and the resulting configuration. The downloads can be skipped if the files are already available.

```sh
dir=$(mktemp -d)
base=https://raw.githubusercontent.com/gdwrd/circa-health/8b40ae675809c16d2558215eca5debd0e3a91700/emu/firmware
for version in RT09_3.10.21_251107 RT09_3.10.22_260420
do
  curl -fsSL "$base/$version/$version.bin" -o "$dir/$version.bin"
done
python3 verify_vc30fx.py "$dir"/RT09*.bin
```

## Hardware verification on the replacement

1. Glassly 1.3.0 read `01` explicitly and confirmed `30`. The 1.2.9 reader fetched only one byte at `00` and padded the BLE reply. The next seven bytes carry no revision information. For revision `30` the driver reads counters at `06–07` and `08–09`. In all 16 samples, `09` minus `07` modulo 256 is 13 or 14, consistent with two low bytes. Revision `10` uses `05–06` and `07–08`. Both revisions reproduce the configuration, so the counters alone cannot decide.
2. The [1.3.0 bench build](../README.md#hardware-observations) confirmed `25 30` and matched the saved configuration. The first stop cleared the configuration and clock while the charger remained active. The driver exposes only fixed commands.
3. The timed restore returned the clock to a nonzero value and recreated the exact 24-byte capture. The local timeout cleared both again with no retries. The owner saw the steady red light go out and confirmed visible red pulses during the subsequent three-pulse sequence. Each pulse produced a nonzero clock followed by zeros after timeout. The last read showed no remaining active slots. A previous read of `7B` returned zero with red visible, so readback alone cannot confirm shutoff.

4. On 1.3.1 the owner saw three green pulses with slot 0 enabled at `40–43 = 80 15 0F B5` and slot 1 cleared. The clock read `B9 05 C6 00`, `99 05 A7 00` and `A4 05 B2 00` during the three pulses and returned to zero after each. Charging continued throughout.

## Android commands

AIZO RING 3.0.1 (300001), package `com.eiot.be.ring`, contains a user-selectable lighting feature. These are command bodies before BLE framing. Neither selects a color or specifies a physical output.

| Action | Body |
| --- | --- |
| Start predefined flashing | `16 50 01 01 02` |
| Stop predefined flashing | `16 50 00 01 02` |

- `ui/lanterns/LanternsManagerAc` sends the operation, predefined type and selected pattern. `ext/n` maps the second list entry to flashing. `be/BeLanternsHelper` assigns 1 to start, 0 to stop, 1 to predefined and 2 to flashing.
- In `classes2.dex`, `BeLanternsHelper$sendLanterns$result$1.invokeSuspend` builds the five bytes at file offsets `0x247122–0x24715d`. The expected reply prefix is `16 60` at `0x247190`. The helper checks for 1 at reply body index 3.
- `BeDataReceive` passes the complete `78 78 04` body to the configuration parser via `BeDataReceive$deviceAbout$5`. In `be/OLsk1ZmNI`, offsets `0x237968` and `0x237980` identify the index and setter. The parser reads zero-based byte 58, defaulting to 0 if missing. `ui/tabdevice/DeviceFm` displays the feature for value 1. The available stock captures lack this configuration reply, so TM21 support is unconfirmed.
- The battery query is `39 01`. For `79 01`, `be/HLHFnGdk` publishes charging status from byte 2 and level from byte 3. I found no call to the lighting helper in that path or evidence that the optional presets control the charging light.

[The RV32 test](../tests/rv32.py) subscribes, completes the FE02 opening exchange and submits both correctly framed bodies to the linked 1.2.9 write callback. Both return ATT `0x13` (value not allowed) with no pending work. The application binary matches the archived build used for installation. This result applies only to Glassly 1.2.9. No preset command was transmitted to a ring.

### Reproduce the app analysis

APK SHA-256 is `ba0524577fefec2d1b2a2d2336f2c53952c6a53fa20f9860a7fd2b2167649f80`. The extracted DEX SHA-256 is `4eb694429920a5120b3af6513e64c11dac2f2a4cf6f5dfa1ca7a0a2f768b5f5d`. Use a private directory with JADX and Android build-tools on the path. The offsets above apply to this DEX.

```sh
unzip -p com.eiot.be.ring.apk classes2.dex > classes2.dex
shasum -a 256 com.eiot.be.ring.apk classes2.dex
jadx --no-res --no-imports --no-debug-info --decompilation-mode simple \
  --single-class 'com.eiot.be.ring.be.BeLanternsHelper$sendLanterns$result$1' \
  --single-class-output lantern.java classes2.dex
dexdump -d classes2.dex > classes2.txt
```

## The optical part differs from the published ID

The [TM21 specification](https://www.yutuwear.com/pages/products_info_en.aspx?id=43) names the VCare LC12S. The [supplier's LC12S datasheet, v1.0.3, section 4](https://www.szgsensor.com/products/resource/LC12S.pdf#page=9) specifies a seven-bit I²C address of `0x33` and an ID of **`0x27`** at register `0x00`. The replacement ACKs that address on PA6 (clock) and PA7 (data) and returns **`0x25`**. The PDF dated 2024-05-24 has SHA-256 `01dbd799fb7ad4f0c3de3a8ffbe952fe2e6fe7c0bcfa893fb73878f36278882f`.

[Table 3-1](https://www.szgsensor.com/products/resource/LC12S.pdf#page=8) assigns the red cathode to sensor pin 1, green to 7 and infrared to 8. [Figure 5-1](https://www.szgsensor.com/products/resource/LC12S.pdf#page=10) shows the red emitter as D5. This is a reference circuit. The manual omits the LED register map and software reset command. The [LC11S](https://www.szgsensor.com/products/resource/LC11S.pdf), [VC30F](https://www.szgsensor.com/products/resource/VC30F.pdf) and [VC30F-S](https://www.szgsensor.com/products/resource/VC30F-S.pdf) also use address `0x33`. None of these documents establishes a match for `0x25`.

I checked 16 snapshots from six custom revisions. Each included register `00` equal to `25` and eight zero bytes starting at `10`. There were three samples each on 1.2.0, 1.2.1 and 1.2.2, four on 1.2.7, one on 1.2.8 and two on 1.2.9. The last sample was on battery with steady red visible. The 1.2.9 reader test simulated the SDA bits for IDs `21`, `25` and `27`. All three reached the reply unchanged. Only `25` allowed extended reads. The [1.3.2 indicator test](../tests/indicator_bus.py) also checks the secondary ID before any light command. The [host test](../tests/test_live.py) also stops on the other IDs. These checks cover software decoding. They cannot rule out electrical sampling errors or a part revision.

## Why the earlier R02 comparison failed

I disassembled and emulated the [Colmi R02 3.0.06 ARM image](https://github.com/atc1441/ATC_RF03_Ring/blob/7b2e78e0e9f42b7cec95dd1e733670f533089bbb/Firmware_Dump/Flash_800000_3.0.06_Firmware.bin) as a comparison. Its SHA-256 is `58f05497f21fddf6e2d6d18438db5fab58c96436ed6a4aead83ab19bbfa700b9`. Offsets below are relative to flash base `0x800000`. The emulator supplied sensor reads, captured writes and stubbed the dock state, clock, initialization and alternate mode checks.

- The identity check at `0x1e3d4` calls `0x1e574` and accepts register zero equal to `21`. It rejected both `25` and `27`.
- The charging decision at `0x1d40c` calls `0x1d304`. In the simulated normal branch, the value selected for register `10` was `86` when docked below 100%, `85` at 100% and `00` when undocked. Initialization was stubbed, so these observations do not describe a complete power-up sequence.
- The clock check at `0x1e4c4` reads four bytes at `07` and compares two big-endian 16-bit counts. All 16 TM21 samples produced its failure result `ffff`. Bus timing can affect this check. On 1.2.9 the two captured inputs were `29 29 37 00` and `8b 6f 98 00`.

The R02 reads the wrong counter offsets for either supported VC30Fx revision. Its failure result provides no evidence of a defective clock on this ring. Its register `10` writes do not apply to the matched driver.

## Limits of the AIZO archive

The [verified 4.17.06 update](README.md#reproduce-the-checks) contains a 196,096-byte packed application and resource region. Its final 14,848-byte update helper matches the Glassly 1.2.9 helper byte for byte (SHA-256 `900fd2465a099091f220fdb53610e471b46c6e94a222b567be67c42303c1367c`). The SDK compressed update guide, sections 3–5, places unpacking on the device and the installed user program at flash offset `0x2000`. That flash offset is not an offset into the packed file.

The archive contains no pre-installation dump of the running stock application. I found no supported offline export of the executable from this package. To trace the charging transition to a GPIO or sensor write in code, obtain the H25_017 4.17.06 application ELF, unpacked program or matching board driver source. A board schematic or a synchronized electrical trace from stock hardware could independently establish the wiring. The Android commands alone cannot establish it.

For a board-specific answer, request the H25_017 optical part number and silicon revision for ID `0x25` at I²C `0x33`, the initialization and shutdown routines, and the code called on charger insertion, charge completion and removal. A passive trace should include PA6 and PA7 from stock boot through those transitions with corresponding visible LED changes. A Bluetooth capture only sees the phone interface.
