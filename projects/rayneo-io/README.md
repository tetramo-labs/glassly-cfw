# Glassly CFW for RayNeo iO

Custom firmware ("Glassly CFW") for the **RayNeo iO** smart glasses
(Bestechnic BES2800, NuttX-based Strix OS 1.0.8.13 and 1.0.4.12). It patches the stock
application image `nuttx_ap.bin` to add one thing: a Glassly link on BLE business
`0xF0` that drives a 540×220 on-glass page from the phone (the Glassly App) and
forwards touch/crown gestures back. It is the firmware counterpart of the
phone-side RayNeo iO support in the Glassly repo.

**Experimental build `GLASSLYCFW-IO/27`** applies the whole stock depth range
while a Glassly page is open. The change passed [offline tests](docs/V27.md) and
needs hardware validation.

[Revision 26](docs/V26.md) lets the phone set how far the crown turns per step.

[Revision 25](docs/V25.md) keeps the compass calibration when the phone stops
and restarts the compass, and drops it after a magnet has disturbed it.

[Revision 24](docs/V24.md) sends the glasses' microphone to the phone on Strix
OS 1.0.8.13 again. Revisions 21 to 23 left the stock microphone policy in place
there, so the Glassly App heard nothing from the glasses.

[Revision 23](docs/V23.md) addressed a black display on Strix OS 1.0.8.13.
The phone could identify v22 but never received a reply when it opened a page.

[Revision 22](docs/V22.md) changed panel wake handling and built one package
per updater. Its 1.0.8.13 build booted on glasses with the reply failure above.

Revision 21 moved to the stock 1.0.8.13 layout. A user installed it and the
glasses reconnected with a black display. See the [v21 notes](docs/V21.md).

On 2026-12-20 an iPhone installed v20
over stock Strix OS 1.0.7.22. The glasses rebooted, reconnected and answered
IDENT and DIAG. See the [v20 hardware notes](docs/V20.md).

