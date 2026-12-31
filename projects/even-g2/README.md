# g2flash

`g2flash` is a utility for installing firmware on Even Realities G2 smart
glasses, as well as a collection of firmware modifications that add features and
fix limitations of the glasses. The modifications themselves are made with
[Faceclaw](https://github.com/jimrandomh/faceclaw) in mind, but can be used by
any software that communicates with the G2 glasses using their BLE protocol. If
you are using this with Faceclaw, you can either use this tool to apply the
firmware mods, or use the flashing tool built in to Faceclaw's onboarding
process (both versions install the same firmware image). Installing using
Faceclaw is a bit more user friendly than installing using g2flash.

This repository contains patches applied to firmware, but does not contain the
Even Realities firmware itself. The `build_cfw.sh` script will download the base
firmware from Even's CDN, apply patches, and verify that the resulting firmware
has the expected hash for you.

Flashing a custom firmware will void your warranty. This tool will require you
to acknowledge that you are voiding your warranty when you run it.

DEVELOPING YOUR OWN FIRMWARE MODS IS MUCH RISKIER THAN INSTALLING FIRMWARE THAT
HAS ALREADY BEEN TESTED. If you are considering writing firmware mods and you
can complete a project using only phone-side changes, you are almost certainly
better off doing it that way. It is a bad idea to work in this codebase using a
non-frontier language model, or without a proper coding harness, or a
nontechnical user steering.

Changes that involve overwriting parts of the existing firmware are more risky
than changes to the existing C extension files. Changes that run or affect
behavior prior to receiving any custom messages are especially risky, because
if you make the glasses crash on boot, they won't be able to accept an OTA
update. Rebasing the mods onto a new base firmware is an especially hazardous
operation, since it requires updating every firmware offset correctly and not
missing any.


## Modifications

Custom messages reach the glasses over **private SID `0xf0` message streams**
(merged from upstream `Faceclaw/4` through `Faceclaw/14`); since revision 31
the stock EvenHub image path is no longer patched at all, so no image
container is needed and no mode-prefixed payload is accepted there. A stream
of five-byte-header records (`[flags][len:u16][crc16]` + body) is
reconstructed across arbitrary packet boundaries before any TPL reassembly,
on each lens the options byte selects (the other lens receives it over the
frame bridge, in arrival order), and a processing ACK or NACK returns through
the BLE ingress lens with a three-entry history so a lost reply never
re-executes a command. Compression is done at the transport level (a
persistent inflater per ingress lens, reset with `RESET_CONTEXT`), the decoded
CRC-16 is checked, messages can be up to 65,535 bytes and need no EvenHub
layout; modes 3/6 carry plain RLE. All commands dispatch through one owned
640x480 packed-4bpp shadow under one mutex. `python3 send_message_probe.py
--dry-run` shows the packet splitting; run it with your usual connection URL
to exercise the path (the default payload is a mode-7 no-op and the debug
overlay shows the last received size and CRC).

Mode 11 cleanup releases the shadow and the object cache (descriptors and
asset store) once pending display refreshes have finished.

Image traffic is compressed with
zlib+RLE. Screen contents can be up to 640x480 (larger than the screen area
supported by the stock firmware), you can update dirty rects rather than
updating the whole screen at once, and you can send messages which perform
rect-to-rect copies for low-bandwidth scroll animations. A changed-region
update refreshes only the panel rows it touched over QSPI rather than pushing
the whole 640x480 panel each frame, and the zlib inflate stream and its 32 KiB
window are kept alive for the whole session (reset per frame) instead of being
allocated and freed on every update. Because this mode
writes directly to the framebuffer without going through EvenHub's
screen-update functions, stock containers do not contribute visible content
while the direct framebuffer lease is held. A lease-scoped asset store (400 KiB
from revision 78, up to 256 KiB on the EvenHub heap before) holds RLE images, cached fonts and
strings that the phone uploads once through the object cache; the whole store
is addressable, and the wire never carries a raw storage offset, only 32-bit
asset ids. Modes 19/20 draw an image asset or a string with a font asset into
the shadow. Memory layout otherwise matches upstream (revision 34): the shadow
and the transport's buffers live on heap 13, and the retained scene renders
into that shadow rather than a frame of its own. The debug overlay's fourth
line reports why a message was refused (NACK reason, failing mode, failed
malloc size and heap). Upload chunk lengths remain 16-bit. Cached draw
commands carry an options byte whose low nibble selects the top output color;
bit 4 makes source color 0 transparent, and bit 5 reverses the proportional
16-entry color ramp.
Image-handler mode 15 draws a length-prefixed UTF-8 string with the glasses'
built-in 20 px font chain and its default pair kerning. Its payload after the
mode byte is `[x:u16][y:u16][options:u8][strlen:u8][UTF-8 bytes]`; options match
the cached draw commands, and inline bytes 1–31 adjust x by -10 through 20 just
as they do in cached-font mode 20.

The Glassly build of this firmware adds vector shapes, a retained object cache
and firmware-side animation on top of the asset store:

 * Mode 36 draws a list of shape records straight into the shadow:
   `[36][count][records]`. A geometric record is
   `[type][flags][color][width][p0..p7 as int16 LE]` and covers hairline and
   wide lines, plain and rounded rectangles (fill or stroke), circles and rings,
   triangles, quads, quadratic and cubic beziers, arcs and pie sectors; image
   and text records reference assets by id (built-in 20 px font with the string
   carried inline in the record and clipped to its box, a string asset, or a
   string drawn with a font asset). Coordinates are signed pixels and everything
   clips to the 640x480 panel. Mode 36 composes inside a mode-8 batch like modes
   15/19/20. See `patches/shapes.h` for the record layouts.
 * Modes 37-41 are the retained object cache (revision 38). Every drawable is a
   versioned object with a stable 32-bit id, and images, fonts and shared
   strings are versioned assets; both stay resident after the view that showed
   them is hidden, and the least recently used unpinned ones are evicted when
   room is needed (256 objects, 256 assets, a 400 KiB store). A PUT (37) defines
   or updates objects and assets, a SHOW (38) validates an ordered list of
   (id, version) references, applies animation ops (move, glide, tween, rotate,
   freeze, finish, visibility, each with a CSS-style cubic-bezier easing) and
   presents; a HIDE (39) freezes and blanks without flushing anything; STATE
   (40) returns the mutation revision, journal deltas or a paginated inventory;
   CONTROL (41) resets the cache to a session epoch, drops objects or sets the
   frame period. Reopening a hidden dashboard is therefore one SHOW of
   references, with no definitions, asset uploads or warm-up. Every cache
   message carries a session epoch and a request id; each lens answers with a
   transport reply (kind 5) naming the outcome (applied, stale epoch, missing
   references, capacity, refused) before its ACK, and a repeated request id is
   acknowledged without running its motion twice. A tagged SHOW still reports
   settings field 129 when its animations settle. The wire formats, the
   eviction and transaction rules and the reply layouts are documented at the
   top of `patches/scene.c`; `demos/object-cache.ts` is the reference encoder.

All of these are implied by the firmware revision (see below); there are no
per-feature capability tokens.

Revision 21 adds retained compound SVG paths (mode-37 op 8) and duration-based
rotation of geometric shapes and paths (op 9). Paths support nonzero/even-odd
fills with holes, quadratic/cubic curves, and the existing move/scale/color
tweens. Rotation uses fractional unwrapped angles and an independent animation
channel, so shapes can move and rotate concurrently. The wire contract accepts
compiled paths, not XML; text/image rotation and path morphing are not included.
See [the protocol and test instructions](patches/VECTOR_PROTOCOL.md).

Revision 24 moves the local graphics packets to modes **36/37/38** and ANCS
fields to **125/126**, leaving upstream's sensor modes 16/17 and fields 105/106
unmodified. All record formats and operation numbers stay the same. Clients
must use the new numbers; old graphics packets are no longer accepted. See
[the wire mapping](patches/UPSTREAM_COMPATIBILITY.md).

Revision 25 drops the feature tokens: the field-100 string is just
`GLASSLYCFW/<n>`. Revision 26 makes upstream's fast BLE profile (7.5 ms
connection interval, slow mode disabled) a runtime choice through settings
field 127, defaulting to stock behaviour, and reports it in field 128.

Revision 31 removes the stock image-message hooks (snapshot FIFO, deferred
consumer, immediate ACK, 576x288 lift, per-message zlib and the BMP loader)
and the 16-bit texture modes 12/13/14: custom commands arrive only over the
SID `0xf0` transport, and shape records draw cached text with a mode-20 font.
Clients on the old path get no response (the stock firmware image handler
runs); there is no migration.

Revision 30 merges upstream jimrandomh/g2flash main (`Faceclaw/4` through
`Faceclaw/14`, ported from its 2.2.9.22 base to 2.2.10.10): the SID `0xf0`
transport, transport-level compression with range ACKs, modes 18/19/20 over a
256 KiB texture cache, compass calibration preservation, free/max heap
statistics on the debug overlay and an owned panel shadow. Unlike upstream,
the stock image path is not stripped; both paths stay live.

Revision 27 makes panel ownership explicit. Any raster mode (3/6/9/15/19/20/36)
stops and freezes a running scene animation and takes the panel over; in
revision 38 that is an implicit HIDE (the objects leave the active list and
stay cached). A SHOW with the TAG flag reports settings field 129 =
`[requestLo][requestHi]` once every animation it started has ended (immediately
when none did, or when a raster mode takes over). Cache messages are accepted
inside a mode-8 bundle, where a SHOW or HIDE renders into the shadow the bundle
presents.

