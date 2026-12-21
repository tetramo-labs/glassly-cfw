# NIMO OTA container

All four vendor images parse with `scripts/nimo_ota.py`, which validates every
checksum layer and accounts for every byte. This is container evidence only;
it says nothing about what the updater or bootloader accept.

## Layout

The container is the WuQi ADK update format also used by the MemoMind One
(`glassly-memomind-one-cfw/analysis/firmware-format.md`), with two
differences: the outer magic is two zero bytes instead of `ME`, and the
component count is not fixed (4 in 0.1.0.15, 6 in the three later images). The
parser derives the row count from the table CRC and the first stream's header,
and finds the partition-metadata row by its flash range (2, 0): 0.1.x images
put it first, 1.1.x images fourth.

| Field | Offset | Content |
|---|---:|---|
| Outer magic / profile | 0 | `0000 0201 1001` |
| Payload length | 6 | BE32, file length minus 18 |
| Reserved | 10 | zero |
| Outer CRC32 | 14 | BE32 over bytes 18..EOF |
| Inner magic | 18 | LE32 `0xabcd6543` |
| Inner words | 22, 26, 30 | Stock LE32 `1`, `0x1f` (0.1.0.15) / `0x7f` (later images), `0xffffffff` or the combined checksum (1.1.6.4) |
| Stream table | 34 | (N+1) × 16 bytes: unpacked size, packed size, flash start, flash end; one row is the partition metadata, flash range (2, 0) |
| Table CRC32 | 50 + 16N | LE32 over bytes 34 .. 50+16N |
| Streams | 54 + 16N | LZMA-alone (`5d 00 80 00 00`, 32 KiB dictionary) with an explicit LE64 size, one per table row in table order |
| Final CRC32 | EOF − 4 | LE32 over all packed stream bytes |

Each component stream decodes to a 32-byte image header (`0xa4e49a17`, body
length, flags, load address, body CRC32, 0, auxiliary address, 0) followed by
the body. The metadata stream holds a 16-row partition table (type, flash
start, load address, body size, allocation size); every component matches one
row.

## Update eligibility and the 2.1.5.1 experiment

The Glassly iOS and Android drivers offer CFW to stock glasses regardless of
stock version. On stock 1.1.5.1 the can-update handler at `0x041de226` gets
only bytes 0–17. It checks the device profile, battery, staging capacity and
device state. The success path sets verdict 3 at `0x041de4fa`. A refusal here
precedes the first transfer of the inner header. Record the verdict and phase
when investigating a failed install.

MemoMind One stores its packed firmware version at offset 22. The four
NIMO stock builds examined here all put `1` there, including 1.1.5.1 whose
GET_VERSION routine at `0x043009d2` returns `0x10205001`. For 1.1.5.1 the NIMO runtime
builder writes the full word `0x20205001` (2.1.5.1 in that 4/7/9/12-bit
format) and refreshes the outer CRC. Changing only the major nibble of
`1` would encode 2.0.0.1. The installed version and all component headers
stay unchanged. Both revision 16 files are 1,962,591 bytes. Only offsets
14–17 and 23–25 differ.

| Revision 16 container | SHA-256 |
|---|---|
| `nimo-glassly-cfw-16.bin` | `55a0a268b310a879eed3a8039840918492d13052279cce322d2b1b737c3bab49` |
| `nimo-glassly-cfw-16-ota2.bin` | `4e1655852f6c218057fc0becb02d36d1537375b614a4c7261219b7993be92165` |

On 1.1.5.1 the staged-image verifier at `0x042fb532` checks the magic,
counts set bits at offset 26 and verifies table and packed-stream CRCs.
No version comparison was found there. The offline test runs that function
and its CRC code in Unicorn with a simulated OTA session, memory copy and
logging. Both the original and relabelled revision 16 payloads return 0.
Flipping a bit in either CRC returns 16. Reproduce from `projects/nimo`
after building revision 16 with the pinned stock capture present.

```sh
../memomind-one/.tools/rv32-tests-venv/bin/python -I tests/rv32/stock_ota_test.py captures/firmware/nimo-glassly-cfw-16-ota2.bin
```

