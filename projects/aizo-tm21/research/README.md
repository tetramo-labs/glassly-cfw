# Aizo TM21 stock firmware

The ring identified itself as H25_017, platform AB2026, running 4.17.06. The vendor update service returned the same version, dated 2025-08-08. The archived file is an OTA package. It does not contain a complete backup of this ring's flash, calibration or pairing state.

See [stock lighting](stock-lighting.md) for the VC30Fx indicator trace, the 24-byte TM21 configuration match, the offline replay and the limits of the archived update.

## Reproduce the checks

Run `python3 verify_fot.py` in this directory. An optional file path checks another copy of the same two-region layout. The script runs offline using the Python standard library. It never connects to a device.

| File range, end excluded | Contents | Bytes | Stored checksum |
| --- | --- | ---: | --- |
| `0x00000–0x00100` | POT header with INFO, DEV and DATA records | 256 | CRC16 `778d` over the first 254 bytes |
| `0x00100–0x00200` | Configuration | 256 | CRC16 `6437` |
| `0x00200–0x30000` | Packed application and resources | 196,096 | CRC32 `0b78f555` |
| `0x30000–0x33a00` | Update helper region, inferred from the SDK | 14,848 | CRC32 `0a4f90fa` |

The archive matches all four checksums. The service reported 235 KB and supplied no SHA sum. The actual file is 211,456 bytes, exactly the length encoded in its header. The SHA-256 in the verifier identifies the original local download. It provides no independent proof of vendor authenticity. The metadata copy omits the temporary signed download URL.

## What the updater does

The AIZO Android app (`com.eiot.be.ring`) reads the file in `ABOtaManagerImpl$startOta$2`. Bluetrum's `OtaDataProvider` recognizes POT, computes an MD5 digest and slices the supplied bytes into transfer chunks. I found no application-side unpacking in this path. The app maps device error 2 to a key mismatch and 11 to a CRC failure. Neither error was observed on the ring during this investigation.

The [Bluetrum AB202x BLE SDK](https://gitee.com/bluetrum-tech/ab202x_ble_sdk) at commit `5e4287a18961c254f378d90a2f9f9f022ca2adfa` provides the comparison implementation.

- The [compressed update guide](https://gitee.com/bluetrum-tech/ab202x_ble_sdk/tree/master/doc/FOTA) describes device-side decompression and replacement of the running application in sections 2–3. Section 5 describes the vendor DCF-to-FOT conversion. The FOTA FAQ covers device errors in section 3.
- In `sdk/app/libs/cpu/libplatform.a`, the `fot_pack.o` functions `ota_pack_analyze` and `ota_pack_verify` match this header layout, size fields and checksums. The reference implementation performs a chip compatibility check. This alone cannot establish Aizo's signing policy. The actual TM21 bootloader has not been examined.
- The [BLE HID example](https://gitee.com/bluetrum-tech/ab202x_ble_sdk/tree/master/sdk/app/project/solution/ble_hid_composite) defaults to a 100 KiB staging area. Even its 512 KiB flash profile reserves only 200 KiB. The TM21 image requires 206.5 KiB. The example's board configuration and memory map cannot be assumed to match the ring.

## Feasibility

The package uses Bluetrum's compressed update format. Standard zlib/raw DEFLATE, XZ and LZMA-alone decoding at the packed payload boundary did not produce a usable application. High entropy is consistent with compression and can also occur with encryption. The exact codec and any extra encryption remain unresolved.

## Packaging the development build

Bluetrum RV32-V2 XMaker generated a DCF with the stock DEV record, 1 MiB flash, 8 KiB reserved, and staging at `0x7c000` with capacity `0x4d000`. The DCF's UPK record contains a 24-byte prefix followed by an unpacker identical to the final 14,848 bytes of the stock POT. The installed extent for the trial was `0x19000`, below staging. The updater retained the original device address on this unit.

The export used [Bluetrum Downloader](https://gitee.com/bluetrum-tech/bluetrum_tool) 3.3.2. The archive SHA-256 is `f0d97ab76a9950c7b3db9acfe3a8044296af68523d8a5d26d10f1c240e4aa275`. Extract the vendor archive with its DLL directories intact. Put a copy of the generated DCF named `tm21.dcf` alongside a copy of the SDK's `Output/bin/Settings` folder. From that directory in Windows, use the vendor's batch conversion command.

```bat
Downloader.exe -o tm21.fot -i "%CD%\tm21.dcf" -s .\standard.setting
```

REA's static .NET reader identified the x86 assembly (SHA-256 `5f971db351a3bfd16021006e94d9f6099ac5f131275cb9f80535b9dddacbd572`) and a reference to `System.Diagnostics.Process.GetProcessById`. The static method bodies did not reveal the compression algorithm. Under CrossOver, Wine Mono failed on startup and direct launches under .NET Framework 4.8 failed on process ID 0. Running the same unmodified exporter from a foreground WinForms parent under .NET Framework 4.8 succeeded. [Export.cs](Export.cs) provides the foreground parent. Compile with the .NET Framework compiler using `csc /platform:x86 Export.cs`, then run the result in the directory containing Downloader.exe. The local `tm21-pack` bottle uses Microsoft's CLR and a `Downloader.exe.config` file selecting `supportedRuntime version="v4.0"` and `useLegacyV2RuntimeActivationPolicy="true"`. The output file was present while the GUI was still running. Verify the exported bytes separately.

```sh
python3 research/verify_fot.py --compare-stock build/tm21-bench-1.1.0.fot
```

The comparison requires the pinned local stock file. It checks all four checksums, target fields, staging bounds and unpacker equality. It cannot prove that a new application works on this board. The [trial record](../README.md) identifies the exact export that booted.