Revision 38 replaces the 128-slot scene (modes 37/38) and the raw texture
writes (mode 18) with the retained object cache described above. There is no
compatibility path: phone apps, demos and replay tools speak only the new
format, and a revision mismatch is reported through the field-100 string. Lease
loss and release no longer free the store from the settings thread; they mark
the cache lost and the memory is reclaimed under the display gate by the next
handler or display refresh. `docs/retained-object-cache-plan.md` records the
design; the acceptance tests live in `patches/host/shapes_host_test.c`.

Revision 41 keeps the two lenses' animations in step. A record of a SID-0xf0
stream may address a subset of the stream's lenses: the phone sends a frame's
left and right SHOWs (which differ whenever the global depth setting or an
element's depth offsets the lens windows) as the two records of one stream, so
both lenses apply them on the same packet arrival instead of the right lens
starting one ACK round trip after the left. A lens skips a record not
addressed to it without touching its inflate context (the phone frames every
exclusive record, and the one after it, with `RESET_CONTEXT`), and the ACK
ordinal counts every record. GLIDE and TWEEN progress is now elapsed time
(`frames` x the frame period), like ROTATE, so a lens that skipped a tick while
its display task was busy catches up on the next render instead of staying a
frame behind. The offline checks are in `patches/host/transport_host_test.c`
and `test_clock_tweens` in `patches/host/shapes_host_test.c`.

Run the complete offline suite with
`python3 patches/host/run_vector_tests.py --out /tmp/g2-vector-tests`.
It tests the firmware C under sanitizers and replays the standalone shape and
Bad Apple SVG payloads before any mobile integration. Every message and frame
tick of the shapes and vector suites is followed by a check of the object
cache's invariants (store bitmap, reference counts, asset bytes and kinds, the
active list), and `patches/host/cache_fuzz_host_test.c` sends random cache
traffic under the same checks, with lease loss and a heap that can give only a
smaller store or rollback workspace. The suite runs its default seeds; for
more, build it as its header says and pass `first count [steps]`. After installing revision
38 on the glasses, `cd demos && bun vector-suite.ts --device` runs the visual
suite; add `--bad-apple` for the vector video demo.

Revision 20 adds an ANCS relay. On iOS the stock firmware already reads the
phone's notifications through the Apple Notification Center Service (the right
lens subscribes; the phone app itself never can) but only tells the app which
app posted one. The relay taps the stock ANCS client before its whitelist and
its 63-byte title copies and forwards every notification to the phone as
private sid-0x09 field-125 records: the Notification Source event (added,
modified, removed, with flags, category and UID), each attribute (app id,
title, subtitle, message, message size, date, action labels; chunked so no
message exceeds 150 bytes) and the app's display name. The phone enables it
with a fail-open 90-second lease on field 126 (`['A','N',1,op]`: enable,
disable, query, perform a positive/negative action on a UID, renew). Records
are queued on the BLE stack task and drained by a timer, so a slow link drops
whole records (counted in the STATUS reply) rather than stalling the stack. The
full contract is at the top of `patches/ancs_relay.c`.
`demos/shapes-demo.ts` exercises all three modes, and
`patches/host/shapes_host_test.c` renders every primitive on the host so the
rasterizer and easing math can be checked without glasses.