Whether a newer updater or the bootloader interprets this word as a
version remains unknown. A can-update pass alone cannot settle this.
The OTA 2 image is on the `app-assets` release for Glassly dev. It still
needs a full install on a developer pair running newer stock, checks of
both arms after reboot, the hardware suite and a stock restore. The original
asset remains available for clients pinned to its digest.

Revision 17 uses 1.1.6.4 and labels the OTA word `0x20206004` (2.1.6.4).

## Command 232 and the 1.1.6.4 checksum

In stock 1.1.6.4 the verifier at `0x0433f26c` first calls `0x042c340e`.
With the partition service initialized, it checks the magic, seven-row mask,
bounds and a combined checksum. The little-endian word at file offset 30
must equal the table CRC32 at 146 XOR the compressed-stream CRC32 at EOF−4
XOR `0x46533133`. The old sentinel `0xffffffff` fails. The caller returns 1
on this failure. If the check passes, `0x0433ebe4` independently recomputes
the CRCs. Neither stock verifier requires the major-version change at 22.

The stage 2 completion path at `0x041e0bc6` calls the verifier and passes its
result to `0x041e02aa`. An error there records 4 via `0x041e024e`. Command
232 at `0x041def34` returns status 1, the request sequence and that code.
Thus `01 df 04` is an error with sequence `df`. Other failures can also
set code 4. A can-update refusal is a different, earlier operation.

[The offline test](../tests/rv32/stock_ota_test.py) runs both stock verifiers
with simulated staging memory. It reproduces `01df04` on the 1.1.6.4 code
with stock 1.1.5.1, the revision 16 OTA and a stale checksum on revision 17.
Stock 1.1.6.4 and the corrected revision 17 pass without a stage 2 error.
It stops before the completion callback and exercises the error reply
separately. It does not simulate radio delivery, the peer arm or boot.

## Partition types

| Type | Flash | Load | Role (inferred) |
|---:|---|---|---|
| 0x30 | `0x010000` | `0x14010020` | Bluetooth/system RISC-V image |
| 0x70 | after 0x30 | `0x26000000` | HiFi DSP image |
| 0x20 | after 0x70 | `0x04xxx020` | Main application RISC-V image (LVGL UI, protocol, OTA) |
| 0x90, 0x91 | `0x42c000`/`0x42d000` (0.1.1.1) | 0 | small data (0x90 carries 1,416 bytes in 0.1.1.1) |
| 0xa0 | next | 0 | 0xb0000 data region, empty in the OTA |
| 0x04 | next | 0 | staging area for the OTA (0x28c000 / 0x24c000) |
| 0xc8 | `0x72a000` (0.1.1.1 only) | 0 | 0xc0000 region, empty in the OTA |
| 0xc4..0xc0 | `0x7ea000`.. | 0 | 8 KiB config slots; 0xc2 and 0xc0 carry data |
| 0x07, 0x08, 0x02, 0x09 | `0x7f4000`.. | 0 | tail slots, empty in the OTA |

Application image placement:

| Image | App flash range | Load | Body | Allocation | Headroom |
|---|---|---|---:|---:|---:|
| 0.1.0.15 | `0x254000..0x4ac000` | `0x04254020` | 2,161,680 | 2,457,600 | 295,888 |
| 0.1.1.1 | `0x1b4000..0x42c000` | `0x041b4020` | 2,383,776 | 2,588,672 | 204,864 |
| 1.1.5.1 | `0x1b4000..0x42c000` | `0x041b4020` | 2,505,140 | 2,588,672 | 83,532 |
| 1.1.6.4 | `0x1b4000..0x46c000` | `0x041b4020` | 2,841,980 | 2,850,816 | 8,804 |

1.1.6.4 (2026-12-11, db4148) uses the Release build of ADK 1.3.11.21.
The application allocation grew by 256 KiB. Types 0x90 and 0x91 moved to
`0x46c000` and `0x46d000`. Type 0xa0 now spans `0x46e000..0x4de000`, so
its allocation shrank by the same 256 KiB. Staging still begins at
`0x4de000`. Compared with 1.1.5.1 the application, Bluetooth/system and DSP
bodies changed. All three small data bodies match. The word at file offset
30 changed from all ones to `0xe493386b`. Repacking recalculates it after both CRCs.
See the [container report](../analysis/container-manifest-1.1.6.4.json).