Revision 20 updated the version fields in the AP, BTH and APC1 images.
The phone offered Strix OS `2.0.0.0`. After reboot the glasses reported
`2.0.0.12` and identified as `GLASSLYCFW-IO/20`. The firmware base and
stock restore package for v20 use 1.0.4.12. The stock 1.0.8.13 OTA handler rejects
both packages in [offline testing](docs/V20.md#ota-error-5-on-stock-10813).
Avoid retrying either package on 1.0.8.13. Rollback after v20 remains unverified.

Revision 19 adds an EYES control that turns one eye's picture off while the
other keeps showing the page, for the app's Mono Display settings. Untested on
hardware. See [v19](docs/V19.md).

Revision 18 applies the stock dashboard height and depth while a Glassly page
holds the display. See [v18](docs/V18.md). Neither v18 nor v19 has been
flashed separately.

Revision 17 adds a probe for the stock head detector: a synthetic head event
sent through the sensor hub, and the stock neck monitor state in DIAG. See
[v17](docs/V17.md).

Revision 16 detects head up/down from the accelerometer, since the stock
detector's events never reached the relay on hardware, wakes the screen on a
head-up, and streams accelerometer and gyro samples to the phone. See
[v16 changes and validation](docs/V16.md).

Revision 15 draws cached-font text from its font, decodes images straight into
the canvas, ends the session when the phone link goes down, clips inline text
to its box, keeps a bundle inside its packet's presentation hold, and trims
per-frame work (uplink, static-layer cache, eye-buffer compose, path fills).
See [v15 changes and validation](docs/V15.md).

Revision 14 hides the stock launcher (the app carousel and the board) while a
phone is linked and drops the local long-press close. See
[v14 changes and validation](docs/V14.md).

Revision 13 moves the head-event relay before the stock re-pairing gate and adds
head diagnostics. See [v13 fix and validation](docs/V13.md).

Revision 12 relays real head-up/down events and applies the phone's head-angle
setting to the stock detector. See [v12 changes and hardware validation](docs/V12.md).

Revision 11 fixes asset-upload bounds and holes, retains the previous asset until
its replacement completes and validates, rolls failed PUT/SHOW mutations back,
updates both animated eyes before presenting, and restores PATH MOVE/GLIDE.
It also avoids duplicate rasterization of identical eye scenes, uses aligned
canvas memory operations and packs four L8 pixels per display-conversion step.
See [v11 validation and performance findings](docs/V11.md).

> ⚠️ **Experimental.** Revision 3 is verified on a RayNeo iO (2026-10-09): it
> answers QUERY with IDENT and DIAG from the RNLink receive callback, keeps its
> state pointer in its own RNLink registry entry, opens the Glassly page and
> renders cache-protocol scenes. Four defects found on hardware that day
> (registry lookup, a double free in the message handler, the paired gate,
> hex/decimal message modes) are fixed and guarded by the on-device suite in
> `tools/suite`. Flashing can brick the device and there is no verified
> recovery path. Read [`docs/SAFETY.md`](docs/SAFETY.md) first. The protocol
> knowledge here comes from prior firmware analysis of the stock image; the
> object cache and RLE code are derived from the sibling Even Realities G2
> Glassly CFW sources.

## What it does

* Adds the Glassly CFW link: the record protocol (the same record / message /
  asset formats the G2 Glassly CFW uses) plus a small control channel
  (QUERY/IDENT, PAGE_OPEN/CLOSE, KEEPALIVE), both over business `0xF0` in each
  direction. On 1.0.4.12 the module registers its own RNLink receive table for
  business 0xF0, on 1.0.8.13 it takes it in the stock dispatcher. It advertises
  IDENT `flags = 0xFF` with a valid context. Each packet is `[opt][stream][chunk]`; see `docs/PROTOCOL.md`.
* Object cache (RESET/PUT/SHOW/HIDE) with image/string/font assets, 4bpp RLE,
  the 13 geometry records (lines, rounded rects, circles, triangles, quads,
  beziers, arcs, pies: the G2 rasterizer, `geom.c`) and IMAGE/TEXT_CACHED/
  TEXT_INLINE, rendered into a 540×220 L8 canvas (1-bit panel: gray ≥ 8 → on)
  plus positioned `lv_label`s for text. Revision 4 adds the G2 SHOW ops
  (`anim.c`: GLIDE, TWEEN, MOVE, VISIBLE, FREEZE, FINISH; KEEP/TAG/FREEZE
  flags; SETTLED reports; 33 ms frame timer). No SVG paths or rotation.
* Depth: the panel is binocular and the stock LCDC composer shifts each eye
  by a signed parallax (`rayneo_fb_get_left/right_parallax`, set by the
  launcher's display config `distance`, which the app drives through
  `setDashboardPosition`). Per-element depth would need per-layer parallax in
  that composer (`rayneo_lcdc_layer_fac_depth_update_partial`); not attempted.
* ANCS relay: the iOS notifications the stock firmware reads over ANCS are
  forwarded to the phone as JSON (`ancs.c`, one retargeted call), so the
  Glassly App can show them its own way; the stock on-glass popup is untouched.
* A phone-initiated page with a 120 s lease and a 100 ms service timer, gated on
  `paired() && isBussinessIdle()`.
* Gesture forwarding: click → single_tap, two clicks < 300 ms → double_tap, long
  press → tap_then_hold, crown detents → swipe_up/down (the turn per step is set with CROWN).
* IDENT identity probe so the phone can classify the firmware and learn the
  canvas size, chunk size, store size and whether compressed records are
  accepted.

See [`docs/PROTOCOL.md`](docs/PROTOCOL.md) for the wire format and
[`patches/hooks.json`](patches/hooks.json) and
[`patches/hooks_legacy.json`](patches/hooks_legacy.json) for the hook addresses.

## Build

```
./build_cfw.sh
```

This creates `./venv`, downloads and verifies the two pinned stock OTA archives
into `./cache`, applies the committed patch sets (`patches/cfw_patches*.json`) to
each `nuttx_ap.bin`, verifies the patched-AP hashes, repacks the four OTA
archives deterministically, and writes `build/pins.json`.

Outputs in `build/`:

| File | What |
|---|---|
| `rayneo-io-glassly-cfw-27.ota.zip` | experimental CFW for the Strix OS 1.0.8.13 updater |
| `rayneo-io-glassly-cfw-27-legacy.ota.zip` | local build for the 1.0.4.12 updater, unavailable in the app |
| `rayneo-io-stock-1.0.8.13.ota.zip`, `rayneo-io-stock-1.0.4.12.ota.zip` | the stock OTA for each updater, repacked by the same tool |
| `rayneo-io-stock-1.0.7.22.ota.zip` | the stock step from 1.0.4.12 to 1.0.8.13, made with `tools/ota_pack.py repack-stock` from the RayNeo download (SHA-256 `2f040d67…b78b`); `build_cfw.sh` does not build it |
| `pins.json` | sizes + SHA-256 of the packages, the AP SHA-256/MD5s, the revision |

The patch set is committed as JSON and applied with **pure-stdlib Python**
(`patches/apply_patches.py`), so the build reproduces the pinned image with or
without a clang cross-compiler. When clang is present, `build_cfw.sh` also
regenerates the patch set and checks it still matches the committed one. Running
the build twice on one machine produces byte-identical archives (deflate level
9, fixed timestamps, original member order). Deflate output can differ between
zlib versions, so **the pins are the ones `./build_cfw.sh` produces on the
release machine**. Use the published ZIP hashes for the app downloads.

### Regenerate the patch set after editing the C

```
./build_cfw.sh --update-patches     # needs a clang that targets thumbv8m.main
```

`patches/build.py` compiles the single-TU module, resolves its internal
relocations with no cross linker (absolute `MOVW/MOVT`, `ABS32`, intra-module
`BL/B.W`), appends it 32-byte aligned after the stock image, and relocates the
build-info footer. The build verifies the stock AP hashes and checks each firmware
binding of `patches/bases.py` against a stock call or pointer.

## Flash

The **Settings → Custom firmware** screen of the Glassly App picks the package for the glasses, runs
the OTA flow (business 9) and downloads the pinned CFW and stock ZIPs
from the `app-assets` release. Do not flash by hand.

On the 1.0.8.13 build, **Stock firmware** offers the original RayNeo image
with the same Strix OS version, 1.0.8.13. The patched updater accepted
the offer and the 23-row stock manifest in emulation. Installation and reboot
remain unverified on glasses. The legacy build reporting 2.0.0.12 uses a
different updater and needs its own 1.0.4.12 stock package.

**Before flashing:** charge to ≥ 50 %, keep the phone beside the glasses, and
never interrupt the transfer. See [`docs/SAFETY.md`](docs/SAFETY.md) — there is
no verified recovery path.

## Test

```
./venv/bin/python -m pytest tools/            # protocol codecs + state machine
bash tools/host/run_cache_tests.sh           # uploads, transactions, animation, flat-eye reuse
bash tools/host/run_memory_tests.sh          # aligned memory ops + LCDC pixel packing
bash tools/host/run_session_tests.sh         # link loss, wake takeover, PAGE_OPEN renewal, uplink ring
bash tools/host/run_eye_tests.sh             # EYES: one eye black, the other composed, side swaps
bash tools/host/run_crown_tests.sh           # CROWN: units per step, limits, room in the uplink ring
./venv/bin/python patches/apply_patches.py --verify   # patch replay round-trip
python3 tools/check_arm_link.py               # stock receive code -> module (Unicorn)
python3 tools/check_arm_uplink.py             # queued replies through the 1.0.8.13 sender (Unicorn)
python3 tools/check_arm_restore.py            # same-version stock offer and manifest (Unicorn)
python3 tools/check_arm_display.py            # stock screen power code with a page open (Unicorn)
python3 tools/check_arm_depth.py              # the phone's height and depth JSON -> both eyes (Unicorn)
python3 tools/check_arm_mic.py                # stock remote microphone open with and without the gate patch (Unicorn)
cd tools/suite && swift run rayneo-io-suite   # on the glasses: link, cfw, page, scene (after every flash)
```

Flash and poke at the glasses from a Mac with the Glassly SDK's harness
(`glassly/mobile/modules/bluetooth-sdk/tools/rayneo-io-mac`: `rayneo-io flash
cfw`, `probe`, `monitor`); the suite reuses its driver. See
[`tools/suite/README.md`](tools/suite/README.md).

## Repo layout

```
build_cfw.sh            full build: download, verify, apply, repack, pin
requirements.txt        deps for the tests + on-device probe (bleak, pytest)
patches/
  patches_main.c        single translation unit; includes the modules below
  cfw.h                 shared types, verified firmware-call wrappers, forward decls
  mem.c                 freestanding mem*
  ctx.c                 heap singleton; pointer kept in an RNLink registry entry
  geom.c scene.c        geometry rasterizer (G2 port); object cache + shape records + L8 render
  link.c                business 0xF0: RX callback, records, zlib, control, uplink; registration shim
  anim.c                SHOW ops, easing, frame timer, SETTLED (G2 port, revision 4)
  page.c input.c ident.c  page lifecycle/lease, gesture capture, IDENT/DIAG/PAGE replies
  ancs.c                ANCS relay hook (notification JSON -> 0xF0 ANCS records)
  launcher.c            launcher home hooks (no app list or board while a phone is linked)
  symbols.json          historical 1.0.4.12 symbol table
  bases.py              the two stock images: addresses, hook sites, update layout
  build.py              clang -> single blob, no-linker reloc resolver, AP splice
  gen_patches.py        build.py -> committed cfw_patches*.json
  apply_patches.py      pure-stdlib replay of cfw_patches*.json (+ --verify)
  cfw_patches*.json     committed patch sets (the source of truth), one per stock image
  hooks*.json           every patched address, length, displaced bytes, purpose
tools/
  ota_pack.py           deterministic OTA (un)packer; updates the manifest rows
  check_arm_*.py        run the patched images in Unicorn
  probe.py              bleak: scan, version exchange, QUERY -> IDENT, test frame
  test_protocol.py      pytest: CRCs, AA55 frame, RLE, packet/record/cache model
  suite/                Swift: the on-device acceptance suite (needs a glassly checkout beside the flasher monorepo)
docs/                   PROTOCOL.md, HOOKS.md, SAFETY.md
cache/ build/ venv/     gitignored
```

## License

MIT (see [`LICENSE`](LICENSE)), matching the Glassly App. The stock firmware
image this repo patches is RayNeo's and is never redistributed here.