The firmware also adds a microphone control plane (capability tokens `micctl`,
`micmc`, `micraw`). Each temple carries a front + rear microphone pair, and the
stock firmware only ever sends the phone a mono 16 kHz LC3 stream. The mic
extension lets the phone choose, per temple, the capture front end (codec vs
PDM), which of the pair's microphones are used, the codec (LC3 vs raw PCM
passthrough), sample format/rate, and LC3 bitrate, over a private
settings-channel message (sid 0x09 field 103), with live read-back on field 104
so a UI (e.g. SybilSight's glasses -> microphones menu) can display and confirm
the active configuration of both temples. When armed, capture is streamed as
`'SM'` frames carrying the multi-channel samples, a millisecond timestamp, and
the on-device SSR + TDOA angle estimate — everything a phone-side beamformer
needs to do direction-of-arrival processing across the four microphones,
fused with the compass/IMU heading the firmware already forwards. On a
bilateral pair the right temple relays its two encoded channels to the left
over the wired inter-temple link (the audio manager's common-data channel), so
the phone receives all four microphones as one four-channel LC3 stream on a
single Bluetooth connection rather than pairing two independent per-temple
streams; each relayed chunk carries the inter-temple time offset the left
temple measured, and a relay-statistics record (`'RS'`) reports pairing and
loss so a dropped chunk shows up as a sequence gap on the phone instead of
vanishing silently. Because the stock BLE message queue drops a streaming
notification without warning once it is half full, the relay withholds and
counts a frame when the queue nears that watermark instead of feeding the
silent drop. Streaming is
held by a fail-open 90-second renewal lease, so mics can never be left running
when the phone goes away. Bringing up the capture hardware is additionally
gated behind an explicit arm flag because several of the recovered stock audio
entry points are ABI-inferred and must be validated on hardware first; see the
[`mic_control.c` contract](docs/firmware-notes.md#patchesmic_controlc).

The firmware also enables LE 2M PHY support and offers a phone-selectable
link speed: settings field 127 (`['B','L',1,op]`, sent to each lens) picks
balanced (op 0, the default: 15-30 ms, never slowed while the phone owns the
display), fast (op 1: 7.5 ms / latency 0, slow mode suppressed, at a battery
cost) or battery saver (op 3: 45-90 ms / latency 0 while the display is blank).
Op 2 is a query. Without a live framebuffer lease the balanced link keeps the
stock one-minute slow-mode timer. Every settings read
reports the state in field 128, including the interval the central actually
granted. Mode 11 cleanup returns the link to balanced. It also asks the
controller for LE Data Length Extension (251-byte link-layer payloads) on the
phone link when a microphone session arms, so a four-channel audio
notification travels in a single radio packet instead of several — the stock
host never raises its own transmit length. Connection parameters still depend
on the phone; it must request 2M PHY, must agree to the short connection
interval, and (for the larger data length) must not refuse the length update.
See `patches/ble_link.c`.

Some other features this has (used by Faceclaw, but the exact API may not be
fully documented):

 * Receive ring and temple-touchpad long-press and long-press-release as regular
   source-qualified gestures, rather than opening a modal offering to quit
 * Receive 2.2.10's tap-then-long gesture as distinct private event type 11 and,
   while the framebuffer lease is held, suppress its incompatible stock Menu path
 * Play sound effects with the piezo buzzer
 * Receive on-head detection wear/unwear events, to trigger a lock-screen
 * Use the magnetometer as a compass. Since revision 30 (upstream `Faceclaw/14`)
   the current magnetic calibration accuracy is preserved across IMU
   reconfiguration while the Faceclaw framebuffer lease is valid, including
   compass stop/start cycles, instead of being reset to zero by the stock
   sensor-parameter setter.
 * Read the ambient light sensor (a TI OPT3001 on the master temple) and,
   optionally, run it in a "passive" mode where the firmware polls the sensor
   for the phone but the stock auto-brightness adjuster never steps the panel,
   so the phone can implement its own brightness policy (image-handler mode 16;
   readings arrive as settings-channel field 105). See the contract comment in
   `patches/als_sensor.c`.
 * Take over the wakeword ("hey Even") and replace what it opens with a
   different phone-side transcription and AI agent pipeline
 * Take over the screen-wake even on the dashboard, so that you can end the
   EvenHub session (putting the glasses in a low-power mode) and return to
   Faceclaw with a double-tap
 * While the glasses are in that low-power mode (no app on screen), also
   report the single tap, long press and long-press release that the stock
   display thread drops, so the phone can show a lightweight sleep-time
   display (Faceclaw's Glanceboard) without a full wake
 * Report the head-up (IMU head-tilt) wake distinctly from the double-tap
   wake, and while an EvenHub page is on screen forward the head lift (sys
   event 12) and the head returning (15) from the foreground UI dispatcher,
   so the phone can open and close its own dashboard on them

The SID `0xf0` transport described above needs `GLASSLYCFW/31` on both lenses;
`send_message_probe.py` documents the packet format, lens selection and ACK
verification in its docstring and `--help`.

Glasses with a custom firmware identify themselves with the version number of
the stock firmware that the modded version is based on, with an extra field in
the settings-response message (protobuf field 100) carrying a firmware revision
string of the form `GLASSLYCFW/<n>` (upstream Faceclaw builds use `Faceclaw/<n>`
with the same scheme). See `settings_send_wrapper` in `patches/settings_ext.c`.
`<n>` goes up each time the firmware contract changes and is not kept in sync
with Glassly phone-app versions; the phone app requires a specific revision and
offers to reflash when the installed one is older. Older builds advertised
`GLASSLYCFW/<n>` or `EVENCFW/<n>` followed by feature tokens instead. If writing
your own firmware and your own phone software to go with it, use a different
prefix, and assume that firmware is only compatible if you recognize the exact
string.

From revision 78 this firmware does not work with the official Even Realities
app. Even's dashboard, navigation, teleprompter, translate, Conversate,
terminal, quick list and health apps are gone, and their code space and memory
hold Glassly's own code and data. Install the stock image to use the Even app.

Custom firmwares are currently _not_ expected to be compatible with each other.
When you update Faceclaw, you should update the firmware at the same time. If
you are writing your own software that relies on custom firmware, you probably
want to specify a particular CFW version. (This will probably change in the
future, when there is less new stuff still to be added.)

This firmware does not change how OTA updates are installed. Go back to stock by
installing an unmodified firmware image with the Glassly App, the Flash Tool or
g2flash.


## Using the Flash Tool

`g2flash.py` flashes firmware onto Even Realities G2 smart glasses by
reimplementing the official app's BLE flash protocol. It is the tool used to
push custom firmware (a patched `*_cfw.bin` image) onto the device.

> **WARNING — this voids your warranty and can brick the glasses.**
> Flashing custom firmware over the OTA path carries a real risk of bricking
> the device. The tool makes you type `my warranty is void` at an interactive
> prompt before it will write anything (use `--my-warranty-is-void` to skip the
> prompt for automation). Only proceed if you understand and accept the risk.

## Quick start

```bash
cd g2flash
./build_cfw.sh                       # set up venv, download stock fw, patch, verify
./venv/bin/python g2flash.py -c g2://local -f g2_2.3.0.24_cfw.bin
```

`build_cfw.sh` does the whole build: it creates `./venv` with the flasher's
dependencies, downloads the stock **G2 2.3.0.24** firmware from Even's CDN,
applies the patches in `patches/`, and verifies that both the download and the
patched result match pinned SHA-256 hashes (so a clean run proves you got
exactly the reviewed image). Run `./build_cfw.sh --help` for options
(`--skip-venv`, `--force-download`). Then flash as shown above — see
[Usage](#usage) for connection strings and safety flags.

## What's in this directory

- `g2flash.py` — the flasher.
- `build_cfw.sh` — one-shot venv setup + download + patch + verify (see above).
- `patches/` — the patch sources and tools:
  - `cfw_patches.json` — the **committed patch set**: a list of
    offset/expected-old/new byte patches (plus base + output SHA-256s) that turns
    the stock image into the CFW image. This is the source of truth for the build.
  - `apply_patches.py` — replays `cfw_patches.json` onto the stock image. **No
    compiler** — pure Python stdlib, so it runs anywhere (a phone, a fresh box).
    This is what `build_cfw.sh` uses to produce the image.
  - `gen_patches.py` — compiles the injected code with **clang** and (re)generates
    `cfw_patches.json`. Run it after editing the patch sources:
    `python3 patches/gen_patches.py g2_2.3.0.24.bin patches/cfw_patches.json`
    (or `./build_cfw.sh --update-patches`), then commit the JSON.
  - `patch_compress.py` — the all-in-one patcher (576 carrier lift + image
    compression + direct framebuffer presentation + capability field);
    `gen_patches.py` calls it to build the ops.
    Defines live patch sites; stock function and RAM references also live in
    the C sources. `audit_stock.py` checks their reviewed inventory and stock
    byte guards in `stock_abi_230.json` before generation. See the
    [2.3.0.24 rebase review](docs/firmware-rebase-2.3.0.md) for every migrated
    site, nearby behavior changes, and validation of Faceclaw/17. This fork's
    earlier 2.2.9.22 -> 2.2.10.10 rebase is in `patches/REBASE-2.2.10.10.md`.
  - `build.py`, `*.c` — the C→position-independent-Thumb pipeline and sources
    for the injected firmware code (compiled by `gen_patches.py`; the resulting
    machine code lands in `cfw_patches.json`).
- `requirements.txt` — the flasher's Python dependencies.

Firmware images (`g2_2.3.0.24*.bin`) are **not** checked in — they are Even's
firmware, so you build them locally with `build_cfw.sh`.

## Requirements

- Python 3.x
- One of two transports to reach the glasses:
  - **local** — this machine's own Bluetooth radio, via the `bleak` package.
  - **droidbridge** — a bonded Android phone running
    [DroidBridge](../droidbridge) that forwards GATT over HTTP/WebSocket; uses
    the `websocket-client` package.

Third-party Python dependencies:

| Package            | Needed for                          | Imported as |
|--------------------|-------------------------------------|-------------|
| `bleak`            | `g2://local` transport              | `bleak`     |
| `websocket-client` | `g2://droidbridge` transport        | `websocket` |

Both are imported lazily, so you only need to install the one for the transport
you actually use. Firmware parsing, validation, and `--recompute-checksums` run
on the standard library alone.

## Setting up the venv

`build_cfw.sh` creates and populates `./venv` for you as part of a normal run.
To set it up by hand instead:

```bash
cd g2flash
python3 -m venv venv
./venv/bin/python -m pip install --upgrade pip
./venv/bin/python -m pip install -r requirements.txt
```

With the venv activated (`source venv/bin/activate`) you can invoke the tool as
`python g2flash.py ...`; otherwise use `./venv/bin/python g2flash.py ...`. Run
`deactivate` to leave the environment.

### macOS note

On macOS, `bleak` talks to CoreBluetooth, which never exposes BLE MAC
addresses — scanned addresses are random per-host UUIDs. `g2flash` works around
this by scanning and matching the last three MAC bytes embedded in the arm's
advertised name (`Even G2_32_L_693CCB`). For a local flash the arm must be
powered on and **not** connected to the phone (quit the Even app / turn off the
phone's Bluetooth) so it advertises for a direct connection. The first time you
run it, macOS will prompt to grant your terminal Bluetooth permission.

## Usage

```
python g2flash.py -c <connection-string> -f <firmware.bin> [options]
```

Connection strings:

```
# direct from this machine's Bluetooth radio (needs bleak)
g2://local?left=<addr>&right=<addr>&addressType=public|random

# through a bonded phone running DroidBridge (needs websocket-client)
g2://droidbridge?phone=<host>&port=<port>&token=<tok>&left=<mac>&right=<mac>
```

`addressType=public` is a normal MAC (`D0:7A:47:82:09:67`); `random` is the
macOS/CoreBluetooth peripheral-UUID style.

Common options:

- `--lens left|right|both` — which arm to flash (default `both`).
- `--stop-before discover|heartbeat|file_check|flash|done` — dry-run gate that
  halts before the named stage; use it to test connectivity without writing.
- `--my-warranty-is-void` — skip the interactive warranty confirmation.
- `--component-retries N` / `--block-nak-retries N` — transfer retry tuning.
- `--reconnect-attempts N` / `--reconnect-delay SECONDS` — recovery tuning when
  an ACK timeout indicates that the arm dropped its GATT connection.
- `--debug` — print received BLE frames.

`--recompute-checksums IMAGE` rewrites an image's stored checksums in place
(component CRC32C + mainApp preamble CRC32) to match its current payloads and
exits without connecting. Run it after any length-preserving binary patch —
otherwise the glasses reject the component on END with status 7 (CHECK_FAIL).

### Examples

```bash
# dry run: connect to both arms over the local radio and stop before any write
python g2flash.py \
  -c 'g2://local?left=AA:BB:CC:11:22:33&right=AA:BB:CC:44:55:66&addressType=public' \
  -f g2_2.3.0.24.bin --stop-before flash

# fix checksums after patching, no device needed
python g2flash.py --recompute-checksums g2_2.3.0.24_cfw.bin

# flash the custom firmware to both arms via DroidBridge
python g2flash.py \
  -c 'g2://droidbridge?phone=192.168.1.50&port=8080&token=secret&left=AA:BB:CC:11:22:33&right=AA:BB:CC:44:55:66' \
  -f g2_2.3.0.24_cfw.bin
```

## How it works (brief)

The flasher speaks the same `aa21`-framed envelope protocol as the official
app, validated byte-for-byte against a real flash capture. The firmware image
is an EVENOTA container of five or six components; each is streamed over the firmware
data service (`...e1001`) as a FILE_CHECK subheader followed by 4 KB blocks,
then an END check the glasses verify against a per-component CRC32C. Before
BEGIN, it performs the stock control-channel authentication handshake; omitting
that handshake appears to cause firmware 2.2.10 to close an otherwise busy GATT
connection after about 30 seconds. OTA data fragments refresh the transfer watchdog. The
official OTA capture sends no EvenHub-control heartbeats between BEGIN and the
final END, so neither does this flasher. DroidBridge flashes also reuse one HTTP connection
instead of opening one per BLE fragment. If an ACK is lost or a write fails
because the link went away, the flasher never
risks replaying that ambiguous block in place: it reconnects, restores
notifications, sends a fresh BEGIN, and restarts the entire component from
FILE_CHECK. Arms are flashed one at a time. See the module docstring and comments
in `g2flash.py` for the wire-level details and the retry/recovery rationale.


## Contributing

PRs welcome, especially of firmware mods that unlock functionality that isn't
usable in the stock firmware. Please only submit changes that you've tested on
a real device.


# Acknowledgements

Thanks to kalanihelekunihi for [evenRealities-openCFW](https://github.com/kalanihelekunihi/evenRealities-openCFW/) and Commute773 for [g2-kit-unofficial](https://github.com/Commute773/g2-kit-unofficial/), which were immensely helpful while creating this.

### R1 battery reporting

The stock R1 battery cache is available in settings field 106 through the exact
read-only image-handler query `[17,0]`. The firmware also sends this report
after a settings read, as a separate notification rather than inside the
settings reply. Detect support by revision 24 or later, or by the `RB` report.
See [the wire contract and stock-firmware evidence](docs/ring-battery.md).

### Two disconnect loops (revision 80)

Both ended in a bad memory write, after which the lens restarted and the phone
saw the link time out about 17 s later.

 * Revisions 78 and 79 put new code at `0x563300`, over retired navigation code.
   Stock keeps the constants of its sensor functions at `0x5637ec`..`0x563843`,
   among them the ones compass start and stop read. Turning on the compass or the
   stabilizer crashed the right lens. The code now starts at `0x563900`, and
   `patch_compress.py` refuses a window that any code outside navigation reads,
   branches to or points into.
 * The stock file receiver gives up its buffer after every message of up to 4 KiB
   and takes it back only on a data command. Glassly App 0.6.0 to 0.6.2 on iPhone
   sends that command once per file, so a notification app list above 4096 bytes
   crashed each lens in turn. `patches/file_receive.c` takes the buffer back when
   a data packet arrives without one. Stock firmware still crashes.

`patches/host/retired_code_probe.py` runs the compass and a two-message file on
the stock and the patched image.

```sh
uv run --no-project --with unicorn python patches/host/retired_code_probe.py g2_2.3.0.24.bin g2_2.3.0.24_cfw.bin
```

### Automatic brightness (revision 79)

The master lens reads the light sensor and picks the panel level from the stock
table: 35 in the dark, 50 to 70 indoors, 100 in bright light, 15 after about 20 s
of near darkness. Revision 79 changes four things around it
(`patches/auto_brightness.c`, `patches/power.c`):

 * The brightness message is a protobuf `oneof`: auto on or off (1), or a level
   (2). Glassly App versions up to 0.6.2 send both, and stock keeps only the
   last one, the level. While automatic brightness is on, a level counts as a
   manual change. It stops the adjuster for about 12 hours or until five readings
   in a row differ by more than 300, and it moves the learned scale. The firmware
   now reads both fields. Auto on wins over a level and clears the manual change,
   and auto off is applied before the level.
 * The learned scale is ignored, because the old messages have skewed it.
 * Settings field 101 op 11 LIGHT_OFFSET shifts every level by nonce - 50, from
   -50 to 50, and the result stays between 2 and 100. The offset lives in RAM, so
   the phone sends it on every connection.
 * A panel that wakes from automatic sleep reopens the paused sensor at once
   instead of at the next one-second check. The first reading comes 110 ms later
   and sets the level in one step. The display queue applies it after the panel
   has powered up.

`patches/host/light_probe.py` runs the stock and the patched code from the
phone's bytes to the panel level. Readings, timing and the look of the change on
a physical pair still need verification.

```sh
uv run --no-project --with unicorn python patches/host/light_probe.py g2_2.3.0.24.bin g2_2.3.0.24_cfw.bin
```

### The offline screen, and Even's apps retired (revision 78)

Stock opens its own dashboard on a double tap or a head lift with no page up.
Revision 78 opens a Glassly screen there instead. With the phone gone it shows
the last frame the phone marked, at half brightness, over a label with the
current time and stock's translated “Bluetooth disconnected”. Without a saved
frame, or while the phone is connected, it shows the time and the battery. It
closes on a double tap, after stock's auto-close time, or when the phone comes
back. The Menu still opens over it.

 * SHOW (mode 38) flag `0x10` marks a frame to keep. Each lens copies its own
   panel shadow once that SHOW's animations have ended. A later SHOW without the
   flag, a HIDE or a raster mode cancels a copy that is still waiting, and a
   black frame is never kept. The copy lives in RAM and does not survive a restart.
 * Settings field 101 op 10 CLOCK_MODE sets stock's own clock setting: nonce 1
   is 12-hour, 0 is 24-hour. Before, that arrived with the stock dashboard's
   settings, which nothing reads any more.
 * Apps 5, 6, 8, 11, 12, 14, 31 and 48 are unregistered, and starting one is
   refused. App 1 opens the offline screen. The Menu's built-in list keeps
   notifications and silent mode.
 * The asset store has a fixed 400 KiB, and RESET always reports that size. It
   and the cache's own records fill the old EvenHub heap. That heap moved into
   navigation's map buffers and has 182 KiB, of which about 40 KiB more stay free
   than beside a 256 KiB store.
 * New code goes over navigation's retired UI code instead of behind the image.
   `patches/build.py` links functions marked `.cave` there; 8 KiB of the 43 KiB
   are in use. The image still ends 876 bytes under the MRAM ceiling.

[The notes](docs/firmware-notes.md#retired-stock-apps) list the reused regions
and how they were checked. `patches/host/offline_host_test.c` covers the screen
and the saved frame, and the `offline` plans in
`patches/host/blackwall/run_cache_scenarios.py` boot the image and open, fill and
close it on an emulated right lens. The left lens and a real panel have not been
tested.

### Keep the right microphone closed (revision 77)

Only the left lens records for the phone, and stock never opens the digital
microphone on the right one. Idle microphone sleep closes it on both lenses.
From revision 67 to 76 it also reopened it on both when the lease ran out or
the setting was switched off. The recording left lens ignored that, the right
lens did not, and the recording turned into loud noise until the next renewal.

On the wearer's G2 with revision 76, captions stopped each of the three times
“Hey Even” was on and came back within 3 seconds each time it was switched off,
within one recording. The recorder showed the noise.

The right lens now only forgets that it closed the microphone. The left lens
still reopens its own. `patches/host/wakeword_probe.py` checks both lenses.

### Notification diagnostics and re-subscribing (revision 76)

Stock drops every ANCS event before the relay sees it while its notification
switch is off, an OTA runs, a file transfer is open, or the phone link has been
encrypted for less than five seconds. The relay counters did not move, so an
outage looked like a quiet day.

The relay status (field 125, kind 4) grows from 11 to 24 bytes. The first 11
bytes keep their meaning.

| Byte | Meaning |
| --- | --- |
| 11 | What would drop an event now: bit 0 switch off, bit 1 OTA, bit 2 file transfer, bit 3 link younger than 5 s, bit 4 no ANCS link |
| 12 | The same bits at the last dropped event |
| 13 | Subscription: 0 unknown, 1 active, 2 inactive, 3 check failed, 4 no link; bit 7 while a request runs |
| 14 | Last ATT error of the check, `0xff` for no reply |
| 15–16 | Notification Source events received from iOS |
| 17–18 | Events stock dropped |
| 19–20 | Events stock ignored because they were already on the phone when it subscribed |
| 21 | Re-subscriptions |
| 22–23 | Minutes since the last event or re-subscription |

Two operations join the relay control on field 126. Both answer with a status
once they finish, and only the right lens acts on them.

- **6, check** reads the Notification Source CCCD.
- **7, re-subscribe** writes 0 and then 1 to that CCCD, writes 1 to the Data
  Source CCCD and reads the first one back. iOS then lists its current
  notifications again as pre-existing, which stock ignores. A failed "on" write
  is retried up to 20 times, and a mode 11 cleanup does not interrupt it, so the
  subscription is not left off.

A file transfer that is cut off between its START and its result check leaves
the file flag set. Stock then drops all notifications until the next transfer
or a restart. The phone should always send the final `0x02`.

The relay functions are now compiled for size, which leaves 1,244 bytes under
the MRAM ceiling. `patches/host/ancs_probe.py` runs stock and patched images
through the stock event dispatcher and compares them. Not tested on glasses.

### Restart a stuck microphone (revision 75)

Stock starts the GX8002 even when it ignores the microphone open command. Two
seconds later it counts audio frames, and with fewer than 20 it power-cycles
the chip and starts again. Revision 70 shut the output down after two failed
opens, which also skipped that check. A chip that had stopped answering then
stayed silent until the glasses restarted.

After the second failed open, the firmware now starts I2S, power-cycles the
chip through the stock restart at `0x59919e` and tries once more. I2S runs
during the restart because it also does in the stock recovery. The restart
blocks the audio thread for about 1.6 seconds. A third failure still shuts the
output down, and the next start tries again.

Only the left temple records for the phone, and stock drops its settings
replies. The last byte of the volume gate status (field 133 and its copy on the
audio characteristic) therefore carries the microphone state above the side:

| Bits | Meaning |
| --- | --- |
| 0–1 | 1 = right temple, 2 = left temple |
| 2 | The last start needed a second open |
| 3 | The last start failed |
| 4 | The last start restarted the chip |
| 5 | I2S is running |
| 6 | The phone app holds the microphone (audio manager slot 5) |
| 7 | Another feature holds the microphone |

Bit 7 together with silence points at a leftover slot. The left temple opens
the hardware only when its slot table goes from empty to one entry, so such a
slot blocks every later start.

`patches/host/wakeword_probe.py` replays both start paths with a chip that
answers only after the power-cycle, and with one that never answers. The image
ends 52 bytes under the MRAM ceiling. Not tested on glasses.

### Right panel wake after sleep (revision 74)

If the wear sensor still reads off-head when the dashboard opens, the right
panel can stay off after a blank screen. During a live framebuffer lease,
presenting content now wakes either unmasked panel that Glassly put to sleep.
A skipped or failed wake leaves the panel eligible for another attempt.
A blank screen or an expired lease cannot override the wear reading.

The panel host tests cover a stale wear reading, switching eyes, lease expiry
and a failed wake followed by a redraw. The image ends 152 bytes under the
MRAM ceiling. This change still needs testing on glasses.

### One SHOW for both lenses (revision 73)

Element depth moves the two lenses' pictures apart, so the phone sent each lens
its own SHOW. Reopening a cached dashboard with depth on took about six packets
where a flat one took one.

A record now carries a lens shift, a signed 7-bit pixel count in bits 1-7 of its
flags byte. The right lens adds it to every x coordinate it draws and the left
lens ignores it. TWEEN mask bit 0x400 changes it, and the right lens applies it
to tween x values and rotation pivots too. The phone places the left lens and
sends one stream to both. Older phones leave the bits at 0 and still draw as before.

The host tests compare shifted and phone-placed frames for every record type
through tweens, rotations, glides and re-asserts. The image ends 216 bytes under
the MRAM ceiling. Revision 73 has not been
tested on hardware.

### Link modes and the fade after sleep (revision 72)

Wearers on revision 71 reported that the dashboard was slow to open once the
screens had been off for a few minutes, and appeared without its fade.

 * About 45 seconds after the display went blank, revision 68 moved the link to
   the stock slow profile. In two reports the phone was granted 90 ms with
   latency 4, so one delivery could take up to 450 ms, and a double tap took
   1.6 to 3.2 seconds to show the first frame. Across 47 matched readings from
   the right temple the slow link saved 0.10 mA (95% range -0.05 to 0.24) out
   of about 4 mA. Balanced, now the default, keeps the 15-30 ms link while the
   phone holds the framebuffer lease and a direct frame is up. It turns stock's
   own one-minute slow request into a fast one as well.
 * Battery saver still slows the link while the display is blank, with the
   stock 45-90 ms interval and latency 0. Any tap, ring press or head lift
   that reaches the lens asks for the fast link right away. The lens does not
   ask for the slow link again for five seconds. Stock's 45-second hold-off
   between parameter updates still applies.
 * Waking a sleeping panel has about 260 to 300 ms of fixed waits, read from the
   stock drivers and not measured. The 260 ms fade ran out during them. The lens
   now moves the start of every running animation to the moment the first frame
   after a wake is copied to the panel.

Leaving the 7.5 ms link used to keep it, because stock counts any interval under
31.25 ms as fast. The classifier hook no longer accepts 7.5 ms outside fast mode.

Field 128 byte 3 reports 0 balanced, 1 fast or 3 battery saver. The image ends
480 bytes under the MRAM ceiling. The host tests cover the modes, the input
wake and the shifted clock. Revision 72 has not been tested on hardware.

### Both lenses start together (revision 71)

A wearer on revision 70 reported a slight lag between the lenses. The phone
writes frames to one lens (the ingress, normally the left) and the other lens
gets them over the frame bridge. Three things pulled the lenses apart:

 * A frame's left and right SHOWs are two records of one stream (revision 41).
   The left lens ran its record as soon as it was complete, one or more packets
   before the right lens's record had arrived. In that wearer's log the packets
   of one frame took about 14 ms to write with the app open and 117 ms with it
   in the background. A record for one lens in a stream for both now waits for
   the stream's last packet.
 * The right lens started later by the bridge delay. The ingress lens now
   measures that delay and the other lens's clock with a probe at the start of
   a stream, at most every two seconds. It forwards each packet with a start
   tick in the other lens's clock, the measured delay (20 ms at most) plus 2 ms
   ahead, and both lenses sleep until that tick. A lens that is already late
   does not wait, but its animations still count from the shared tick.
 * Each lens drew animation frames on its own timer phase. Frames now fall on
   whole periods from the shared start.

Bridge kinds 5 (request with a start tick), 6 (probe) and 7 (answer) join
kinds 1 to 4, so both lenses need revision 71 for the shared start. The first
stream after a boot is not timed. A clock offset older than 30 seconds is not
used: that stream goes out as kind 1, and only the ingress lens waits. A slow
answer is dropped while a better one is under 10 seconds old. Only modes 3, 6,
8, 9, 19, 20, 38 and 39 wait, and only in a stream for both lenses. The phone
already waits for the ACKs of both lenses, so the ingress lens's wait should
not slow a one-at-a-time sender.

`patches/host/transport_host_test.c` runs two lenses with different clocks, a
bridge delay and slow packets, and `test_clock_tweens` in
`patches/host/shapes_host_test.c` checks that a late lens draws the same steps
on the same ticks. Revision 71 has not been tested on hardware, and the real
bridge delay is still unknown. In the Glassly App, `lensAckGapMs` under
Performance Logs is the time between the two lenses' ACKs.

### Microphone startup recovery (revision 70)

Both recording paths now check the GX8002 digital microphone open reply
before enabling audio output. A transport error or a missing acknowledgement
gets one retry on the audio thread. If both attempts fail, the firmware
shuts down output and leaves the microphone available for another start.
Revision 75 restarts the chip before giving up.
This check runs even with idle microphone sleep disabled.

Settings field 107 byte 23 keeps the idle input flags in bits 0–1. Bit 2
means the last recording start needed a retry. Bit 3 means every attempt
failed. A first-attempt success clears both bits. These flags describe the
command replies. They cannot detect noisy audio after a successful start.

The offline probe covers both start paths with simulated replies. Audio
quality and recovery on a physical pair still need verification.

### Idle power and sleep diagnostics (revisions 68–69, experimental)

After an explicit blank and a panel manager shutdown, the one-second
device task pauses automatic light sensing on the master and requests the
stock slow BLE profile on eligible fast links (since revision 72 only in
battery saver mode). A passive light client keeps
its readings. Recording and explicit fast BLE override the slowdown.
The central decides which interval to grant. On wake, the device task
restores any fast link it changed and reopens automatic light sensing if
still enabled, which since revision 79 happens as the panel powers up. The
next sensor opening starts a fresh measurement.

Revision 69 retries a lost idle BLE request at most once per 60,000 OS
ticks during continuous idle. It also retries if the stack reports slow
mode applied while the live interval is still at most 30 ms with zero
latency. Queued slow requests and a negotiated slow link are left alone.

The stock display opens TIMER0 at `0x4456a8` and closes it at `0x445a6e`.
Panel sleep leaves that UI clock running. The timer interrupt at
`0x446294` advances LVGL by 1 ms per 6,000 counts. Revision 69 switches
to 60,000 counts while blank and advances LVGL by 10 ms per interrupt.
A pending frame or exit from blank restores the normal period. The
handler changes the compare only near the start of the count to avoid
missing the next match. FreeRTOS uses a separate STIMER compare.
To check the result, divide the change in sleep entries by elapsed
seconds on the same temple while the display stays blank.

Settings field 101 accepts `['F','C',1,9,flags,0]`. Bit 0 opts into
suspending head-up sensing while blank. Other IMU clients retain their
votes. Bit 1 confirms that the active eye was blanked in mono mode.
Both bits expire after 90 seconds without renewal. Zero releases both.
The policy also requires a live phone link and framebuffer lease.

Settings field 138 contains ten little-endian 32-bit words for one temple.
Use unsigned differences across replies on the same connection, interpreting
the current and power differences as signed. The phone reads these counters
about every 50 seconds. No additional sensor polls are needed.

| Word | Meaning |
| --- | --- |
| 0 | Successful nPM or BQ cache updates with valid voltage and current |
| 1 | Sum of mV × mA in microwatts |
| 2–3 | Elapsed STIMER ticks in deep and normal FreeRTOS sleep calls |
| 4 | STIMER at the snapshot |
| 5 | Bits 0–3 indicate idle, light paused, head-up paused and slow link requested. Bits 4–5 identify nPM (1) or BQ (2). Bit 6 reports panel manager off. In revision 69 bit 7 reports the 10 ms UI timer period and bit 3 clears if the stack switches back to requesting fast mode. Bits 8–23 report the negotiated interval in 1.25 ms units and bits 24–31 report latency. |
| 6 | Sum of signed mA readings |
| 7 | Count of readings at or above 25 mA |
| 8–9 | Deep and normal sleep entry counts |

Divide each sleep tick difference by the elapsed STIMER difference. The
firmware reads SLEEPDEEP after the stock HAL applies its veto. The timing
includes HAL entry and exit work. It cannot verify electrical rail state or
GX8002 sleep. This revision has only been tested offline.

### Disable Hey Even while idle (revision 67, experimental)

The battery experiment defaults to off. The Glassly App sends settings
field 101 with `['F','C',1,8,1,0]` to both temples every 30 seconds while
enabled. The lease lasts 90 seconds. Send `['F','C',1,8,0,0]` to release it
immediately. In field 107 byte 23, bit 0 means requested and bit 1 records
an acknowledged digital microphone close on the responding temple.

The firmware queues a private control on the stock audio thread. When the
codec is powered and no I²S stream, audio manager client or CFW recording
needs it, the thread calls the GX8002 digital microphone close function.
This removes the idle detector’s audio input. The normal recording startup
reopens it. On release, the left lens restores the input it closed. Since
revision 77 the right lens leaves its own closed.
While the lease is active the host also suppresses type 12 wake events.
The codec firmware and its keyword models are unchanged. The detector may
still process audio during a recording.

Offline tests exercise both patched calls, the normal stream start and
stop, lease expiry and explicit release. Physical audio quality, wake
behavior and any current reduction still need verification on glasses.

### Automatic panel sleep (revision 66, experimental)

Automatic sleep starts enabled. After a lens copies an explicit black HIDE
(mode 39 with PRESENT and background zero), its one-second timer checks for
two seconds of continuous blank display. The stock display manager then
powers down that panel. A static visible scene can stay up indefinitely.
Repeated clears keep the original deadline. A mono lens also recognizes the
black mode-6 keyframe the app sends while that lens is masked.

The next presentation wakes the unmasked panel and refreshes all rows. The
scene cache, touch, BLE and microphone session remain available. Sleep ends
on framebuffer release, lease expiry, session cleanup, or loss of a phone
link that was present when the blank was copied. A lens reached only over
the bridge relies on the framebuffer lease. Mono masking remains independent.

For a controlled comparison, send settings field 136 with
`['L','P',1,3,0]` to both temples to disable automatic sleep. Change the last
byte to 1 to enable it again, then clear the display. Field 137 flags bit 5
means an eligible blank was copied and bit 6 means automatic sleep is
disabled. Check the panel state and power counters to confirm a transition.
Compare current on the same temple with the same mono mask and workload.
Only tested offline. Wake latency and battery savings require hardware.

### Hey Even and idle current on 2.3.0.24

The GX8002 package contains `hey_even` and `hi_even`. In a bounded ARM
emulation of stock, CFW 65 and CFW 66, the service 7 CONFIG decoder at
`0x4fa472` passed the switch to `0x4a609e`, which stored it at `0x20077d6c`.
Neither value sent a command to the codec. Normal audio stop at `0x559898`
requested I²S shutdown without requesting digital mic closure or rail-off.

With the simulated codec powered and input allowed, the interrupt handler
read a synthetic voice event (type 12) at `0x559ae0` in both cases.
The switch check at `0x4a63a0` came **after** that read.

| CONFIG body | Stored switch | Wake request at `0x4a6526` |
| --- | --- | --- |
| `10 20` (Glassly labels this OFF) | 0 | Sent to the dispatch function |
| `08 01 10 20` | 1 | Suppressed |

The CFW wake lease separately blocks Even AI display START. The test used
Blackwall's bundle parser and Unicorn with synthetic hardware inputs and
a stubbed dispatch function. It cannot establish how often the codec runs
inference or measure its current. To check an actual idle session, query
settings field 103 with `['M','C',1,2]`. In each temple's audio notification,
compare the DMA count at bytes 21–24, I²S state at byte 26 and codec power
at byte 27. A powered codec with a stationary DMA counter is consistent
with standby. Isolating its draw requires a controlled hardware measurement.

To reproduce the [offline probe](patches/host/wakeword_probe.py), put
Blackwall's `tools` directory on `PYTHONPATH` and run the following command
from this directory. The probe accepts the pinned stock and v65 through v80
bundles. It exercises idle microphone sleep from v67, gauge hooks and sleep
accounting from v68, display timer batching from v69, microphone startup
recovery from v70, the chip restart from v75 and the closed right microphone
from v77.

```sh
uv run --no-project --with unicorn python patches/host/wakeword_probe.py g2_2.3.0.24.bin g2_2.3.0.24_cfw.bin
```

### Battery diagnostics (revision 65, experimental)

Glassly CFW 65 uses six reserved bytes in the existing 24-byte settings
diagnostic field 107. It reads the responding temple's stock charger cache.
The phone normally requests settings from the right temple. This adds no
gauge transactions, timers, or BLE requests. No hardware validation yet.

| Byte offset | Value |
| --- | --- |
| 9 | `0xd1` for right, `0xd2` for left. Ignore the reading for any other value. |
| 10 | Raw temple state of charge, 0 to 100 percent |
| 11–12 | Voltage in mV, unsigned little-endian |
| 13–14 | Average current in mA, signed little-endian. Stock treats negative values as charging. |

The displayed pair percentage can differ from the raw temple reading.
The app computes approximate mW from mV × mA / 1,000. The cache has no
sample timestamp. A settings reply can repeat a previous gauge reading.

The [openCFW gauge reconstruction](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/ccef3c7a460a8274b6bdf825ecd24d5b6797f599/g2/src/apollo-main/drivers/power/bq27427/drv_bq27427.c#L753-L792)
identifies the published values. In stock 2.3.0.24 the update at
`0x558f54` stores them at offsets 4, 8 and 12 of `0x20076c2c`. The charger
trace at `0x4c1012` reads the same words. The local battery getter at
`0x4c1b5c` checks the sign of the current. The ABI audit pins the instructions
and all three cache pointers.

### Display recovery after a clock reset (revision 64)

Revision 64 (`GLASSLYCFW/64`) ignores a retained wake, framebuffer or panel
deadline more than 90 seconds ahead of the current system tick. A warm reset
can leave the old deadline in memory while restarting the clock. Normal tick
wrap still preserves an active lease. This revision has only been tested offline.

### One lens panel off (revision 63)

Revision 63 (`GLASSLYCFW/63`) can turn one lens's panel off while that lens
keeps running everything else: BLE, touch, the IMU and the stabilizer, the
microphones, wear detection, the frame bridge, the keyboard bridge and the
ANCS relay. The Glassly App uses it for its Mono Display settings, which show
content on one eye only for wearers who cannot fuse two images, and can swap
the eye every few minutes.

 * Settings field 136 (`['L','P',1,op,...]`), sent on sid 0x09 to both
   lenses. Op 1 SET is followed by one mask byte: bit 0 turns the left panel
   off, bit 1 the right. Each lens reads only its own bit. A mask with both
   bits is ignored, so the mask always leaves one eye available. Op 2 QUERY.
 * A mask that turns a lens off holds a 90 s lease, renewed by every SET. A
   SET without that lens's bit, or a lapse, turns it back on, so a phone that
   goes away cannot leave a panel off. Mode 11 cleanup and the framebuffer
   lease do not end it: stock screens such as the dashboard also stay on one
   eye.
 * Field 137 answers SET and QUERY: `['L','P',1,flags,lens,mask,panel,downs,ups]`
   with flags bit 0 off, bit 1 lease live, bit 2 this code powered the panel
   down, bit 3 the panel buffer has been cleared, bit 4 check timer armed;
   lens 1 right, 2 left; panel is the stock display manager's state (1 on);
   downs and ups count the power-downs and power-ups this code asked for. As
   with field 135 only the right lens's notify reaches the phone.
 * While a lens is off, `display_copy_hook` copies nothing to its panel: it
   consumes a pending CFW frame (the scene still renders into the shadow), skips
   the stock compositor copy, and clears the panel buffer once. The lens then
   calls the stock display manager's `Async_GraphicsDev_Deinit_Force`
   (0x47af20), the call the stock wear handler makes when the glasses come off
   the head: it clears the panel and powers the JBD4010 down, and the display
   manager drops refreshes until it is powered up again. A one-second timer on
   the RTOS timer task checks the lease and, when stock code has powered the
   panel back up (wear, a stock app start), powers it down again, at most every
   two seconds. Turning the lens back on calls `Async_GraphicsDev_Init_Force`
   (0x47acf0) when this code powered the panel down and it is still down, and
   the next present copies and refreshes the whole panel.
 * The right lens measures the gyro for both lenses. While the right panel is
   off its stabilizer no longer counts an empty panel as idle, so it keeps
   sending offsets to the left lens. Off the head it still hands the IMU back.

No patch site changes; the two stock functions and the manager state getter
(0x47aef4) are new reviewed dependencies in `patches/stock_abi_230.json`.
Host tests: `patches/host/lens_panel_host_test.c` (control parsing, the dark
copy, power-down and power-up, the re-assert after a stock power-up, lease
lapse, the full-panel present afterwards) and
`test_dark_right_lens_keeps_driving_the_left` in the stabilizer suite. The
image is 2 KB under the MRAM ceiling. What the power-down saves has not been
measured, and revision 63 has not been tested on hardware.

### Keyboard bridge timer rests when nothing is queued (revision 62)

From revision 39 the right lens ran the keyboard bridge's timer every 20 ms for
as long as the bridge was enabled, and sent the phone a status record every
second, even with no keyboard connected and no scan running. A phone that
enabled the bridge for a scan and never disabled it left that running until the
link dropped. Revision 62 (`GLASSLYCFW/62`) runs the 20 ms timer only while
records are waiting to be sent. With a keyboard connected and nothing queued
the timer fires once a second, and four times a second during a scan, for the
deadlines and the status heartbeat. A bridge that is enabled with no keyboard
and no scan stops its timer and sends no heartbeat. A record that arrives
during a rest restarts the timer at 20 ms. Connect, pairing and ATT timeouts
can now fire up to a second late, and a scan timeout up to a quarter second
late. Host test: `timers` in `patches/host/keyboard_host_test.c`. The power
saved has not been measured, and revision 62 has not been tested on hardware.

### Stabilizer hands the IMU back while idle (revision 61)

With stabilization on, revisions 57 to 60 kept the gyro running at about 100
samples a second for as long as the framebuffer lease was live, including the
phone's black idle page and while the glasses were off the head. Revision 61
(`GLASSLYCFW/61`) hands the IMU back and stops the stabilizer's timer while the
panel shows nothing, or while the right lens's stock wear status reads off the
head, and takes it again on the next content or when the glasses are put back
on. A restart keeps the learned gyro bias and settles in 8 samples rather than
64. Status byte 60 says why the IMU is idle. Host test:
`test_blank_panel_and_off_head_hand_the_imu_back`. The power saved has not been
measured, and revision 61 has not been tested on hardware.

### Stabilizer latency no longer counts an offset that was taken back (revision 60)

Revision 59 ran on glasses with a batch of 1: about 100 gyro samples a second
and 3 to 18 ms from samples to the panel buffer. Its status also showed a
latency of 95 ms once and 255 ms three times, which were not stalls. The
timestamp of an offset change was kept when the offset went back to what the
glass already showed before it could be presented, so the next change, however
much later, was timed from the old one. Revision 60 (`GLASSLYCFW/60`) drops
the timestamp when there is nothing left to present. Host test:
`test_latency_forgets_an_offset_that_was_taken_back`, which revision 59
fails. Revision 60 has not been tested on hardware.

### Stabilizer travel across the whole panel (revision 59)

Revision 59 (`GLASSLYCFW/59`) lets the stabilized frame travel up to 320
pixels sideways and 480 vertically, where revisions 57 and 58 stopped at 64 and
96. The two reserved bytes at the end of the configuration carry the high
bytes of the travel, so an older phone still gets what it asked for. A
direction whose gain is 0 goes back to the middle at once, where it used to
keep its last offset until the recentre time wore it off. Host test: the
shifted copy is checked against the reference at the new extremes, and the
random traffic uses offsets up to them. Revision 59 has not been tested on
hardware.

### Stabilizer presents on sample arrival (revision 58)

Revision 57 ran on glasses: the lowered gyro batch works (about 98 samples a
second in pairs), but the wearer saw a large delay. Revision 58
(`GLASSLYCFW/58`) starts the stabilizer's tick 1 ms after each batch of gyro
samples instead of leaving the offset to wait up to 20 ms for the next tick,
and follows the angular rate more closely when it extrapolates by the lead
time. The status grows by four bytes: how long the last offset took from its
gyro samples to the panel buffer, the longest such time since the last status,
and how many ticks found the previous frame still uncopied. The wire format is
otherwise unchanged and the first 56 status bytes are as in revision 57. Host
test: the timer is started once per millisecond of samples and the latency
bytes are checked in `patches/host/stabilize_host_test.c`. Revision 58 has not
been tested on hardware.

### Gyro stabilization (revision 57)

Revision 57 (`GLASSLYCFW/57`) can move the whole frame against head rotation,
so text holds still against the world while the head shakes or bobs.

 * Settings field 134 (`['G','S',1,op,...]`) turns it on and carries the
   tuning: which gyro axis drives each direction and its sign, pixels per
   degree, how far the frame may travel, how fast it returns to the middle (or
   never, which pins it in space until the travel runs out), a lead time and
   the gyro batch size. Field 135 answers with a status that includes the
   largest rate seen on each gyro axis, which is how the axis mapping is found
   on a new pair of glasses.
 * The right lens integrates the gyro and sends each new offset to the left
   over the frame bridge (kind 4). Both lenses apply it when they copy the
   shadow to the panel, so the shadow and every display mode are unchanged.
   Only the rows that hold content are copied and refreshed for an offset.
 * Gyro samples come from one new hook in the stock IMU parser. Stock hands
   them over 10 at a time, about every 100 ms. While stabilization runs, the
   batch in the RAM row of the compass work modes is lowered (2 by default) and
   the stock sensor hub re-applies the mode; stopping restores the rows.
 * It runs only under a live framebuffer lease, and a lapsed lease, a
   CONFIGURE that switches it off and mode 11 all stop it and hand the IMU
   back. Mode 10 and the stabilizer share the stock compass.

The wire format, the stock code it relies on and what is still unverified are
in [docs/stabilization.md](docs/stabilization.md). Host tests:
`patches/host/stabilize_host_test.c` (the filter, the shifted copy against a
per-pixel reference, dirty rows under random traffic, IMU ownership, lease
loss and the bridge). The Blackwall harness has a `stabilizer` plan: on the
compiled image a frame presented under an offset lands shifted with the
previous frame cleared, clearing the offset restores the first frame byte for
byte, and a CONFIGURE starts the tick on the timer task, which opens the stock
compass and gets the sensor hub as far as DRV_IMUSetMode(2) with the lowered
batch in the row (the board model stops at the IMU's first I2C write). The
harness's present watch moved from `present_buffer`, now inlined, to
`cfw_present_rows`. The image is 3,584 bytes under the MRAM ceiling. Revision
57 has not been tested on hardware.

### A RESET racing lease loss, the gate handover and a missing display gate in the object cache (revision 56)

Revision 56 (`GLASSLYCFW/56`) fixes three defects an independent review of
revision 55 found.

 * A RESET under a live lease clears the lost flag so that it can empty a lost
   cache in place. When FB_RELEASE on a settings worker thread, or a lapse
   another task noticed, landed between the RESET's lease check and that
   clear, revision 55 overwrote the loss: the RESET was NACKed, and the cache
   block and the asset store (up to 256 KiB) stayed allocated with no lease
   until the next FB_ACQUIRE or mode 11. Lease loss now moves the epoch before
   it sets the flag, and the RESET sets the flag again when the epoch moved
   meanwhile, so its prologue frees the cache.
 * Queuing a frame hands the display gate to the display task, which gives it
   back once it has copied the frame; a stock refresh may then free a cache
   that was lost during the message. Revisions 52 to 55 still reported settled
   and read the revision for the reply from the cache block after queuing the
   frame, so a SHOW or HIDE could read and write freed heap. Both now finish
   with the block before they queue the frame.
 * The frame timer skips a frame and re-arms while the stock firmware has not
   created the display gate. Revision 55 rendered without the gate and then
   gave back a null one.

The wire format is unchanged. Host tests: `test_reset_loss_race` and
`test_present_hands_over_gate` in the shapes suite, and a missing-gate case in
`test_tick_gate_busy`; revision 55 fails all three, the second as a
heap-use-after-free under the sanitizers. The host suites now check the
cache's invariants after every message and tick, and
`patches/host/cache_fuzz_host_test.c` sends random cache traffic under the
same checks. Revision 56 has not been tested on hardware.

### Lease checks, cross-task writes and store placement in the object cache (revision 55)

Revision 55 (`GLASSLYCFW/55`) fixes the remaining object cache audit findings.

 * A STATE query checks the framebuffer lease first. When its deadline has
   passed, the cache is lost and its epoch moves before the reply is built, so
   an old-epoch STATE answers STALE (epoch 0 answers RESET). Revision 54 never
   checked: it answered DELTA from the dead cache under its old epoch until a
   lease-gated message or FB_ACQUIRE noticed, and the phone's next SHOW got a
   bare NACK. STATE still needs no lease.
 * Lease loss runs on the stock settings worker threads and on the timer task.
   It now only flags the cache as lost and stops the frame timer. Revision 54
   also cleared a field of the cache block through a pointer read without the
   display gate, while the display task or a mode-11 cleanup could be freeing
   that block. The frame timer reads only the context until it holds the gate,
   the frame period moved from the block into the context, and the display
   task no longer reaps a lost cache while a message is allocating into it
   before the gate.
 * The frame timer tries the display gate without waiting. When a handler or
   an uncopied frame holds it, the timer skips that frame and re-arms.
   Revision 54 waited up to 1,000 ticks on the RTOS timer task, which delayed
   every other osTimer, and after a timeout it rendered and gave back a gate it
   did not hold.
 * A rollback workspace the heap could give only in part saves what fits;
   then the message applies without rollback, as one without a workspace has
   since revision 50. Revisions 49 to 54 answered CAPACITY, so under heap
   pressure every upload into a full store failed and the phone reset the
   cache each time the store filled.
 * Making room in the store, or freeing an asset descriptor, evicts only
   objects that hold an asset: first those holding an asset's last reference,
   then those sharing one. A shape that holds no asset stays, and the store is
   rescanned only after granules were freed. Revision 54 evicted every older
   object first, so a font upload into a full store evicted every inactive
   shape. A free object descriptor still takes the least recently used object.
 * Assets of up to 1 KiB (strings, inline text, small paths) are placed from
   the top of the store and larger ones from the bottom. The store never
   compacts, and the strings a shown scene pins used to sit between images, so
   a large image or font failed CAPACITY while most of the store was
   evictable.
 * Drawing an image or a cached-font string no longer rescans RLE that was
   validated when the asset completed. A string's characters and glyph
   presence are still checked before any glyph is drawn.

The wire format is unchanged. Host tests: `test_state_after_lapse`,
`test_cross_thread_writes`, `test_tick_gate_busy`, `test_store_eviction` and
`test_store_layout` in the shapes suite, plus updated checks in
`test_transaction_rollback`, `test_offsets`, `test_hidden_animation` and
`test_texture_render`; revision 54 fails 27 of their checks. The Blackwall
harness gains a STATE-after-expiry scenario. Revision 55 has not been tested
on hardware.

### Re-sent chunks, asset evictions and RESET after a lost lease (revision 54)

Revision 54 (`GLASSLYCFW/54`) fixes three object cache replies.

 * Every chunk of an asset that is already complete, with the same id,
   version, kind and total length, is a no-op answered APPLIED. Before, only
   the first chunk was. When the phone re-sent an upload whose last ack it had
   lost, or that only the other lens needed, the second chunk of any asset over
   one message (a font atlas over 8,160 bytes) was refused with
   `CFW_CACHE_REFUSE_UPLOAD`, and the phone answered with a cache RESET and a
   full re-upload. A chunk of another version, kind or length is still
   refused, and now that includes a first chunk of another kind.
 * Assets evicted to make room count in the evicted byte of APPLIED and
   CAPACITY replies, as objects always did. A rejected message that evicted
   only assets and had no rollback workspace now moves the revision, so a
   STATE query from the old revision answers DELTA with the assets gone
   instead of UNCHANGED.
 * A RESET under a live lease that arrives after FB_RELEASE (or after an
   FB_ACQUIRE that found the lease expired) and before any display refresh
   released the lost cache now empties that cache in place and answers
   APPLIED with the phone's epoch. Revisions 52 and 53 freed it and answered
   CAPACITY with the firmware's epoch, so the phone dropped that frame and
   reset again. Nothing is allocated under the display gate.

The reply format is unchanged. Host tests: `test_resident_chunks`,
`test_asset_eviction_revision` and `test_reset_after_loss` in the shapes suite,
plus updated checks in `test_assets` and `test_lifecycle`. Revision 54 has not
been tested on hardware.

### Bounded rotations and paths, compass watchdog, timing on request (revision 53)

Revision 53 (`GLASSLYCFW/53`) bounds the objects revision 51 still redrew the
whole canvas for. A rotating or rotated shape (types 1-13) or path is bounded
by the square around the circle its farthest corner sweeps about the pivot,
and a path's box comes from its compiled edges under the current origin and
scale. A spinner, a compass needle or a moving SVG path now redraws only that
box on each animation tick. Built-in font strings without a box still redraw
everything.

A compass started with mode 10 is now stopped by a 15 s timer on the right lens
once two checks in a row find no phone link (the connection record
`ble_link.c` reports in field 128), so a phone that disappears without a mode 10
stop or a mode 11 cleanup no longer leaves the magnetometer and heading reports
running. The phone's sensor service drops its subscriptions on disconnect, so
nothing expects the compass to survive one.

Mode 7 gains sub 3 (time the worker and presents) and sub 4 (stop). The DWT
cycle counter now runs only while timing is on or the diagnostics overlay is
shown; otherwise `last_worker_us` and `last_present_us` read 0 and the counter
and TRCENA are restored to their state before the CFW first enabled them.

Host tests: `test_rotation_bounds` in the shapes suite (fixed spins checked
against a full redraw, plus 400 random scenes of shapes and paths with random
pivots, spins and glides, checking that every object draws inside its box and
that nothing changes outside the painted box), and the link check in the
upstream suite. The compass timer and the timing switch are compile-checked
only; revision 53 has not been tested on hardware.

### Tick refreshes and cache fixes (revision 52)

Revision 52 (`GLASSLYCFW/52`) makes an animation tick refresh only the rows of
the box it redraws. The timer callback works out that box under the display
gate and queues those rows; the display task paints the box right before the
copy. Revision 51 already redrew only the box but still copied, flushed and
refreshed all 480 rows on every tick, and a SHOW that changed nothing
refreshed the whole panel too. Now a tick or a SHOW that changes nothing
queues no refresh at all, and a frame the display queue refuses makes the next
render redraw everything.

Fixes in the same revision:

 * The cache preparation that runs before the display gate no longer frees a
   cache lost with the lease (the display task could still be drawing from
   it). The message that finds the cache lost is answered without one (STALE,
   or CAPACITY with the current epoch, including a RESET); the next message
   prepares a fresh cache.
 * A partial upload that receives a chunk can no longer be evicted by a later
   entry of the same message, which credited the chunk to a freed or reused
   descriptor.
 * FREEZE (op or SHOW flag) and FINISH, including the finish a SHOW falls back
   to when no frame timer can be created, redraw the object where it stopped.
 * A same-version PUT of an inline string keeps the resident string's length.
 * An object at a whole number of turns keeps a bounded box.
 * Mode 11 cleanup ends the volume gate lease, and a CONFIGURE renewal compares
   the clamped parameters, so out-of-range values no longer reopen the gate.
 * While a leased volume gate is closed, its own frame tick counts as capture
   for the microphone's stale-session check, so a gated mic is no longer
   restarted as dead. A lapsed microphone lease makes the next arm acquire the
   left temple's audio-manager slot again.
 * Image rendering walks rows instead of dividing per pixel and stops below
   the clip; the transport CRC uses a 16-entry table. Both produce identical
   results (host-tested exhaustively for the CRC).

The wire protocol is unchanged. Host tests: `test_tick_present`,
`test_freeze_redraw`, `test_staged_chunk_eviction`, `test_texture_render`,
additions to `test_lifecycle`, `test_reassert` and `test_partial_render` in the
shapes suite, the CRC check in the transport suite and the renewal and
liveness checks in the volume gate suite.

### Partial renders (revision 51)

Revision 51 (`GLASSLYCFW/51`) renders only what changed. Every active object
remembers the box its last render may have touched; a render clears and
redraws the union of the boxes of the objects that changed, arrived, left or
moved in the paint order, drawing every object that overlaps it clipped to
that box, and reports that box to the panel. Before, every SHOW and every
animation tick cleared and redrew the whole canvas, so a clock update cost as
much as a cold frame. Cached-font strings are bounded from their glyph headers.
Objects whose pixels cannot be bounded from their record (paths, rotated
shapes, built-in font strings without a box) still redraw everything when they
change; a new background or a raster takeover also does. The wire protocol is
unchanged.

### Upload continuations need no rollback space (revision 50)

Revision 50 (`GLASSLYCFW/50`) saves only the bytes below an asset's committed
fill before a PUT overwrites them. A continuation chunk writes past the fill,
into space that is reserved but holds no data, so it needs no rollback space.
Revision 49 saved every allocated granule, so each 8 KiB chunk needed about
10 KiB of workspace. When the heap could not grow it, every continuation was
refused with CAPACITY and the same chunk was refused again after each RESET:
assets that span messages (the dashboard clock's 28 px and larger fonts) never
drew. When the workspace cannot be allocated at all, a message now applies
without rollback, as before revision 49; a rejection then keeps its evictions
and moves the cache revision.

### Cache transaction rollback (revision 49)

Revision 49 (`GLASSLYCFW/49`) restores evicted objects, assets, store bytes and
journal entries when a PUT or SHOW is rejected. Restarting an incomplete upload
and then rejecting the message also restores its previous bytes and progress,
so the phone can resume the original upload. Successful transactions keep the
existing LRU eviction behavior.

Rollback storage is allocated before taking the display gate and reused across
messages. Only overwritten store granules are copied. If memory is insufficient,
the transaction returns CAPACITY without changing the cache; SHOW messages with
no embedded PUTs need no rollback snapshot. The shapes suite's
`test_transaction_rollback` covers eviction, upload restarts, memory pressure,
bundled-message preparation and allocation outside the display gate.

### Same-version PUT re-asserts the object (revision 48)

Revision 48 (`GLASSLYCFW/48`) changes what a `PUT_OBJECT` whose id and version
are already resident does. Revisions 38-47 ignored it, which left the object at
whatever its ops had tweened it to; a phone that had lost its mirror of the
cache (a dropped frame backlog, a lens-window change, a raster frame, a
transport resync) re-PUT every object by content-hashed version, the glasses
kept the tweened state, and a notification row faded to black stayed black
until its text changed. The PUT now re-asserts the record at commit: color,
width, geometry and visibility return to the definition and any running tween
or rotation stops. The definition is unchanged, so no descriptor, store space,
journal entry or revision is spent; a message that fails leaves the tweened
state alone. A message with more than 64 such entries stages the rest as
replacements, which cost a descriptor each and mean the same thing. Host test
`test_reassert` in the shapes suite.

### Object cache asset replacement (revision 42)

Revision 42 (`GLASSLYCFW/42`) changes how a new version of a public asset
takes over from the old one. Objects stay bound to the old version until the
new one's last chunk has arrived and validated, so an image re-uploaded across
several messages never renders half-filled, and the hand-over finds the old
version by id at commit time instead of by a descriptor index remembered while
the message was staged (an evicted descriptor's index could be reused by a
later entry of the same message, which once rebound a path object's private
edges to an image and overran the vector workspace on the display task). A
new version must keep the old one's kind, and restarting an upload after a
chunk of it in the same message is refused. Kind-5 replies travel in a
per-stream buffer, and ANCS field-125 bodies of 128 bytes and more carry a
two-byte varint length.

### Microphone volume gate

Revision 40 (`GLASSLYCFW/40`) adds a phone-configured volume gate ahead of the
stock PCM dispatcher (`patches/volume_gate.c`): thread.audio's two
`bl SVC_PcmAppProcessData` sites are retargeted at `mic_gate_process`, which
measures each 50 ms chunk's RMS and only forwards it while the gate is open.
A closed gate drops the chunk before any LC3 encode, so neither the encoder
nor the radio runs through silence; because every stream (the stock mono
voice path and the four-microphone array tap) sits behind that dispatcher,
one gate covers them all. Settings field 132 configures it (`['V','G',1,1,
enabled, thr16, hold16, open16]`: a linear RMS floor, the quiet time before
closing, and the minimum open time once a loud chunk opens it; op 2 queries),
field 133 reports it on every settings read, and gate transitions plus a 2 s
heartbeat while closed travel on the audio characteristic from both temples
(12-byte `'V','G'` records) so a phone-side mic watchdog can tell a gated mic
from a dead one. The gate is lease-held (10 minutes, renewed by CONFIGURE) and
fails open, and every capture session starts open so the codec driver's
frame check is never starved. `patches/host/volume_gate_host_test.c` covers
the state machine; the hook sites are not yet validated on hardware.

### Experimental BLE keyboard bridge

The `keyboard` branch adds `GLASSLYCFW/39`: an explicitly enabled right-lens
BLE keyboard connection with HID reports relayed to the phone alongside ring
input. The companion driver and CLI are in `demos/keyboard*.ts`. See
[setup, protocol and validation limits](docs/keyboard.md) and the
[donor ABI review](docs/keyboard-abi.md). Offline tests, physical installation
and encrypted input from one BLE keyboard pass. Three-link coexistence,
broader keyboard compatibility and native iOS delivery remain unvalidated.