1.1.5.1 (2026-10-27, commit 8e6f7a, built from `new_arch_0827/focus01-glass-dev`)
was rebuilt byte for byte from the
2026-11-09 capture. It keeps the 0.1.1.1 partition map and the WASM runtime
but has no Dynamic Layout page.

The 0.1.1.1 layout shrank the Bluetooth and DSP partitions and grew the
application partition; the two images are not interchangeable at the partition
level, so a CFW must be built against the exact base it targets.

## ISA and platform evidence

Image bodies for the Bluetooth and application partitions start with the same
RV32C reset prologue the MemoMind One uses (`a142 73b0 0230 9302 0008 73b0 4230`:
`li t0,8; csrrc mstatus; addi t0,zero,128; csrrc mie`). The application body
carries:

- WuQi ADK paths (`/builds/adk-internal/bt-service-src/wq-adk/...`) and
  `wq_*.c` drivers (`wq_gatt.c`, `wq_gatts.c`, `wq_ble.c`, `wq_spp.c`,
  `wq_flash.c`, ...).
- LVGL 9.3.0 built from `/home/zgf/code/new_arch/focus01/glass/lvgl/lvgl_9.3.0`;
  the vendor project is called `focus01`.
- OTA: `ota_transport_ble.c`, `ota_transfer_flash_data.c` and `handle_ota_*`
  handlers. The vendor Android app updated `Nimo-4026` from 0.1.0.15 to 1.1.5.1
  on 2026-11-09 (HCI capture in `captures/android-ota-*`) over GATT on the
  classic ATT bearer (L2CAP PSM 31, link MTU 517): requests are
  write-without-response to `2001` (handle 0x10, up to 509 bytes), replies are
  notifications on `2002` (handle 0x12, CCCD 0x13), both in service `7033`
  with the data channel (`2021`/`2022`). Frames use the MemoMind envelope
  `70 07 6e | flags | cmd | len BE16 | body | 33`; requests are `C0` with
  `sequence + parameters`, replies `00` with `status, sequence, result...`.
  Session: device info `02 ff×4` (records: kind 1 = the container's first four
  bytes, kind 2 = two battery percentages), file offset `e1` → (0, 18),
  can-update `e2` + the 18-byte header → 3, enter update `e3` → offset 18,
  4096-byte blocks, per-chunk CRC (1.5 s, staging erase), blocks `e5` as
  492-byte chunks (`offset BE32 | data | CRC32 BE`, own sequence each; the ack
  to the last chunk names the next block, `0,0` at the end), complete `e6` → 0,
  sync status `e8` → 1 then 0 (the second arm), reset `03 00`. 1.93 MB took
  125 s. The iOS vendor app timed out at device info on the same glasses. From
  the Mac, the RFCOMM OTA service (SDP UUID 0x7034, channel 6) answered device
  info on 2026-11-09 as well; the Glassly flasher uses GATT on every platform.
- Only 0.1.1.1 contains the known markers for the Dynamic Layout screen (`[DYNAMIC_LAYOUT]`,
  `cli_dynamic_layout`, "V1 Dynamic", preflight/render rejection logs).
  Both 1.1.x images and 0.1.1.1 contain markers for a WASM application runtime (WAMR-style interpreter strings, `csdk_*` host
  modules: `csdk_h_dash`, `csdk_h_disp`, `csdk_h_render`, `csdk_h_notif`,
  `csdk_h_ota`, `csdk_h_sys`, `csdk_h_time`, `csdk_perm`, `csdk_reg`,
  `csdk_framer`; `installed wasm app='%s' surfaces=%u caps=0x%x`,
  `install msg key=0x%02x`, `wasm: engine up, %u apps mounted`, a mounted
  filesystem with a log volume). Nothing in 0.1.0.15 refers to WASM.

## Reproduce

```sh
python3 scripts/nimo_ota.py inspect captures/firmware/<image>.bin
python3 scripts/nimo_ota.py extract captures/firmware/<image>.bin analysis/extracted/<name>
python3 -m unittest discover -s scripts -p 'test_*.py' -v
```

`analysis/container-manifest-*.json` are the inspect reports (hashes and sizes
only) for the original two images and 1.1.6.4.
