# GLASSLYCFW/17 for NIMO 1.1.6.4

**Development build, tested offline.** The [app-assets release](https://github.com/tetramo-labs/glassly-cfw/releases/tag/app-assets)
contains the CFW and unmodified stock 1.1.6.4 for Glassly dev. The published
downloads matched the local files byte for byte. No transfer, boot or
recovery test has taken place on glasses for this revision. The last
physical acceptance recorded in this project is revision 10 on 1.1.5.1.

The supplied [stock image](../analysis/container-manifest-1.1.6.4.json)
is the December 11 Release build db4148. The [revision 17 manifest](../analysis/cfw17-manifest.json)
records the exact input, output and source hashes. The local output is
`captures/firmware/nimo-glassly-cfw-17-ota2.bin`.

## What changed

The [vendor layout](firmware-format.md) gives the application 256 KiB more
flash, but the new body grew by 336,840 bytes. Only 8,804 bytes are free.
The runtime needs 48,811 bytes. Revision 17 fits inside the existing body by
packing the stock Hangul font's glyph records. The partition table, DSP,
Bluetooth/system and small data streams stay byte-identical to the download,
including their compressed bytes. The application still loads at `0x041b4020`.

The 11,537 records, including glyph zero, use 39 distinct combinations of
advance, box size and offsets. Each group of eight records now shares a
bitmap base and uses a byte offset and a metric index per glyph. The table
shrinks from 92,296 to 29,172 bytes. The font's two callbacks look up the
original glyph ID and give the stock bitmap decoder a local descriptor.
The original character maps, pixel data and all other fonts are untouched.
The build reconstructs and compares every original record. The RV32 test
compares stock and patched metrics, raw bitmap pointers and decoded A8 pixels
for every one of the 11,536 mapped characters, plus missing-character cases.

The stock heap starts 67,664 bytes later. The renderer sizes the asset store
at acquire and can fall back from 64 to 48, 32 or 16 KiB. This leaves room
for vector rendering and transaction rollback. Scene allocations retain the
48 KiB stock reserve. Identity advertises the maximum, and mode 41 RESET
returns the allocated KiB. A large scene can hit capacity sooner on this
base. The 126,856-byte constrained test subtracts the entire static heap
reduction from a 1.1.5.1 measurement. Actual free memory remains unknown.

## Port notes

| Item | Address or range, end exclusive |
|---|---|
| Stock application | `0x041b4020..0x04469d9c` |
| Packed glyph records | `0x0443ea88..0x04445c7c` |
| Runtime slot, 63,120 bytes | `0x04445c80..0x04455310` |
| Font callback pair | `0x04455310` |
| Startup RAM copy | `0x041b4084` to `0x02000000`, length `0xfa90` |
| Global pointer | `0x02012128` |
| Front and back GRAY4 buffers on each arm | `0x020358c4..0x0205a764` |
| Back and front indices | `0x02012a77` and `0x020120a6` |
| Zeroed runtime state | `0x020ac6c4..0x020ad6c4` |
| Breadcrumbs kept through warm reset | `0x020ad6c4..0x020ad7c4` |
| Remaining heap | `0x020ad7c4..0x020fefc0` |

[The profile](../scripts/stock_1164.py) pins the image digest, hook witnesses,
heap carve and framebuffer users. [The gates](../runtime/nimo/entry.S) replay
the instructions displaced by each hook. The command table now has 77
rows and still leaves 0x7E unrouted. The panel flush passes the row count in
s1 and width in s4. The UI dispatcher saves a 416-byte frame, requiring a
ten-byte hook over three complete instructions. The accelerometer batch count
moved to s0 minus 564. The input, display, notification, IMU, ambient light,
built-in text and mono display commands keep the revision 16 wire format and idle display timer.

## Reproduce offline

From `projects/nimo`, with the gitignored vendor image and xPack RISC-V GCC
15.2.0-1 available, run the following commands. The builder also looks in the
sibling MemoMind project's toolchain directory. The archived tree supplies
the pinned G2 reference at `e889569fe77775ed5822af6f7e47210f2984f15d`.
The test runner uses the sibling project's Unicorn environment by default.

```sh
python3 scripts/build_runtime.py captures/firmware/ota-1.1.6.4-20261211221840-db4148.bin 17
reference=$(mktemp -d)
git -C ../.. archive 9ba340c tests/g2_compat/UPSTREAM.json tests/g2_compat/upstream | tar -x -C "$reference"
python3 tests/run_tests.py --revision 17 --g2-source "$reference/tests/g2_compat/upstream" --output captures/verify-17
```

The offline suite checks the container, string edits, linked runtime,
portable graphics, native adapter and the application extracted from the
rebuilt OTA. It replays the [67 hardware steps](../tests/hardware/steps-17.json)
on both simulated arms. The emulator mocks stock services such as the panel,
sensors, BLE and OS. Revision 16 on its original base also reproduces
[the dev image](firmware-format.md#update-eligibility-and-the-2151-experiment) byte for byte.

The 2.1.6.4 OTA label is separate from the installed 1.1.6.4 base.
Both stock verifiers accept the rebuilt payload. The [1.1.6.4 checksum](firmware-format.md#command-232-and-the-1164-checksum)
at offset 30 changes from `0xe493386b` to `0x0411e86f`. The old revision 16
and stock 1.1.5.1 images reproduce the command 232 failure in 1.1.6.4.
Run the test with both stock captures and the previous dev image present.

```sh
../memomind-one/.tools/rv32-tests-venv/bin/python -I tests/rv32/stock_ota_test.py captures/firmware/nimo-glassly-cfw-17-ota2.bin
```

A refusal at can-update precedes the transfer of the inner header. A
nonzero status for command 232 (0xE8) comes from the installed firmware
during arm synchronization before reset. Neither case proves the new
runtime started. Reconnect and check the installed version before retrying.

## Before general release

The vendor moved partitions 0x90, 0x91 and 0xa0. Offline checks cannot
establish whether the full update migrates saved data or permits a
downgrade. Establish a recovery path on a developer pair before a first trial.
Verify both arms boot, reconnect, report the expected identity and retain
settings. Record the free heap, largest block and negotiated store capacity.
Check the stock Korean UI, both panels, touch, notifications, sensors,
microphone, sleep and wake, then verify recovery before distribution.
