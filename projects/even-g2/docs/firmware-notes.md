# Even G2 firmware notes

What the source comments recorded about the stock firmware, its addresses and the wire formats, as of
2026-12-24. Comments are banned in this repository, so add new findings here. Code that has changed since
is right where it and these notes differ.

## g2flash.py

Before `APP_LOAD_ADDR`:

```text
--- main-app MRAM size ceiling (see memory: g2-firmware-size-limit) ---------
The bootloader programs the main app into internal MRAM with NO bounds check:
destination = preamble[0x14] and length = preamble[0]&0xFFFFFF are taken
verbatim from the image and fed to unbounded erase+program loops. An image
whose programmed end runs past the OTA flag / end of MRAM does NOT get
rejected -- it overruns and (past MRAM end) deterministically bricks the lens
into a bootloader-only, SWD-recovery state. So the ONLY guard is here.
```

Before `BLOCK_ACK_TIMEOUT`:

```text
---- transfer tuning ----
The c0/c1 OTA path has NO block index and NO dedup (firmware FUN_004dc14c): a
`c0 op 0x02` marker resets the receive offset, c1 fragments accumulate by arrival,
and the flash-writer advances ONE block per accepted block. Re-sending a block
that was already written therefore double-advances the flash offset and corrupts
everything after it -> the per-component END check (status 7 = CHECK_FAIL) fails.
Stock 2.2.9's BLE-close handler also zeroes the OTA session and receive cursor
(its logged path is "conn close reset"), so there is no reconnect-and-resume
path. The protocol exposes neither a block number nor a committed-offset query.
So: only resend in place on an explicit NAK (firmware rejected it, did not advance);
on a bare ack-timeout (ambiguous: ack may just be lost on the bridge hop) abandon
the attempt and re-flash the WHOLE component, which restarts cleanly from FILE_CHECK.
```

## patches/als_sensor.c

```text
als_sensor.c — ambient light sensor access for the G2 CFW (image-handler mode 16).

WHAT THE STOCK FIRMWARE DOES (2.3.0.24, recovered from the [sensor_als] driver)

The G2 carries a TI OPT3001 ambient light sensor (manufacturer id 0x5449,
device id 0x3001, I2C address 0x45). It is owned by the sensor-hub task and is
only ever opened on the master lens, and only while the user's auto-brightness
setting is on:

  auto on  -> FUN_00470050 -> FUN_004baf06(4)  hub "FuncOpen"  type 4 -> FUN_004c2440 (ALS open)
  auto off -> FUN_00470118 -> FUN_004baf80(4)  hub "FuncClose" type 4 -> FUN_004c2554 (ALS close)

ALS open resets the driver state, then arms a hub osTimer (handle @0x20077cf8,
FUN_004ba8e8(ms) start / FUN_004ba8f8 stop). The timer callback (FUN_004ba8cc)
posts hub message id 8, and the hub task dispatches that through a 10-entry
{uint16 id, fn} table at 0x20004484 (FUN_004ba842 "HUB_MessageProcesser") to the
ALS state machine FUN_004c2a80:

  status 1 (start read)  FUN_004c2604: read, seed peak/target, APPLY target
                         brightness immediately unless a manual level was set,
                         then status 3 / 1000 ms.
  status 3 (polling)     FUN_004c28a0: read every 1000 ms, keep a 5-sample ring,
                         peak = max of ring, target = curve(peak) * scale_q10.
                         While a manual level is "locked" (settings+4 != 0) it
                         does nothing unless the ring spread exceeds 300 or the
                         lock is ~12 h old; otherwise target != current flips to
                         status 2 / 200 ms.
  status 2 (adjust)      FUN_004c2764: step the level by 2 (5 when far off)
                         toward target every 200 ms through FUN_004c220e ->
                         FUN_004c1cc2 -> message 0x10e to the UI task, which
                         reprograms the panel. THIS is the visible stepping /
                         flicker of stock auto-brightness.

The reading (FUN_004c23a2) converts the OPT3001 result register (mantissa <<
exponent = lux * 100) into the stock "als value": raw * lux_base / 1e6 when a
production lux_base calibration exists in NV (@0x2000478c+0x28), else raw / 10.
Either way it is roughly tenths of a lux. Readings taken while the IMU pitch is
below -30 degrees are discarded (the previous value is reused). The stock
brightness curve is a 6-row table @0x760cf8 of {als threshold, level}:
<=10 -> 35, <=200 -> 50, <=400 -> 70, <=1000 -> 70, <=1300 -> 100, else 100,
scaled by scale_q10 (learned from the user's manual adjustments, 0x266..0x59a).

Driver globals (all on the master lens, all written only by the hub task):
  0x20077448 opened      0x2007744c status     0x20077464 als value
  0x20077468 peak        0x2007746c gear       0x20077474 target level
  0x20000068 scale_q10   0x20075e08 settings: +1 brightness level, +2 auto on

WHAT THIS EXTENSION ADDS

Mode 16 lets the phone read the sensor and, optionally, run the sensor in a
"passive" mode where the CFW polls it and the stock adjuster never touches the
panel — so the phone can implement its own brightness policy (e.g. change the
level only while the display is blank or during a UI transition):

  [16][0]                 QUERY: send one report (from the driver's current globals,
                          whatever opened/closed state they are in).
  [16][1][flags][interval16][min-delta16][heartbeat16]
                          PASSIVE START: redirect hub message 8 to als_hub_handler,
                          open the ALS if it is closed (auto-brightness off), poll
                          every `interval` ms (clamped 100..5000), and send a
                          report whenever |value - last reported| >= min-delta or
                          `heartbeat` ms elapsed since the last report (0 = never on
                          time alone). Idempotent: repeating it updates the
                          parameters and re-opens the ALS if stock closed it.
                          flags bit0: bind to the Faceclaw framebuffer lease — stop
                          automatically when that lease is released or lapses.
  [16][2]                 PASSIVE STOP: restore the stock handler; close the ALS if
                          the CFW opened it and auto-brightness is still off. If
                          auto-brightness is on the stock machine simply resumes.

Reports are G2SettingPackage{commandId=3, magic=0, field 105} on sid 0x09 (the
same shape as the field-102 wake event and field-104 mic status), from the
master lens only. Field 105 body, little-endian:

  [0]'A' [1]'L' [2]version=1 [3]reason (0 query, 1 started, 2 poll, 3 stopped)
  [4]flags  bit0 ALS opened   bit1 passive hook installed
            bit2 auto-brightness setting on   bit3 last passive read succeeded
  [5]stock status byte (1 start-read, 2 adjusting, 3 polling)
  [6..9]   als value (uint32)     [10..13] peak (uint32, max of last 5)
  [14..15] stock target level     [16] current brightness setting (settings+1)
  [17] gear (0..5 row of the stock curve)   [18..19] scale_q10
  [20..23] firmware ms tick when the report was built

Only the passive tick runs on the hub task (the same context as the stock
machine, so the I2C read, ring update and timer re-arm are exactly as safe as
stock). Control and the hook install/uninstall run on the EvenHub task; the
table entry is a single aligned 32-bit store so the hub task always sees either
the stock or the CFW handler. FW_SEND copies its payload into a queued packet,
so the report is built on the stack.

The state machine pointer only exists in RAM (the dispatch table is initialised
from IAR-compressed .data, so 0x4c2a81 appears nowhere in flash); that is why
this is a runtime hook instead of a flash patch site. The entry is located by
id (8) at install time and restored only if it still holds our handler.
```

## patches/file_receive.c

Findings behind revision 80, for stock 2.3.0.24.

- Services 0xc4 (command) and 0xc5 (data) arrive at `0x4e4600` through one call, `0x4d6f96`, in their own GATT write
  callback. They do not pass `TPL_ReceivePacket`.
- Command 1 sets the buffer pointer `0x200778a0` from `0x20000a64`, clears the fill count `0x2007789c` and zeroes 0x1020
  bytes.
- A data message ends with its last packet: CRC check, callback at `0x20000a70`, then the pointer and the count are set
  to 0. Without a pointer every packet but the last returns 4, and the last is copied to address 0.
- The file handler appends messages, and command 1 does not reset its position.

## patches/auto_brightness.c

Findings behind revision 79, for stock 2.3.0.24.

- `G2SettingPackage` (descriptor `0x7adb98`) decodes to command at +0, magic at +4, payload tag at +8, then for
  `DeviceReceiveInfo` (3) its own tag at +0xc and for brightness (1) a third tag at +0x10 with the value at +0x14. The
  brightness message (`0x7adbb0`) has four fields in one `oneof`: 1 auto, 2 level, 3 and 4 the two lenses' calibration.
  nanopb keeps the last field on the wire.
- `0x46c05e` applies it: auto goes to `0x470188`, a level to `0x4701fc`. Auto off clears settings +4 and closes the
  sensor. Auto on opens it, and leaves settings +4 alone.
- `0x4701fc` with auto on stores the time in settings +4, moves the learned scale at `0x20000068` (30% old, 70% new,
  `0x4c2140`) and saves it. The scale is loaded from storage into `0x20000064` at boot and copied each time the sensor
  opens.
- While settings +4 is set, the first reading does not change the level and polling returns early. It clears when the five
  last readings span more than 300 (`0x4c1f8e`) or after 43,201 ticks of `0x44b9ae`.
- The sensor is set to 100 ms continuous conversion. Opening it arms the periodic hub timer at 110 ms, so the first reading
  is a finished conversion.
- `0x4c1ea4` is the table with the extreme dark mode: level 15 once 19 of 20 readings are below 3, until a reading above
  10. Its only callers are the first reading (`0x4c26cc`) and polling (`0x4c28d8`).
- Panel power and brightness go through one queue (`0x20000754` +0xc). A brightness message is dropped while the panel is
  off, so a level queued behind the power-up message is applied after it.

## patches/ancs_relay.c

```text
ANCS relay: forward the iOS notifications the right lens already receives
through its on-firmware Apple Notification Center Service client to the
phone app, over the private sid-0x09 settings channel.

WHY. iOS never lets a third-party app read other apps' notifications, but it
hands them to a paired BLE accessory over ANCS, and the stock G2 firmware
(AmbiqSuite's ANCC profile plus Even's service_ancc.c) already subscribes,
fetches every attribute, and reports only the source app to the phone
(NOTIFICATION_IOS). This taps the profile before Even's whitelist and its
63-byte title/subtitle copies, so the phone gets the whole notification and
decides for itself what to show.

STOCK SEAMS (2.2.9.22, platform/ble/profiles/ancc/profile_ancc.c; object
0x4d750e..0x4d8ea0; control block anccCb @ 0x20065cf0). Four direct `bl`
sites inside that object are retargeted (patch_compress.py). Each wrapper
records the event and tail-calls the stock callee, so stock behaviour,
including the whitelist and the on-glass popup, is unchanged:
  0x4d6ac4  _anccNtfValueUpdate -> anccActionListPush(ancc_notif_t *)    ADDED / MODIFIED
  0x4d6abc  _anccNtfValueUpdate -> _anccNotiRemoveCback(ancc_notif_t *)  REMOVED
  0x4d73c4  _anccAttrHandler    -> _ancsAnccAttrCback(active_notif_t *)  one attribute
  0x4d733c, 0x4d74f2  _anccAttrHandler -> _anccParseAppAttributes()      app display name
ancc_notif_t is the 8-byte Notification Source record
  [event_id][event_flags][category_id][category_count][uid LE32].
active_notif_t (anccCb+8) as this build lays it out:
  +0x006 parseIndex u16, +0x008 attrLength u16, +0x00a attrId u8,
  +0x010 notiUid u32, +0x354 attrDataBuf[1024],
and the attribute body is attrDataBuf[parseIndex .. +attrLength) when the
callback runs. anccCb+0 is the Cordio connId, anccCb+4 the handle list,
anccCb+0xc the app-attribute buffer fill. Only the right lens discovers ANCS
(APP_BleAnccSvcDiscover returns early on the left) and only the right lens
may notify the phone, so the left lens ignores this extension entirely.

THREADING. The callbacks run on the BLE stack (WSF) task. The stock protobuf
sender (Thread_MsgPbTxByBle) waits up to 500 ms on a full transmit queue whose
consumer needs that same task, so nothing here sends from a hook: the hooks
append fixed-format records to a lock-free single-producer / single-consumer
byte ring and, when the drain timer is parked, start it. ancs_relay_tick (RTOS
timer thread) pops a few records per tick, wraps each as a field-125 notify
and re-arms itself while the ring is non-empty. The ring is allocated on the
first ENABLE and kept for the life of the context, so no producer can race a
free; the control-point write used by ACTION posts a WSF message, which is
safe from the settings thread (the stock ANCC code does the same from its
event-loop thread).

CONTRACT (sid 0x09 G2SettingPackage; unknown fields to stock decoders).
  field 126 (phone -> glasses) ['A','N', ver=1, op, <payload>]
    op 1 ENABLE   arm or renew the fail-open ANCS_LEASE_MS relay lease; answers STATUS
    op 2 DISABLE  clear the lease and discard queued records; answers STATUS
    op 3 QUERY    answer STATUS
    op 4 ACTION   [uid LE32][action u8]  perform the notification's positive (0)
                  or negative (1) action through the ANCS control point
    op 5 RENEW    renew a live lease silently
    op 6 CHECK    read the Notification Source CCCD, then answer STATUS
    op 7 RESUBSCRIBE  CCCD off, on, Data Source CCCD on, read back, then answer STATUS
  field 125 (glasses -> phone) ['A','N', ver=1, kind, <body>], one record each:
    kind 1 SOURCE [event_id][event_flags][category_id][category_count][uid LE32]
                  as received on the Notification Source (event 0 added,
                  1 modified, 2 removed; flags bit0 silent, bit1 important,
                  bit2 pre-existing, bit3 positive action, bit4 negative action)
    kind 2 ATTR   [uid LE32][attr_id][total LE16][offset LE16][chunk]
                  one notification attribute (0 app id, 1 title, 2 subtitle,
                  3 message, 4 message size, 5 date, 6/7 action labels), split
                  into chunks when longer than the message ceiling; the phone
                  concatenates by (uid, attr_id, offset)
    kind 3 APP    [total LE16][offset LE16][id_len u8][app id][chunk]
                  the display name (app attribute 0) for that bundle id
    kind 4 STATUS [enabled][side][drops LE16][seq LE16][send_errs]
                  [gates][last_block][subscription][att_error][seen LE16][blocked LE16]
                  [preexisting LE16][resubscribes][quiet_minutes LE16]   (revision 76)
  Stock requests titles and subtitles up to 63 bytes and messages up to 512,
  so those are the relay's ceilings too. Records arrive in profile order:
  SOURCE, the eight ATTR records, then APP; a REMOVED SOURCE has no
  attributes. A record that does not fit the ring is dropped whole and
  counted in STATUS.
```

## patches/ble_link.c

```text
ble_link.c — phone-controlled BLE link speed (sid-0x09 fields 127/128).

Upstream Faceclaw hard-codes the fast profile: it rewrites the flash interval
table to 7.5 ms and forces every connection-parameter request to "fast", so
the stock 60-second slow-mode timer can never throttle image traffic. That
costs battery whenever the phone is merely connected. Here the phone picks
one of three profiles. Without a live framebuffer lease and a direct frame,
everything but FAST is the untouched stock behaviour.

STOCK MECHANISM (2.2.9.22, host side of the BLE stack)

  _connectParamReq_impl(mode) @0x47c0e8   mode 0xa3 = fast, 0xa4 = slow
    movs r5,r0 ; bl 0x475400 (connection getter)          <- hook 1 (0x47c0ee)
    ... validation and a 45 s hold-off after the last update (0x47c2f4,
    flag 0x20078413 / timestamp 0x2007760c) that reposts the deferred
    request every 2 s (0x47c45e); 0x47c468: if mode == applied_mode
    (0x2000550f) the repost waits 10 s instead
    0x47c4aa: bl 0x47bbf6(conn)                             <- hook 3
              classifies the LIVE link: 0xa3 ("already fast") when the
              connection record's interval (+0x18, 1.25 ms units) is below
              25 and its latency (+0x1a) equals the stock fast profile's,
              else 0xa4. A 0xa3 verdict ends the request right there:
              nothing is sent, the profile slot is not touched.
    0x47c5a8: profile = (mode == 0xa3) ? 0x7bcb9c : 0x7b285c
    0x47c5b4: *(0x20077630) = profile                       (pointer, not a copy)
    0x47c6e0: bl 0x47b940(mode, conn)                       <- hook 2
              reads the profile through *(0x20077630) and sends the request
    0x47c6e8: current_mode(0x2000550b) = mode

  Profile entry (16 bytes): +4 min, +6 max (1.25 ms units), +8 latency,
  +10 supervision timeout (10 ms units), +12 retries. Stock fast is
  15..30 ms / latency 0; stock slow is 45..90 ms / latency 4.

  Requests are queued the same way the stock state machine does it:
  0x47b922(mode) records the wanted mode (0x2000550d), then the deferred
  call 0x47c710(mode) is (re)scheduled through 0x458ed2/0x458d82 and posts
  the message that reaches _connectParamReq_impl on the BLE task.

WHAT THIS EXTENSION ADDS

  Field 127 (phone -> glasses): ['B','L',1,op]
    op 0  BALANCED  the boot default: the stock 15..30 ms link, and slow
                    requests become fast ones while the phone owns the display
    op 1  FAST      7.5 ms / latency 0; every request becomes a fast one
    op 2  QUERY     no change (the reply below carries the state)
    op 3  SAVER     power.c asks for slow while the display is blank; slow is
                    the stock 45..90 ms with latency 0, so the lens never
                    sleeps through a delivery
  Field 128 (appended to every settings READ reply):
    ['B','L',1, mode, side, wanted_mode, applied_mode, min16, max16, latency16,
     live_interval16, live_latency16]
    mode is 0 balanced, 1 fast, 3 saver;
    min/max/latency are the profile the last request used; the live pair is
    the connection as currently negotiated (0 when there is no connection).

  With ble_fast set, hook 1 turns every requested mode into fast (so the
  delayed slow request is neutralised, as upstream does), hook 3 only calls
  the link "already fast" when it really runs at 7.5 ms / latency 0 (a phone
  or Mac link that starts at 15 or 30 ms otherwise satisfies the stock test
  and no request is ever sent), and hook 2 points the profile slot at a RAM
  copy of the stock fast entry with min = max = 7.5 ms and latency 0 before
  the request is sent. Each lens has its own link, so the phone sends the control
  to both. Mode 11 cleanup returns the link to stock.

  Field 128 also carries the interval and latency (+0x18/+0x1a) of the
  connection record the classifier sees (the object at 0x200775f8) after the
  profile, so the phone can see what the central actually granted rather
  than what was asked for.

  The LE 2M feature bit stays enabled statically (patch_compress.py): it only
  exposes the PHY, the phone still has to request it.
```

Before `BLE_CONN`:

```text
The connection record _connectParamReq_impl hands the classifier (0x47c4a4
loads it from 0x200775f8); the getter at 0x475400 returns a different object.
```

Before `__attribute__`:

```text
Hook 3: replaces `bl 0x47bbf6` at 0x47c4aa. The stock classifier answers
"already fast" for any link under 31.25 ms with zero latency, and the
request ends there, so a link that came up at the central's default 15 or
30 ms would never be asked for 7.5 ms. While fast mode is on, only a
7.5 ms / latency-0 link counts as fast. In the other modes a 7.5 ms link
never does, or leaving FAST would keep it.
```

Before `__attribute__`:

```text
Hook 2: replaces `bl 0x47b940` once the stock code has stored the profile
pointer. Runs on the BLE task, so the RAM copy is written here and nowhere
else; the control path only flips the flag.
```

Before `__attribute__`:

```text
Hook 1: replaces `bl 0x475400` at 0x47bdb8, right after `movs r5,r0` saved
the mode (2.3.0.24 also keeps the request generation in r7, untouched here). r5 is the caller's copy of the mode for the rest of the function,
so it is rewritten here and the connection getter is tail-called.
```

## patches/cfw_context.h

Before `CFW_FID_RING`:

```text
Persistent CFW-owned state, independent of EvenHub image containers. The
full-panel 640x480 packed-4bpp shadow is an owned heap-13 allocation
(image_buffers.c) fed only by the private SID-0xf0 transport
(message_transport.c); the stock EvenHub image path is untouched since
revision 31. A mode-6 keyframe seeds it. The bookkeeping
is anchored by a pointer in 1 KiB of SRAM explicitly
removed from the top of the stock primary TLSF arena by patch_compress.py. The
stock arena is [0x2027299c,0x2029f8a8); the patched size is 0x2cc00, reserving
[0x2029f59c,0x2029f8a8) for CFW. Its first word holds the context pointer and
its second holds a magic-guarded sticky allocation-failure diagnostic. This is
deliberately carved out rather than
inferred padding: 0x20003ffc, used before EVENCFW/11, is actually the +0 callback
of the BLE-RX lifecycle object and stock code can BLX through it. The struct's
`magic` guards against warm-reset garbage; the slot ptr is range-checked before
dereference.
```

## patches/compass.c

```text
2.3.0.24: capture the GAF output before DRV_IMUDataParserCallback clears it.
The stock parser can select GRV, GMRV, or RV into the same quaternion slot.
Keep a timestamp-keyed sidecar for each of its 20 records; sampling and report
selection both run on the sensor-hub task. Never infer the source later from
a global that may already describe a newer sample.

Replace the heading-report call at 0x4b90ce, preserving its stock UI event,
and send one sid-8 command-15 notification directly. This replaces the old
CFW global-display forwarding hook (it must not also emit a second heading).
Stock Navigation remains untouched. The sender copies its stack payload.
2.3.0 filters centidegrees before this call, which still receives whole
degrees. Diagnostics describe the latest captured input to that filter;
the heading itself can incorporate older samples through stock filtering.

Root protobuf field 100 is an optional 12-byte diagnostic extension:
  'C','M',1, accuracy, anomalies, source, flags,0, sample_ms_LE32.
accuracy/anomalies: 0..3 / 0..2; 255 = unavailable.
source: 0 none/unknown, 1 GRV, 2 GMRV, 3 RV.
flags: bit7 matching capture, bit0 GRV valid, bit1 GMRV + heading valid,
bit2 RV + heading valid, bit3 fresh magnetic bias/flags in this GAF frame.
Magnetic flags otherwise carry the driver's last known values.
```

Before `COMPASS_SEND`:

```text
Thread_MsgPbNotifyByBle, as called by stock navigation at 0x59f58c.
MsgPbTxByBle (0x47ef04, used by ALS replies) gives the wrong frame flag.
```

Before `compass_preserve_accuracy`:

```text
DRV_IMUSetSensorParameters, 2.3.0.24, at 0x4b75be:
  movs r1,#0; strb r1,[r0]
r0 points at the driver's magnetic accuracy byte (0x20078475). The next
instructions reload it into r2 and call the vendor bias-restoration API
with the driver's cached bias. That API restores covariance as well as bias.

Replace only this reset with a BL. Return the pointer in r0; r1/r2/r3 are
overwritten before use, flags are dead, and LR is saved by the stock prologue.
Preserve the current accuracy, including zero/downgrades, rather than a
historical maximum. The stock FIFO parser continues updating bias/accuracy.

Read the framebuffer (session) lease without cfw_fb_lease_active(): its
expiration path frees display resources, which this sensor-task hook must
not do. No allocation, sensor I/O, or state restoration occurs here. A missing
context, released/expired lease, or invalid accuracy uses the stock reset.
Do not gate on compass_forward: stopping reports may itself reconfigure IMU.
```

## patches/debug.c

```text
--- glasses-side timing: Arm DWT cycle counter, clock derived by calibration -----
CYCCNT is a free-running core-cycle counter (~4 ns). To use it we (1) UNLOCK the DWT
via its CoreSight software-lock register (write 0xC5ACCE55 to LAR at DWT_base+0xFB0)
— without this, writes to DWT->CTRL are ignored and CYCCNT stays 0 (observed on hw);
then (2) set DEMCR.TRCENA and DWT->CTRL.CYCCNTENA. We re-assert all three cheaply per
measurement (only the idle SWO-trace block touches DEMCR).

To convert cycles->us we need the core clock. The guessed global 0x200774e0 reads 0
on hardware (it's only written on a DVFS event, if ever), so instead we CALIBRATE:
measure how many CYCCNT cycles elapse across one edge of the firmware's 1 ms OS tick
(RAM 0x20077e4c, SysTick chain) — that IS cycles-per-ms. Cached in the ctx; a bounded
spin falls back to 250 MHz if the tick never advances. All divides are 32-bit
(hardware UDIV) — a 64-bit divide would emit an external __aeabi_uldivmod build.py
rejects. (Limitation: cached across DVFS; a clock switch makes the figure ~stale.)
```

Before `cfw_timing_wanted`:

```text
Time a region of code with the DWT cycle counter (see the timing note above):

  uint32_t t; cfw_time_start(&t); ...work...; uint32_t us = cfw_time_end(&t);

start re-asserts the DWT unlock/enable (cheap, and the state is not ours to assume)
and calibrates cycles-per-ms if that hasn't happened yet — deliberately BEFORE the
start stamp is taken, so the one-time ~1-2 ms calibration spin is never billed to the
region being measured. Regions may nest: by the time an inner start runs, the outer
one has already primed the calibration. end converts to microseconds; the subtraction
is unsigned, so it tolerates one CYCCNT wrap (~17 s at 250 MHz).
Revision 53: the counter runs only while the phone wants timings (perf logs)
or the overlay shows them; otherwise both measurements read 0.
```

Before `cfw_draw_flags`:

```text
Terminus 6x12 diagnostic overlay at the top-left of the packed framebuffer.
First line: sticky REORDER/SKIP/DUP/ALLOC flags and previous
worker/present durations in microseconds. Second: last received SID-0xf0
message size and CRC. Third: total free / maximum malloc request for each
heap, in whole KiB (LVGL = heap 13 @ 0x2013519c, EvenHub = 0x2020219c,
Other = the primary arena @ 0x2027299c). Heap snapshots are approximate;
failed validation displays ?/?. Suppressed when diag_hide is set (mode 7).
present_buffer keeps rows 0..50 in every dirty range while the overlay is on.
```

Before `heap_object_stats`:

```text
Stock heap 27 is reduced from 0x2d000 to 0x2cc00, reserving the final
1 KiB for CFW state. These are the LVGL, EvenHub, and other heaps.
```

## patches/gesture_fwd.c

```text
Source-qualified gestures while Faceclaw owns the EvenHub framebuffer.
2.3.0.24 dispatcher 0x44480a keeps source at r6[0], subtype at r6[2..5].
Its new menu-off checks discard press/release BEFORE the UI poster. Hook
each first state getter instead: owned events exit through 0x445182;
unowned events replay that getter and retain every stock guard and action.
All three sites have dead r1/r2 and a saved, eight-byte-aligned stock frame.
```

Before `gesture_ring_press_mode_impl`:

```text
Wrap the dispatcher's mode lookup at 0x44484a. r6 holds the full input
record: u16 source at +0, unaligned u32 subtype at +2. The return value is
still the original mode pointer, and stock dispatch continues.

Ring touch-down (source 4, subtype 0x0d) goes out as event 14. It is
ring-specific: the stock SysEvent sender leaves its source 0 (unspecified),
so the phone derives ring provenance from the event ID.

While an app owns the screen the IMU head-tilt records come through this
dispatcher, never through the display thread's idle policy (which only
sees them with no page up, where stock opens its own dashboard). A lift
(sub-event 6) goes out as event 12 and the head returning (7) as event 15,
gated by the stock head-up switch as the idle policy gates its own.
```

Before `GESTURE_ENTRY`:

```text
BL sites: press 0x444940, release 0x444d08, tap-long 0x44499c.
Preserve an aligned shim frame, and restore it on either exit. The stock
success epilogue returns zero and unwinds the caller's 56-byte frame.
The unchanged path calls the displaced no-argument getter at 0x464826.
```

Before `headup_gate_impl`:

```text
Idle-input forwarding at the display thread's type-7 input dispatcher: the
`bl SVC_Settings_AppLaunchCheck` at 0x467cf4 (FUN_0046f402, which fails only
for OTA, silent mode or product test). The stock result passes through
unchanged; when it is 1 the record (u16 source at +2, u32 subtype at +4) is
handed to faceclaw_idle_input_forward before the stock idle policy acts on
it and frees it. Head-tilt records only reach this dispatcher with no page
up, where that policy opens the stock dashboard (faceclaw_display_start_headup
in settings_ext.c defers it to the phone under the wake lease); with a page
up they go through the UI dispatcher hook above instead.
```

Before `__attribute__`:

```text
Replaces `bl FUN_0046f402` at 0x467cf4. r4 is dead at the site but is
preserved anyway; after our two-word push the caller's message slot
([sp, #0xc] at the BL) sits at [sp, #0x14].
```

Before `FACECLAW_BRIDGE_RING_REPORT`:

```text
Faceclaw/19: preserve each complete R1 report BEFORE the stock 100-tick
suppression at 0x47913e. While the framebuffer lease is held, these reports
go to the phone once, through the right lens. Left ingress relays the raw
report across the existing ordered frame bridge before phone serialization.
No lease (including expiry), legacy reports and other packet families replay
the exact original receiver. Nothing changes before Faceclaw takes ownership.

EvenHub SysEvent field 100 is a 12-byte private extension:
  "RI", version=1, flags=1, wireType, aux, speed, reserved=0, tick LE32.
Tick is the original ring clock, NOT a glasses/phone epoch. Unknown wire
types use SysEvent 127: visible to diagnostics and useful for reproducing
stock suppression, but never interpreted as a click or system exit.
```

```text
Match the stock SysEvent sender at 0x4efb92. FW_SEND creates a
reply (flag 0), which the phone correctly rejects as an input event.
```

## patches/malloc.c

Before `__attribute__`:

```text
Allocate from the independent 820 KiB TLSF arena at 0x2013519c. Go through
the stock generic heap coordinator rather than calling TLSF directly so the
descriptor's mutex, current-byte counter, and peak-byte counter stay valid.
```

Before `tlsf_max_request`:

```text
Stock mapping_search (0x49ae8e) rounds requests up to a TLSF bin;
mapping_insert (0x49ae60) rounds free blocks down. There are 32 bins per
power of two, with 4-byte bins below 128 bytes. A request above the lower
edge of the largest occupied bin skips that bin, even if its block fits.
Generic heap malloc (0x48c1e8) adds no per-request header of its own.
```

## patches/malloc.h

```text
Stock mutex-protected EvenHub TLSF wrappers. Both load the arena pointer
from 0x20077ed0 (arena 0x2020219c, size 0x70800 in firmware 2.3.0.24).
```

Before `TLSF_CONTROL_BYTES`:

```text
The stock TLSF build is the 32-bit, 4-byte-aligned configuration. A pool made
by tlsf_create_with_pool() starts after its 0xc74-byte control structure. Its
physical block chain has a size/status word at the pool address, then another
size/status word every (block size + 4) bytes, and ends with a zero-size word
at arena_end - 4. Sum the payload capacity of free blocks and find the largest
ordinary (4-byte-aligned) malloc request, validating every
step so an uninitialized pool or a concurrent split/coalesce produces "?"
instead of an out-of-arena read or a bogus free-space value.

TLSF is not itself thread-safe. These diagnostics deliberately do not take the
allocator mutexes: they run in the display path, must not stall it, and a
validated approximate snapshot is preferable to introducing lock ordering
into that path. The aligned 32-bit metadata reads are atomic on this core.
```

## patches/memory.c

```text
Scalar Thumb-2 for the Apollo510's Cortex-M55, without depending on FP/MVE
context or unaligned-access settings in the stock firmware. Equal alignment
lets us peel bytes then copy aligned words; differing alignment uses bytes.
The 16-byte memcpy blocks let Clang select aligned ARM word loads/stores.

Unlike __builtin_memcpy with a runtime size, __builtin_memcpy_inline cannot
call memcpy (or an ABI helper). no_builtin also prevents loop recognition
from introducing recursive library calls. Keep the exported implementations
out of line so every caller shares the bulk-copy machinery.
```

## patches/mic_control.c

```text
Microphone-control + multi-channel routing CFW extension for the G2
(SybilSight "glasses -> microphones").

TOPOLOGY. Each temple is its own Apollo510 and its own BLE endpoint, and each
temple carries a PAIR of microphones (front + rear along the temple). So the
system is two independent 2-mic arrays: the phone connects to Left and Right
separately and receives at most 2 channels from each. There is no shared audio
hardware between temples, so each temple captures, encodes, and streams its own
pair on its own clock and its own link. The phone reassembles the four channels
and does array processing (beamforming / noise isolation / direction detection,
fused with the compass + IMU heading it already receives) itself.

STOCK PIPELINE (openCFW recovery of the original g2_2.2.6.10 image; every
callable entry below was re-matched against g2_2.2.9.22 by its complete
normalized function body). The behavior is pinned by the manifests in
evenRealities-openCFW/g2/tools/manifests/g2-service-audio-*.tsv,
g2-service-algo-*.tsv, and g2-production-mic-*.tsv, with the narrative in
g2/docs/research/g2-service-audio-recovery.md, g2-service-algo-recovery.md,
and g2-production-mic-recovery.md):
  service_audio.c          0x005930F8...             two PCM app slots + LC3
  service_algo_process     0x005adf18                per-frame SSR + TDOA angle
  production mic init      0x005ab8ca...0x005A8E6E codec/PDM, mono/stereo
  drv_pdm_production.c      follows service_audio    Ambiq PDM capture driver
The stock two-channel capture already exists (codec front end, stereo callback,
source slot 0), and service_algo_process already returns a signed
TDOA angle + SSR per frame -- the bearing a beamformer wants. What stock lacks,
and this file adds, is (a) a control plane so the phone can choose front end /
channels / rate / codec / bitrate, and (b) a routing path that forwards BOTH
channels (instead of the stock mono average) plus the angle and a timestamp, so
the phone can beamform.

CONTRACT. Rides the already-wired sid-0x09 settings hooks (settings_send_wrapper
/ settings_decode_wrapper), so NO new binary patch offsets are introduced -- the
injected blob just grows and gen_patches.py recomputes sizes/checksums.

  field 103 (RX)  ['M','C', ver=1, op, <op payload>]
    op 1 CONFIGURE  [src, chanMask, codec, fmt, rateLo, rateHi, brLo, brHi, flags]
         src      0 = codec DMIC/I2S front end, 1 = Ambiq PDM mics
         chanMask bit0/bit1 = enable this temple's front/rear mic
         codec    0 = LC3 encoded, 1 = raw PCM passthrough
         fmt      0 = 16-bit, 1 = 24-bit, 2 = 32-bit PCM sample width
         rate     LE16, sample rate in units of 100 Hz  (160 = 16 kHz; clamp 80..480)
         br       LE16, LC3 target bitrate in units of 100 bps (0 = default; <=5000)
         flags    bit0 MIC_FLAG_BEAMFORM  append the SSR/TDOA angle to each frame
                  bit1 MIC_FLAG_ARM_HW    bring up capture + streaming (GATED)
         Arming also starts a fail-open 90 s streaming lease (below).
    op 2 QUERY      push the live config now as a field-104 notify (and it is
                    also appended to every sid-0x09 settings READ response)
    op 3 STOP       tear down the CFW capture session, restore stock
    op 4 RENEW      renew the streaming lease without touching the config

  field 104 (TX)  ['M','C', ver=1, active, src, chanMask, codec, fmt,
                   rateLo, rateHi, brLo, brHi, flags, hwArmed, sideId,
                   framesLo..framesHi(32), effRateLo, effRateHi]
    `rate`/`br` echo the REQUESTED values; `effRate` is what capture actually
    runs at (see EFFECTIVE vs REQUESTED below). `sideId`: 1 = right temple,
    2 = left temple.

The phone sends an IDENTICAL CONFIGURE to both temples for a consistent array;
each temple answers field 104 on its own link so SybilSight can confirm they
match before enabling its radar-style beam view.

MULTI-CHANNEL STREAM FRAME (glasses -> phone, via the stock streaming-notify
BLE facade), fixed 21-byte header:
  [0]  'S'   [1] 'M'   [2] ver=1
  [3]  flags       config MIC_FLAG_* bits, plus bit7 = payload truncated
  [4]  seqLo  [5] seqHi        (low 16 bits of the frame counter)
  [6..9]  tick     u32 LE, this temple's 1 ms OS tick at packetization
  [10] nCh         channels in the payload (1 or 2)
  [11..12] rateDiv u16 LE, EFFECTIVE sample rate in units of 100 Hz
  [13] fmt         PCM width code as configured (0=16/1=24/2=32-bit)
  [14] codec       what the payload ACTUALLY is (0 = LC3, 1 = raw PCM)
  [15..16] angle   s16 LE, on-device TDOA angle (degrees; 0 if not computed)
  [17..18] ssr     s16 LE, on-device SSR ratio (0 if not computed)
  [19..20] payLen  u16 LE, payload bytes that follow
`tick` gives coarse host-side L/R alignment; `angle`/`ssr` are this temple's
own-pair estimate (only computed when MIC_FLAG_BEAMFORM is set AND the frame
is 2-channel 16-bit -- the recovered algo object expects interleaved stereo
16-bit input). CHANNEL LAYOUT CAVEAT: the recovered stereo production callback
dispatches the two channels as back-to-back 400-byte blocks (concatenated, not
interleaved) when channel extraction is enabled, and forwards the raw source
buffer when it is not. The payload is the dispatched buffer verbatim; which
layout a live session produces is a validation-gate item -- confirm on
hardware and pin it in the SybilSight demuxer.

EFFECTIVE vs REQUESTED. The recovered init entries take no rate/width/bitrate
arguments -- stock capture runs the LC3 voice pipeline's fixed 16 kHz. The
requested rate/bitrate are therefore stored and echoed (so the UI round-trips
user intent) but capture runs at MIC_RATE_DEFAULT until the codec/PDM
reconfiguration seams are recovered; stream frames carry the EFFECTIVE rate,
which is the one the host DSP must trust. Likewise a requested codec=LC3 keeps
streaming raw PCM (frame byte 14 says so) until the on-device per-channel
LC3 encode path (SVC_Lc3EncodeMono) has a validated ABI: raw
frames always carry the true multi-channel samples the beamformer needs, so
"best quality" is the default rather than a failure mode.

STREAMING LEASE (fail-open, same paradigm as the wake + framebuffer leases).
An armed session is only kept alive while the phone renews it: CONFIGURE and
RENEW both push the deadline MIC_LEASE_MS out and (re)arm a one-shot osTimer
watchdog. If the phone disappears, mic_pcm_tap stops emitting immediately at
the deadline (cheap signed tick compare) and the watchdog tears the capture
hardware down from the RTOS timer thread. Mode-11 session cleanup
(cfw_cleanup_session) also tears the session down, so a departing custom app
cannot leave the mics running.

SAFETY / STATUS. A CONFIGURE without MIC_FLAG_ARM_HW only stores and advertises
the configuration -- it touches no audio hardware and cannot fault. The capture
+ streaming path (mic_session_start / mic_pcm_tap / mic_session_stop) is
compiled in but runs ONLY when the phone sets MIC_FLAG_ARM_HW, and every
firmware entry it uses is an address-pinned but ABI-INFERRED seam (the tap
callback signature, the codec-init channel selector, and the streaming-notify
sender args are recovered behaviourally, not to register level). Those seams
MUST be confirmed on sacrificial hardware before a phone build ships with
ARM_HW enabled. Self-contained: no external symbols, no writable globals;
state lives in the customCfwContext singleton, guarded by magic + bounds.
```

Before `pcm_register_fn`:

```text
SVC_PcmAppRegister(slot, app_id, callback) — recovery: "registers one callback
and application ID in either of two PCM source slots"; SVC_PcmAppProcessData
dispatches to the registered callback INSTEAD of the stock mono-average
fallback. Argument order is inferred.
2.2.10 (SybilSight overlay, disassembled 2026-09-13 at 0x00595F74/0x005960CC):
SVC_PcmAppRegister(app_id, slot, cb): r1 is the slot (must be < 2, stored at
entry+4 and compared by the dispatcher), r0 the owner id stored at entry+0
(the stock audio front ends use 0x10B) and r2 the callback stored at entry+8.
Re-registering an occupied slot clears and overwrites it. Unregister compares
entry+0 with its first argument, so the owner id must match what was
registered. The upstream (slot, app_id, cb) order put 0x4643 into the slot
check, which failed, so the tap was never installed and no frame was sent.
```

Before `algo_process_fn`:

```text
service_algo_process(pcm, length, &ssr, &angle) — disassembled at 0x005ADF18:
four arguments; the stock dispatcher's own fallback calls it with its (pcm,
length) pair and two stack halfword slots. The upstream three-argument call
left r3 uninitialised and the angle store wrote through a stray pointer.
```

Before `audio_notify_fn`:

```text
Thread_MsgStreamingNotifyByBle @ 0x0047ed08 — the facade the stock fallback
path forwards its completed LC3 packet through ("transport-one subtype-one
wrapper"). ABI inferred as (buf, len).
```

Before `FW_MIC_SIDE`:

```text
_private_getCurrentRoleStatus getter (rebased to 0x00465d4d on 2.2.10.10 by the address
profile): returns RAM byte set from GPIO156 at boot, 1 = RIGHT, 2 = LEFT, 3 = unknown.
```

Before `codec_ctrl_fn`:

```text
2.2.10.18: the code seam below is a 2.2.9.22 literal rebased by the address profile; the RAM cells are 2.2.10.10 addresses (RAM is not rebased).
thread.audio's own codec-control primitive: posts {id 0, param} to the audio thread.
param 1 = DMIC open + I2S output on + I2S init + arm the 2 s "codec audio check" timer;
param 0 = timer stop + I2S deinit + I2S output off; param 2 = full GX8002 reboot (1.75 s
blocking) — never used here. This is what the stock audio manager's acquire/release use.
ABI (uint32 param) INFERRED from stock callers 0x5ab8ca (production init: `movs r0,#1;
bl 0x5565e0`) and 0x56ac64 (acquire). Gated behind MIC_FLAG_MGR_CTRL from the phone.
```

Before `codec_prep_fn`:

```text
2.2.10.28: the codec-prep message the stock service_audio_manager acquire (0x56ac64) posts
to the audio thread IMMEDIATELY BEFORE ctrl(1). Disassembly (2026-09-14): acquire does
`movs r0,#1; bl 0x556602` then `movs r0,#1; bl 0x5565e0` — 0x556602 posts codec message
subtype 1 via the audio-thread poster 0x5561b0 (queue 0x200046f8), which is the GX8002
configuration step. Every earlier CFW candidate posted ONLY ctrl(1) (I2S peripheral on)
and never this prep, so the GX8002 chip was never told to produce valid audio and the I2S
DMA read its free-running output as full-scale noise (the array-capture root cause). Doing
prep(1) then ctrl(1) reproduces the exact clean bring-up the stock LEFT mic uses; it has no
side gate so it works on the RIGHT temple too. 2.2.9.22 literal 0x00556602 rebased to
0x005599ef by the profile (0x556602 on 2.2.10.10, Thumb +1). ABI (uint32 subtype) inferred
from the two stock callers 0x556602 (subtype 1) and 0x556624 (subtype 4).
```

Before `CODEC_ON_FLAG`:

```text
RAM cells read by the codec watchdog (0x5564d2) and the codec-control handler (0x556404):
  CODEC_ON_FLAG   u8   1 while the on-path completed; the one-shot check only runs if set
  DMA_FRAME_COUNT u32  fresh 50 ms DMA frames consumed since codec-on (check needs >= 20)
  I2S_INIT / CODEC_POWER u8  driver state; SYNC_FLAG u8 master/slave boot-sync state
  APP_SLOTS       u8[8] service.audio.manager app table (LEFT only): release shuts the
                  hardware down when every slot is 0. Slot 7 is unused by stock apps (1..6).
```

Before `BLE_CONN_CTX_PTR`:

```text
2.2.10.19: phone-link connection parameters as granted by the central. The slave
connection context pointer lives at 0x200775f8; the update-event handler (0x47cc08)
stores the granted interval (+0x18, 1.25 ms units), latency (+0x1a), supervision
timeout (+0x1c, 10 ms units) and profile mode (+0x1e, 0xa3 fast / 0xa4 slow) there.
0x20078411 is the fast-mode-in-effect flag (set by the update-event handler when the
central grants the fast profile, cleared when it leaves it; 2.2.10.19-.23 mislabelled
it "central connected"). Read-only diagnostics.
```

Before `BLE_REQ_MODE_LAST`:

```text
2.2.10.26: request-path state cells, read-only, appended to the 'ML' record so the phone
can see whether a fast request was made, deferred, capped or accepted:
  0x2000550b last mode handed to _connectParamReq_impl (0xa3/0xa4)
  0x2000550c mode currently accepted (written by the update-event handler 0x47cc08)
  0x2000550f mode the 45 s rate limiter is holding for its retry timer
  0x2000550d mode recorded by the request setter 0x47b922
  0x20078410 fast-budget link bitmask (bit per link, cap 2; 0x47b61e/0x47b736)
  0x20078413 rate-limiter pending flag (0x2007760c its timestamp)
  0x200775fc request counter (0x47b922 increments it on every request)
```

Before `conn_speed_fn`:

```text
2.2.10.24: request the fast connection profile ourselves. Disassembly (2026-09-14) of the
2.2.10.10 connection-parameter path showed stock only asks the central for the fast
profile when (a) its streaming dispatcher (_dispatchMsgTxByBle 0x47e5de) is backpressured
(ESS queue deep) or (b) the phone sends the protobuf device-config ConnParams.setSpeed =
FAST, or (c) OTA / image transfer paths. Our array stream never backpressures, so no
request was ever made and every candidate measured the Mac's 30 ms default. This seam is
the setter the protobuf handler (0x4d3eba) calls: it records the requested mode (0xa3),
(re)starts the 0 ms request timer whose callback (0x47c710) posts event 0xb9 to the BLE
task, and the task-side _connectParamReq_impl (0x47c0e8) issues DmConnUpdate with the
fast table (15/15 ms on this candidate). Argument 0 = keep fast (no 60 s auto-slow),
exactly what the protobuf handler passes. It only touches flags and an app timer, so it
is safe from the settings-write context that runs mic_apply_control. ABI (uint32
auto_slow) inferred from the protobuf handler (`movs r0,#0; bl`) and the 60 s timer arm
behind a nonzero argument. 2.2.9.22 literal, rebased to 0x0047d6cd by the profile.
```

Before `common_data_fn`:

```text
2.2.10.51: stock common-data handler for inter-temple frame 0x010C (audio-manager peer
sync: DMIC open/close + init handshake). Reached only through the rodata dispatch table
entry {0x010C, handler, 0} (2.2.10.10 0x6c12a0 / 2.2.9.22 0x6be5b0), which the patcher
repoints at mic_peer_sync_hook below.
2.2.10.65: the common-data dispatch calls a registered handler as
handler(uint32_t recordId, const uint8_t *data, uint32_t length, void *entry) -- confirmed by
disassembly of the stock 0x010C handler (2.2.10.10 0x56b1f6 / 2.2.9.22 0x0056b1f6: r1=data,
r2=length). The .51-.64 hook took (data, len) and so read the record id as its data pointer,
which is why relay control packets were never recognised (ctlRx stayed 0).
```

Before `peer_send_fn`:

```text
2.2.10.62: inter-temple common-data send, as used by the audio manager's peer-sync sender
(2.2.10.10 0x46b0ac, 2.2.9.22 0x0046b0ac, identical bodies): send(record_id, buf, len, 0).
```

Before `lc3_encode_fn`:

```text
2.2.10.62: stock LC3 wrapper SVC_Lc3EncodeMono (2.2.10.10 0x595d3c, 2.2.9.22 0x00595d3c):
encode(pcm, bytes, out, &written, ctx); ctx = {u8 fmt; u32 dt_us; u32 sr_hz; u32 nch; u32 ch;
u32 bitrate; void *enc; u8 mem[]} — the encoder is created lazily inside mem when enc == 0.
Interleaved input: bytes must be a whole number of frames of (samples * nch * 2).
```

Before `MIC_FLAG_PHY_2M`:

```text
2.2.10.50: bit3 asks the temple to request the LE 2M PHY on its phone link when the session
arms. Stock never requests a PHY change on the phone link (RING_SetPhyProcess only touches
the ring link, DmSetPhy 0x4ddb04 has that single caller), so a 2M-capable central that does
not initiate the update itself stays on 1M for the life of the connection. 2M halves on-air
time per byte for the array stream (radio energy + notify-queue headroom).
```

Before `MIC_STOCK_OWNER_ID`:

```text
Owner id the stock codec/PDM front ends register their own callback under
(production_codec_mic_func_init at 0x005AB8CA: SVC_PcmAppRegister(0x10B, 0, cb)).
The tap re-registers slot 0 under the same id so the stock deinit's
SVC_PcmAppUnregister(0x10B, 0) still matches and tears the slot down.
```

Before `RELAY_RECORD_ID`:

```text
2.2.10.51: the RIGHT temple ignores inter-temple audio sync frames while its array session
is armed and its codec has been power-cycled. Measured 2026-09-15: every LEFT bring-up
that goes through the stock audio manager (acquire) emits a 0x010C sync that makes the
RIGHT re-initialise its codec without a rail cycle — which is exactly the noisy state. With
the RIGHT deaf to the peer sync, the LEFT is free to use the manager (it is the hardware
owner and needs it to stream) without perturbing a clean RIGHT. Every other frame and
every unarmed state passes straight through to stock. External linkage so -O2 keeps it
(no C caller; the dispatch table points here).
----------------------------------------------------------------------------------------
2.2.10.62: microphone relay. CONFIGURE codec 0 (LC3) selects it. The RIGHT temple encodes
its two channels and sends each 50 ms DMA chunk to the LEFT over the common-data link
(record 0x010C with a CFW magic byte the stock handler never uses); the LEFT encodes its own
pair, pairs the nearest RIGHT chunk by time, and emits one 4-channel notify to the phone.
```

Before `if`:

```text
2.2.10.30: hold an audio-manager app-slot on the LEFT while we tap. The manager powers
the codec down only when EVERY app-slot reads 0 (release path). The app keeps the stock
codec up (setMicEnabled true → stock voice path holds a slot, I2S initialised, clean),
then our tap steals PCM slot 0 so the stock LC3 encoder stops getting frames. The stock
voice path, starved of LC3, then RELEASES its slot; with no slot of our own held that
dropped every slot to 0 and the manager tore the codec down (I2S 1→0, measured
2.2.10.29: pre-arm i2s=1, armed i2s=0). Holding slot 7 keeps a client registered so the
manager keeps the codec — and its live, clean I2S — up for the life of the tap. Slots
1..6 are stock; 7 is unused. The RIGHT temple has no audio-manager, so it brings its own
codec up (prep+ctrl) and holds it (nothing tears it down; the tap suppresses the 2 s
codec-audio-check by clearing CODEC_ON_FLAG).
2.2.10.33: reboot the GX8002 only on the temple that needs it. 2.2.10.31 showed a
codec-chip reboot (op 2) un-wedges a codec stuck streaming full-scale noise (the RIGHT
temple went clean, RMS ~0.005), but a reboot also fires the boot-time inter-temple sync
that CLOSES the other temple's DMIC, so rebooting both broke whichever temple armed
before the last reboot. The RIGHT was the wedged one; the LEFT produces audio from a
plain bring-up. So: RIGHT reboots its GX8002 then brings it up; the LEFT skips the reboot
and just brings its codec up. The phone arms RIGHT first, then LEFT, so the LEFT — armed
last — reopens its own DMIC after the RIGHT's reboot-close has run, and nothing reboots
after it. Both then run clean and independently, exactly the per-temple capture the phone
merges and beamforms. CODEC_ON_FLAG is cleared so the 2 s codec-audio-check does not
reboot-loop while the codec settles.
2.2.10.35: ONE-SHOT GX8002 power-cycle per host boot, then plain bring-ups.
The .31-.34 sweep established the facts: the GX8002 voice codec produces clean audio
only after its power-cycle (codec-control op 2: power off, 100 ms, power on, re-init);
a plain configure + I2S enable from cold always yields the chip's free-running
full-scale noise (.34), but a plain bring-up RIGHT AFTER a power-cycle is clean (.33).
One temple's power-cycle also cleans the other via the inter-temple codec sync. The
only cost is that the ~1.75 s blocking reboot overruns the phone-granted 720 ms link
supervision, so the rebooting temple's link is rebuilt — and the phone then re-arms
(it treats an armed link rebuild as "pair rebooted; re-arming").
So: cycle the codec exactly once per host boot, on the first arm. That arm may cost a
link rebuild; the re-arm finds mic_codec_cycled set and does a plain bring-up on a
freshly-cycled, clean codec — both temples, no further reboots, no further link
disruption for the life of the boot. mic_codec_cycled lives in the reserved-RAM
context, so it survives link rebuilds and resets only with the host. On a CFW build
the four-mic array is the sole microphone, so nothing else ever re-wedges the codec.
```

Before `if`:

```text
2.2.10.52: NON-BLOCKING rail cycle. ctrl(2) blocks this (BLE message) thread through
the off-dwell and the codec's boot handshake; every RIGHT link drop landed ~0.8-1 s
after CONFIGURE — the central's supervision window — so the blocking reboot is the
prime suspect for the drops. Power off here; the settle timer powers on after the
off-dwell (stage 3), waits out the chip boot (stage 1 -> I2S deinit), then re-inits
I2S on the calibrated chip and taps (stage 2 -> mic_complete_bringup).
2.2.10.54: back to the stock blocking reboot, RIGHT only. The staged power-off /
power-on of .52/.53 never came up clean on either temple: ctrl(2) re-initialises
I2S immediately after power-on and the GX8002 evidently needs that clock to boot
and run its MicDelay calibration; with I2S off until the settle expired, the chip
booted and calibrated only when we tapped it (noisy). The link drops that made
.44+ cycle both temples were a bench artifact (the arm raced the pair reboot), so
the LEFT returns to the plain deferred bring-up that measured 110/0 clean in
.40/.41: the RIGHT's reboot fires the right->left audio sync, whose stock
DMIC close/reopen re-initialises the LEFT's codec through the manager it owns.
2.2.10.57: NO rail reboot on either temple. Fixed-bench measurements: LEFT plain
(stock-driven init, late tap) = 99/0 clean; every temple that ran the CFW reboot
(RIGHT in .56, both in .56) streamed noise despite the settle. The RIGHT's capture
showed dma=0 whenever the LEFT never touched the manager: the phone's stock-mic
disable is the LEFT's last release, which closes the codec/PDM paths and tells the
RIGHT to close its DMIC. So the LEFT re-opens everything the stock way — a manager
acquire (first acquire enables PDM + codec and sends the peer re-open) — and both
temples tap only after the stock init has had its calibration window.
```

```text
2.2.10.36: after its power-cycle the GX8002 runs its post-power-on MicDelay
calibration (the driver retries it up to three times). Tapping the DMA while it
calibrates breaks the calibration and the codec streams noise for the whole
session (measured: a sustained arm right after the power-cycle stayed noisy for
100 s, while arms that came a settle period later were clean). So leave the codec
running UNDISTURBED — PCM slot 0 empty, the stock fallback consuming, no tap — for a
settle window, and only then complete the bring-up and register the tap. Any arm
(this one or a re-arm after the link rebuild the power-cycle costs) that lands
before the codec is ready defers to the same ready tick.
2.2.10.44: BOTH temples rail-cycle (ctrl 2) — required for clean audio, and doing
it on both is what keeps the RIGHT's phone link alive (a right-only cycle dropped it
every time; the inter-temple sync coordinates them). But the RIGHT's cycle fires the
right->left audio sync (close / low-power / reopen), which killed the LEFT whenever
the LEFT finished its own bring-up at the same time (.38/.39: RIGHT clean, LEFT 0).
So the LEFT completes its bring-up MIC_LEFT_EXTRA_MS later — after the right's cycle
and that sync have fully run — while the RIGHT completes at the normal settle. The
phone arms right-first, so the right's cycle leads.
```

```text
Keep the (now silent) tap in slot 0 until ctrl(0) has been processed, so no
stock-format LC3 packet leaks from either temple during the hand-back; the tap
itself unregisters on its next call (being called proves it still owns the slot).
2.2.10.25: NO timer fallback. 2.2.10.23's 200 ms watchdog unregister ran after the
phone had already re-enabled the stock microphone, whose production init had
overwritten slot 0 with the stock callback under the same owner id (0x10B): the
blind SVC_PcmAppUnregister(0x10B, 0) then removed the STOCK callback and the stock
microphone went silent (measured 2026-09-14 12:24: no audio reached the recognizer
after three manager-mode cycles). A lingering tap registration is harmless: with the
codec off nothing dispatches to it, and both a stock enable and our next CONFIGURE
re-register slot 0 (SVC_PcmAppRegister overwrites an occupied slot).
```

```text
2.2.10.17: the stock pb TX path drops every settings notification on the LEFT temple
("left can't send pb", Thread_MsgPbTxByBle), so the phone never saw a left-produced
field-104 record. Mirror the bare 21-byte status body on the streaming-notify path
(no side gate); the phone already routes an 'M','C',1 record arriving on the audio
characteristic to its microphone-array status handler, attributed to the link.
2.2.10.18: both temples mirror the record on the audio path, with the codec driver's
state cells appended so the phone can tell "codec rebooting", "stock app released the
codec" and "BLE drops" apart: [21..24] DMA frame count u32, [25] codec-on flag,
[26] I2S init, [27] codec power, [28] audio sync flag, [29] app-slot bitmask,
[30] this temple's side (1 = right, 2 = left).
```

## patches/patch_compress.py

Before `BLE_MODE_BL_SITE`:

```text
Phone-selectable fast link (this fork's ble_link.c, settings field 127; stock by
default) instead of upstream's unconditional force-fast rodata/impl patches. Three
`bl`s inside the stock connection-parameter path are retargeted (2.3.0.24 sites,
located from the 2.2.10.10 ones by masked instruction-window match and confirmed by
decoding the hooked callees):
 * _connectParamReq_impl prologue `movs r5,r0 (mode); movs r7,r1 (generation);
   bl 0x475400 (connection getter)` -> ble_hook_mode rewrites r5 to fast (0xa3)
   while the toggle is on, then tail-calls the getter.
 * the impl's `bl 0x47b5c0(mode, conn)` request sender -> ble_hook_request swaps
   in a RAM copy of the fast profile entry with min = max = 7.5 ms, latency 0.
 * the impl's `bl 0x47b890(conn)` link classifier -> ble_hook_classify, so only a
   7.5 ms / latency-0 link counts as "already fast" while the toggle is on.
2.3.0.24 also stamps every deferred request with a 16-bit generation
(0x2007835c); ble_link.c packs it into the callback argument like stock does.
```

Before `AUDM_PEER_SYNC_TABLE_SITE`:

```text
Microphone peer sync (this fork's mic_control.c): common-data dispatch table entry
{0x010C, AUDM handler, 0}; the handler pointer (Thumb) is repointed at
mic_peer_sync_hook, which passes everything through to stock except the relay
peer-sync messages. 2.3.0.24: unique occurrence of the entry at 0x6c6268.
```

Before `VOLUME_GATE_BL_SITES`:

```text
Microphone volume gate (this fork's volume_gate.c): thread.audio hands every
captured PCM chunk to SVC_PcmAppProcessData (0x599780) from two `bl` sites, one
per capture front end (0x5596fe codec source 0, 0x55973a PDM source 1). Both are
retargeted at mic_gate_process, which tail-calls the stock dispatcher while the
gate is open and drops the chunk otherwise. Decoded 2026-10-10 from 2.3.0.24: the
only two BL encodings in the image that land on 0x599780.
```

Before `ANCS_SOURCE_BL_SITE`:

```text
ANCS relay (this fork). Stock ANCC profile object on 2.3.0.24 (profile_ancc.c,
0x4d750e..0x4d8ea0). Located from the 2.2.10.10 sites by masked instruction-window
match; each retargeted `bl` still decodes to the matching relocated stock callee
(anccActionListPush 0x4d7752, _anccNotiRemoveCback 0x4d793c, _ancsAnccAttrCback
0x4d8334, _anccParseAppAttributes 0x4d8530).
```

Before `ANCS_VALUE_BL_SITE`:

```text
Stock ANCS intake on 2.3.0.24. APP event dispatch 0x4d8c6c sends READ_RSP (5),
HANDLE_NTF (13) and HANDLE_IND (14) through 0x4d8cd6 to _ancsValueUpdate
0x4d7bec and ignores WRITE_RSP (9) and WRITE_CMD_RSP (10) at 0x4d8cde.

_ancsValueUpdate matches the handle and then returns unless all of these hold:
  byte 0x200044d4 == 1        notif_enable of the notification settings
  0x44ae14() == 0             no OTA
  byte 0x20074b29 != 1        _g_bleEfsFileTrans.isStart (0x20074ab4 + 0x75)
  tick - 0x20077580 >= 5000   tick stored on every DM_SEC_ENCRYPT_IND
_anccNtfValueUpdate 0x4d798c then drops ADDED and MODIFIED events with the
pre-existing flag before anccActionListPush, where the relay hook sits.

isStart is set by 0xC4 command 1 and cleared by the memset after command 2, on
success and on failure. A disconnect does not clear it. Each 0xC5 message is
limited to a 0x1020-byte buffer (0x4e4856); several messages append to the file
and each gets its own 0xC5 [1, status] reply.

ANCS handle list (*0x20077c88, also anccCb+4): NS, NS CCCD, CP, DS, DS CCCD.
AttcReadReq(conn, handle) 0x4ca67a, AttcWriteReq(conn, handle, len, value)
0x4ca6bc; completions carry the handle of the request.
```

Before `PRIMARY_TLSF_SIZE_SITE`:

```text
Reserve the final 1 KiB of the stock primary TLSF arena for CFW-owned fixed
state. Stock initializes [0x2027299c,0x2029f99c) with size 0x2d000 at
0x0048dae8. 0x2cc00 is the closest smaller value encodable by the existing
four-byte Thumb modified-immediate instruction, leaving
[0x2029f59c,0x2029f99c) outside the allocator. The next stock object starts at
exactly 0x2029f99c. CFW_CTX_SLOT in cfw_context.h uses the first reserved word.
```

Before `TAIL_REF_FALSE_POSITIVES`:

```text
A bytewise scan for absolute pointers into the reserved tail also interprets every
four-byte Thumb instruction as a little-endian integer. In 2.3.0.24 these reviewed
instruction sites happen to spell values in [CFW_RESERVED_BASE, CFW_RESERVED_END):
mostly `ldr/str ..., [rN, r9, lsl #2]` or `[rN,#0x29]`. The odd hit at
0x509fd1 spans ldr.w r2,[pc,#0x9f8] / movs r1,#0x20 (see ABI guard).
Keep the conservative
every-alignment scan, but exempt only these exact decoded instruction bytes/sites.
```

Before `GESTURE_PRESS_SITE`:

```text
2.3.0 removed the separate idle-mode call; this same hook now forwards idle
tap / long-press / release when the stock gate returns 1.
Menu remains tap-then-long-press. Plain subtype 3 posts UI event 8;
subtype 0xe posts release event 0x4a; the new subtype 0x11 starts at 0x44499c.
r6 holds the raw input record at all three sites. Hook the state getter before
the new press/release menu-off guards, preserving the complete stock path when
unowned and exiting through the stock success epilogue when owned.
```

Before `EVENAI_ENTRY_SITE`:

```text
Wakeword ("Hey Even") capture. The old patch unconditionally changed the
op==START branch in even_ai_display_ctrl, which also broke the official Even
app. Replace the first four bytes with a B.W trampoline: the injected entry
reproduces the overwritten push/mov and suppresses START only under Faceclaw's
volatile lease; with no lease it resumes at 0x4f919a byte-for-byte stock.
```

Before `tail_refs`:

```text
This reservation is safe only if the stock image has no absolute pointer
into the removed tail. Scan every byte alignment because the OTA container's
file-to-MRAM bias is not word-aligned. The allocator's original exclusive
end (0x2029f99c) is intentionally outside the rejected interval and is the
base of the next stock object.
```

## patches/patches_main.c

```text
Single translation unit for all injected CFW patch code.

Historically the patch sources below were each compiled and PLACED as a
separate relocatable blob, which meant they could not call one another and
patch_compress.py had to lay out several blobs at several base addresses. Compiling
them as ONE translation unit instead yields a SINGLE blob: build.py's mini-linker
resolves any cross-file call/relocation, and every injected entry point is simply
base + its offset in the one blob.

The sources deliberately share no typedef / macro / function names, so a plain
#include chain compiles cleanly. Each keeps its own `#include <stdint.h>` (idempotent
via the standard header guard). Order is not significant — build.py looks functions
up by name.

Being one translation unit is also what lets the injected code take the address of
its own functions (z_stream zalloc/zfree, the seq_tick osTimer callback) with plain
`&fn`: -fropi makes an intra-CU function address PC-relative and relocation-free, so
no load address is needed at build time. Splitting these back into separate CUs would
turn those into absolute relocations that build.py rejects.
```

## patches/ring_battery.c

```text
2.3.0.24: SVC_RingBattery_Update (0x517ac0) receives the R1 report;
ux battery-sync calls the cache setter at 0x517b48. The dashboard's getter
0x4ab556 calls 0x517b66, reading 0x2007837e (level) and +1 (charging).
0x4806c8 is the dashboard's role-aware ring-connected predicate.
See docs/ring-battery.md for the disassembly evidence and wire contract.
```

## patches/rle.h

```text
---- RLE over 4bpp pixels (the inner layer of modes 3 and 6) ----------------

See the RLE paragraph at the top of the file for the token format. The decoder is a
byte-at-a-time state machine that consumes the image handler's RLE payload,
writing pixels into a
rectangular 4bpp destination: `rows` rows of `rowbytes` bytes, row r at
base + r*stride. For mode 6 that's the whole shadow; for mode 3 it's the box within
it (rowbytes < stride). Runs cross rows freely — the nibble stream is the wire
order, not per-row.

`left` counts the nibbles still expected; the decode is complete only when it hits
exactly 0 with no token half-parsed. Overrunning it (or running past the last row)
sets `err` and the caller drops the frame.
```

## patches/scene.c

```text
---- Retained object cache -----------------------------------------------------

Every cache message starts [mode][epoch:u16][request:u16]. The epoch names
the cache incarnation the phone believes it is talking to; it changes when
the cache is reset, lost with the framebuffer lease, or released, so a
rebooted or flushed cache can never be mistaken for the old one. A message
with a stale epoch changes nothing and is answered STALE with the current
epoch. Every reply carries the current epoch and mutation revision.

Mode 37 PUT:   [37][epoch][request][entry]...
  [0][asset id:u32][version:u32][kind:u8][total:u32][offset:u32][len:u16][data]
      PUT_ASSET. kind 0 image ([w][h][RLE]), 1 font (96 relative uint32 glyph
      offsets + glyph images), 2 string (1..128 bytes of UTF-8). Chunks of one
      asset arrive in order (offset = bytes already stored); an asset is not
      resident until its last chunk has been validated. A new version of an
      id replaces the old one in place for every object that references it
      once its last chunk has been validated; until then the objects keep
      rendering the old version (revision 42).
  [1][object id:u32][version:u32][shape record]
      PUT_OBJECT. Record layouts are in shapes.h; IMAGE/TEXT/TEXT_CACHED
      reference assets by id (they must already be resident, or be uploaded
      earlier in the same message). Inline text and path commands become
      private assets owned by the object. A new version replaces the
      object, resets its animation and keeps its place on the active list.
      Same id + same version re-asserts the record (revision 48): the
      object's color, width, geometry and visibility return to what the
      record says and any running animation stops, so a phone that has lost
      track of what it tweened can redefine without a new version. Before
      revision 48 that PUT was ignored and the object kept its tweened
      state.
  Ids and versions are nonzero. The whole message is one transaction: any
  failure leaves the cache exactly as it was (staged descriptors and store
  bytes are reclaimed).

Mode 38 SHOW:  [38][epoch][request][flags:u8][bg:u8][puts:u8][put entry x puts]
               [count:u16][(id:u32, version:u32) x count][op]...
  Validates every reference against the resident (id, version) and, on
  success, replaces the active list with the references in paint order,
  freezes the objects that left it, applies the ops, renders and presents.
  flags bit 0 PRESENT  render and present (inside a mode-8 bundle: render into
                       the shadow the bundle presents)
        bit 1 KEEP     count must be 0; the active list is unchanged (ops only)
        bit 2 TAG      report settings field 129 = [request] once every
                       animation this SHOW started has ended
        bit 3 FREEZE   stop every running animation at its current value first
  ops address objects by id (0xffffffff = every active object for 2/3/4/6/7):
    [2][id][visible:u8]                                   VISIBLE
    [3][id][dx:i16][dy:i16]                               MOVE
    [4][id][dx:i16][dy:i16][frames:u8][curve x4]          GLIDE
    [5][id][mask:u16][frames:u8][curve x4][value:i16 per set bit]  TWEEN
      (`frames` x the frame period is the duration; since revision 41 the
      progress is elapsed time, like ROTATE, not a count of rendered ticks.
      Bit 0x400 sets the object's lens shift (revision 73, shapes.h). The
      right lens adds the shift to the x values listed, so a tween that
      changes the shift lists every x.)
    [6][id]  FREEZE      [7][id]  FINISH
    [9][id][angleQ8:i32][pivotX:i16][pivotY:i16][durationMs:u16][curve x4]  ROTATE
      (the right lens adds the object's shift to pivotX)
  A reference whose object is absent or at another version makes the SHOW
  fail as a whole: reply MISSING lists (some of) the ids and the displayed
  scene is unchanged. A SHOW or HIDE repeating the last applied request id
  is acknowledged APPLIED without applying anything again, so a retried
  SHOW never runs its motion twice.

Mode 39 HIDE:  [39][epoch][request][flags:u8][bg:u8]
  Freezes and empties the active list; the objects stay cached and become
  evictable. flags bit 0 PRESENT blanks the panel to bg; bit 2 TAG reports
  settled immediately.

Mode 40 STATE: [40][epoch][revision:u32][page:u16]
  epoch 0 asks for the current epoch. Replies UNCHANGED when the phone is at
  the current revision, DELTA with the journal entries after its revision
  when they fit one reply, otherwise SNAPSHOT page `page` of every resident
  object and asset. Queries do not touch recency. STATE needs no lease, but
  a lease whose deadline has passed loses the cache first (revision 55): the
  old epoch is then answered STALE, and epoch 0 RESET.

Mode 41 CONTROL: [41][epoch][request][sub]
  sub 0 [cap:u8]?  RESET: drop everything and adopt `epoch` as the new epoch
                   (0 = let the firmware pick one). Accepted at any epoch, so
                   a phone can give both lenses one session epoch at once.
                   The optional byte tells the transport how many bytes one
                   notification may carry on this link (a reply capacity the
                   firmware otherwise only learns from request packet sizes).
  sub 1 [n][ids]   DROP inactive objects (an active id refuses the message)
  sub 2 [ms]       animation frame period 10..250 ms (default 33)

Replies ride the SID-0xf0 transport as reply kind 5, before the ACK:
  [5][stream][ordinal:u16][lens][mode][request:u16][status][epoch:u16][revision:u32][extra]
  status 0 APPLIED   extra [evicted:u8]  objects and (since revision 54) assets
                                         evicted to make room
         1 STALE     epoch mismatch, nothing applied
         2 MISSING   extra [n][more][id x n]
         3 CAPACITY  extra [evicted:u8]  could not fit even after eviction
         4 REFUSED   extra [reason:u8]   CFW_CACHE_REFUSE_*
         5 UNCHANGED
         6 DELTA     extra [n][(kind, id, version) x n]   version 0 = gone
         7 SNAPSHOT  extra [total:u16][page:u16][n][(kind, id, version, last_use) x n]
         8 RESET     no cache exists yet; the header carries the epoch to use
  A malformed message is NACKed by the transport and gets no reply.

Eviction. The active list and its assets are pinned, as is everything a
transaction in progress references. An object descriptor takes the least
recently used unpinned object (lowest index on a tie). An asset descriptor
or store space takes unreferenced assets first, then only objects that hold
an asset, the last reference to one before a shared one (revision 55); the
objects' now-unreferenced assets follow. Assets of up to 1 KiB are placed
from the top of the store, larger ones from the bottom.
Recency advances only on accepted PUTs and SHOWs, in message order, never
on animation ticks, queries or a repeated request. The displayed scene is
never evicted to make a failed replacement fit: that is CAPACITY.

Immediate modes: 19 [asset id:u32][x:i16][y:i16][options] draws an image
asset into the shadow; 20 [font id:u32][x][y][options][len][string] draws a
string with a font asset; mode-36 IMAGE/TEXT records resolve the same way.

Threads: the receiving task owns the display gate while it mutates the cache
or renders; before the gate cfw_cache_prepare allocates into the block, and
cache_preparing keeps the display task from reaping it meanwhile. Queuing a
frame hands the gate to the display task, after which the block may be
freed, so a SHOW or HIDE reports settled and builds its reply first
(revision 56). Animation frames are paced by a CFW osTimer; the callback
tries the same gate without waiting (a busy gate skips the frame), advances
every active animation, plans the box that changed, queues only its rows and
lets display_copy_hook paint it right before the copy; a frame that changes
nothing is not queued.
Lease loss only flags the cache as lost and stops the timer (cfw_cache_lose,
any thread) and, like the callback before it holds the gate, never touches
the block. The memory is released under the gate by the next handler or
display refresh (cfw_cache_reap), except that a RESET under a live lease
empties it in place for the new epoch (revision 54).
```

## patches/scene.h

```text
---- Retained object cache (revision 38, modes 37-41) -----------------------

Every drawable the phone defines is a versioned OBJECT with a stable 32-bit
id; images, cached fonts and shared strings are versioned ASSETS. Objects
stay resident after the view that showed them is hidden, so reopening a
dashboard is one SHOW of (id, version) references instead of a resend, and
the least recently used unpinned objects are evicted when room is needed.
The displayed scene is an ordered list of active objects (paint order =
list order, independent of storage order); its dependency closure is pinned.

Storage: this descriptor block lives on the EvenHub heap (allocated lazily, released
by mode 11); variable data (asset bytes, inline strings, compiled path
edges) lives in the 256 KiB store on the EvenHub heap behind a 16-byte
granule bitmap allocator. Descriptors are reusable; a recycled index can
never satisfy a reference to its former occupant because references carry
(id, version) and are validated against the descriptor before use.

Wire formats, replies and the transaction/eviction rules are documented at
the top of scene.c.
```

## patches/settings_ext.c

```text
CFW firmware-version advertisement and Faceclaw wake-takeover lease.

Appends one extra protobuf field to the sid=0x09 device-settings READ response
(G2SettingPackage) right before it is framed and sent, so a connected app can
detect this custom firmware and tell which revision of it is installed without
any timeout-based probing. The field is:

  field 100, wire type 2 (length-delimited string):
    "GLASSLYCFW/<n>"

<n> is the Glassly firmware revision. It is bumped every time the firmware
contract changes (a new mode, field, event, or a behaviour change the phone
app depends on) and is NOT kept in sync with the Glassly phone app version.
The phone app requires a specific revision and offers to reflash whenever the
installed one is older. Earlier builds advertised "GLASSLYCFW/<n> <feature
tokens>" (and before that "EVENCFW/<n> <feature tokens>"); the tokens are
gone, so clients discover features by revision alone. Upstream Faceclaw
firmware uses the same scheme under the "Faceclaw/" prefix.

Tag 100 is far above the stock message's fields (1..19), so stock decoders and
the phone bridge skip it as an unknown field -- fully backward compatible.

HOOK: the 2.2.9.22 settings responder ends with
    r0=type(1) r1=sid(9) r2=buf r3=len ; bl FUN_0047d808   ; aa21 send
We retarget that one `bl` to settings_send_wrapper. The 4 send args are already
in r0..r3, so the wrapper appends to `buf` (a 256-byte static response buffer
at 0x20072080 that only uses ~40 B) and tail-calls the real sender with the
grown length. Only this call site is redirected, but we still guard on sid==9.
```

Before `send_fn`:

```text
The same sid remains subscribed while EvenHub is shut down, so field 101 is
also used for a private control message:

  field 101 bytes = ['F','C',version=1,op,nonceLo,nonceHi]
    op 1 ACQUIRE/RENEW  -- arm a volatile 90-second lease
    op 2 RELEASE        -- clear the lease; launch a pending dashboard now
    op 3 WAKE_CLAIM     -- phone saw our wake notify; extend fallback to 5s
    op 4 WAKE_READY     -- EvenHub frame is ready; cancel the fallback
    op 5 FB_ACQUIRE      -- arm/renew a separate 90-second direct-framebuffer lease
    op 6 FB_RELEASE      -- release that lease and restore stock compositor repaints
    op 7 WEAR_QUERY      -- emit the current stock wear state on sid 0x10

A deferred double tap is reported to the phone as field 102:

  field 102 bytes = ['F','C',version=1,event=1,nonceLo,nonceHi]

A deferred head-up (IMU head-tilt) wake has the same shape with event=5, so
the phone can answer it with a lighter display than a double tap gets. The
CLAIM/READY handshake is identical.

While the wake lease is held, the idle gestures the stock display thread
drops are reported through the same field with other event codes (see
faceclaw_idle_input_forward below); their last two bytes are the raw touch
source and 0 rather than a nonce:

  field 102 bytes = ['F','C',version=1,event=2|3|4,source,0]
    event 2 TAP, 3 LONG_PRESS, 4 LONG_PRESS_RELEASE; source 0/1 = temple
    touchpads, 4 = R1 ring (the display thread's raw source values).

Both are unknown fields to stock protobuf decoders and are therefore ignored
by the official app and unmodified firmware.
```

Before `IDLE_GESTURE_TAP`:

```text
Idle-input forwarding. With no app on screen, the display thread's touch
branch (FUN_0045eb44, message type 7, after the idle gate FUN_0046f136
returned 1) launches the dashboard on a double tap (subtype 1) or a head-up
(6), the Menu on tap-then-long (0x11), and frees every other record
unhandled. Faceclaw's Glanceboard wants three of the dropped ones -- single
tap (0), long press (3) and its release (0xe) -- so while Faceclaw holds the
wake lease they are reported as field-102 events. Nothing stock is deferred,
so unlike the double-tap wake there is no CLAIM/fallback handshake, and the
stock branch still runs (and frees the record) exactly as before.

2.3.0 removed the old mode check. headup_gate_impl (gesture_fwd.c) calls this helper
only when the stock idle gate returns 1, before the record is freed:
u16 raw source at +2 (0/1 = temple touchpads, 4 = ring), u32 gesture subtype
at +4 -- the same record the UI dispatcher reads (from +2) while an app is
running. The caller preserves the stock gate result and register state.
```

Before `faceclaw_display_start_with`:

```text
Replaces the two dashboard-start BLs in the idle policy: the double-tap site
(0x0045f4c6) through faceclaw_display_start and the head-up site (0x0045f586)
through faceclaw_display_start_headup, so the phone learns which gesture
woke it. A second double tap while a wake is pending is an emergency
stock-dashboard override; a head-up while one is pending is not (a head
lift right after the tap must not flash the stock dashboard), it just
leaves the pending wake alone. Any missing context/timer/lease takes the
exact stock path.
```

Before `__attribute__`:

```text
Entry trampoline for even_ai_display_ctrl. The first four stock bytes
(`push {r0-r6,lr}; mov r6,r0`) are replaced by a B.W here. Reproduce them,
suppress only START while a valid Faceclaw lease exists, and otherwise
resume the stock function at 0x004f79fe with every argument restored.
```

Before `SETTINGS_RESPONSE_CAPACITY`:

```text
Firmware revision string "GLASSLYCFW/<n>" (see the header comment). Revision
history, for reference when bumping:
  56 -> a RESET keeps a loss that lands between its lease check and its
        clear of the lost flag; a SHOW or HIDE reports settled and builds
        its reply before queuing the frame hands the display gate over; the
        frame timer skips a frame while the stock display gate does not
        exist yet (scene.c).
  55 -> a STATE notices a lapsed lease and answers STALE; lease loss no
        longer writes the cache block from other tasks; the frame timer
        tries the display gate without waiting; a rollback workspace that
        fills stops saving instead of answering CAPACITY; making room
        evicts only objects that hold assets; assets up to 1 KiB are placed
        from the top of the store; draws trust validated assets (scene.c,
        texture_cache.c).
  54 -> a re-sent chunk of a complete asset is a no-op instead of REFUSED,
        assets evicted to make room count in the evicted tally and move the
        revision, and a RESET right after a lost lease empties the lost
        cache in place instead of answering CAPACITY (scene.c).
  53 -> rotating and rotated shapes and paths are bounded, so they redraw
        their box instead of the whole canvas (scene.c); a timer stops a
        compass whose right lens lost its phone link for 15-30 s; mode 7
        subs 3/4 turn worker/present timing on and off, and
        the cycle counter is left as found while nobody wants timings.
  52 -> an animation tick refreshes only the rows of the box it redraws and
        a render that changes nothing refreshes nothing (scene.c); the
        cache prepare no longer frees a lost cache outside the display gate,
        a staged chunk's asset cannot be evicted by its own transaction, a
        frozen or finished animation is redrawn, a re-asserted inline string
        keeps its length, full turns keep a bounded box. Mode 11 ends the
        volume gate lease; a closed gate counts as capture for the stale
        mic check; a lapsed mic lease re-acquires the codec on the next arm.
  51 -> a scene render clears and redraws only the box of the objects that
        changed, arrived or left (scene.c); a tick or a one-object update
        no longer costs a whole-canvas redraw.
  50 -> continuation chunks of an upload need no rollback space (only
        bytes below an asset's committed fill are saved), and a message
        applies without rollback when the workspace cannot be allocated.
  49 -> rejected cache PUT/SHOW transactions restore evicted entries,
        the mutation journal and overwritten partial-upload bytes.
  48 -> a PUT_OBJECT whose id and version are already resident re-asserts
        the record at commit (scene.c): color, width, geometry and
        visibility return to the definition and any tween or rotation
        stops. Revisions 38-47 ignored it, so a phone that re-PUT an
        object after losing its mirror left the object at whatever ink a
        fade had tweened it to (dim or black notification rows).
  47 -> head-tilt forwarding from the foreground UI dispatcher
        (gesture_fwd.c): with an app on screen the IMU records never reach
        the display thread's idle policy that revisions 38-43 hooked, so
        the dispatcher's mode-lookup hook sends sys event 12 (head up,
        sub-event 6) and 15 (head down, sub-event 7) under the stock head-up
        switch, the framebuffer lease and EvenHub foreground. Revisions
        44-46 were the diagnostic and first working builds of this; their
        field-107 counters are gone again (24 bytes, bytes 9-14 reserved).
  42 -> object cache fixes (scene.c): a new asset version replaces the old
        one only once its last chunk is validated, found by id at commit
        rather than by an index that eviction could have reused (a PATH
        object could end up drawing an image as edges and overrun the vector
        workspace); kind-5 replies go in a per-stream buffer
        (message_transport.c); ANCS field-125 lengths >= 128 are two-byte
        varints (ancs_relay.c); the mic relay refuses an out-of-range frame
        size from the peer.
  41 -> stereo animation sync. The SID-0xf0 transport accepts a record whose
        lens bits are a subset of its stream's (message_transport.c), so a
        frame's left and right SHOWs arrive as the records of one stream and
        both lenses start their animations on the same packet. GLIDE/TWEEN
        progress is elapsed time (scene.c), like ROTATE, so a skipped tick
        no longer leaves one lens a frame behind the other.
  40 -> microphone volume gate (fields 132/133, volume_gate.c): the temples
        drop captured PCM below a phone-chosen RMS floor.
  39 -> experimental BLE keyboard bridge (fields 130/131): one explicitly
        enabled right-lens HOGP connection alongside the ring.
  38 -> retained object cache (scene.c): modes 37-41 replace the slot scene
        (37/38) and the raw texture writes (18). Objects and assets carry
        32-bit ids and versions, survive their view being hidden, and are
        evicted least-recently-used; the 256 KiB store is fully addressable
        through the firmware's allocator. Cache replies ride the SID-0xf0
        transport as reply kind 5. Modes 19/20 and mode-36 IMAGE/TEXT records
        reference assets by id. Lease loss defers the release to the display
        gate instead of freeing from the settings thread.
  37 -> rebased onto stock G2 2.3.0.24 (upstream jimrandomh/g2flash main, which
        also brings ring touch-down forwarding as SysEvent 14). Every stock
        address was re-derived for 2.3.0.24; the fork keeps its own ANCS relay
        (fields 125/126) instead of upstream's raw-GATT relay.
  36 -> revision 35's display-task hand-off is gone: the stock display task
        has a 2 KiB stack and the scene dispatcher alone needs more, so every
        mode-37/38 message hung the lens. Shadow messages run on the receiving
        task again (16 KiB), with revision 29's display-gate discipline; the
        shape text buffers moved off the stack for the display task's animation
        renders. Settings field 107 carries the failure diagnostics.
  35 -> shadow messages execute on the display task again (the transport
        ran them on the BLE/bridge task; built-in font text goes through
        stock LVGL, which crashed the lens under fast text updates). The
        receiving task parks the record, wakes the display task and waits
        on the display gate; control messages still run inline.
  34 -> upstream's memory layout again (shadow and transport buffers on
        heap 13, 256 KiB texture cache on the EvenHub heap): the retained
        scene now renders into the owned shadow instead of a second 150 KiB
        frame on heap 13, which is what starved LVGL in 31/32. Overlay line 4
        reports NACK reasons, handler failures and failed mallocs.
  33 -> heap budget restored to revision 29's shape: the owned shadow, the
        64 KiB texture cache and the transport's transient decode buffer
        live on the EvenHub heap (where the image container's buffers were);
        heap 13 (LVGL's) keeps only the scene frame, transport record buffer,
        inflater and mic relay. Revisions 31/32 put the shadow and transport
        buffers on heap 13 and starved LVGL on hardware.
  32 -> texture cache on heap 13 at 64 KiB (uint32 wire modes kept).
  31 -> the stock EvenHub image path is no longer patched (snapshot FIFO,
        deferred consumer, immediate ACK and the 576x288 lift are gone, as
        upstream Faceclaw/8): custom commands arrive ONLY over the SID-0xf0
        transport, modes 3/6 carry plain RLE, and the uint16 texture modes
        12/13/14 are retired in favour of 18/19/20. Shape records draw cached
        text with a mode-20 (uint32 table) font.
  30 -> merged jimrandomh/g2flash main (Faceclaw/4..14, 2026-09-18): private
        SID-0xf0 message transport (length-prefixed streams across packet
        boundaries, transport-level zlib with a persistent inflater per
        ingress lens, decoded CRC-16, per-lens selection with bridge
        forwarding, ACK/NACK with a three-entry ACK history), custom modes
        dispatched from that transport with no EvenHub container, a
        256 KiB texture cache with uint32-offset modes 18/19/20 (the uint16
        modes 12/13/14 stay accepted), magnetic-calibration accuracy kept
        across IMU reconfiguration under the framebuffer lease, free/max
        heap statistics in the debug overlay, and an owned 640x480 shadow
        instead of the container's display buffer. Unlike upstream, the
        stock EvenHub image path (snapshot FIFO, deferred consumer,
        immediate ACK, 576x288 lift) is KEPT so existing phone apps still
        work; both ingress paths feed one dispatcher under one mutex.
  29 -> dirty-rect list folds overflow into a bounding box instead of
        dropping it, so multi-line text updates refresh every line under
        the revision-28 dirty-row panel refresh.
  28 -> merged jimrandomh/g2flash PR #4 (kalanihelekunihi 2.2.10-CFW): stock
        base 2.2.10.10, four-microphone relay, dirty-row partial panel
        refresh, session-persistent inflate stream, LE Data Length request,
        idle-input forwarding (field-102 events 2/3/4) and head-up wake
        event 5 (faceclaw_display_start_headup). The fast BLE profile stays a
        field-127 toggle (this fork's hooks) rather than forced on.
  27 -> panel ownership: raster modes stop/freeze the scene and refresh the
        shadow from the scene frame; mode-37 op 10 TAG + settled report in
        field 129; modes 37/38 accepted inside mode-8 bundles.
  26 -> BLE link speed control: field 127 selects stock (default) or the
        7.5 ms fast profile at runtime, field 128 reports it on every
        settings read. The fast profile is no longer forced on.
  25 -> first revision using the bare numeric scheme. Same feature set as the
        last token-based advertisement, "GLASSLYCFW/24 img640 imgz rle
        wakelease directfb fbguard wearnotify cleanup11 texcache12 teximg13
        texstr14 font15 micctl taplong11 shapes36 scene37 anim38", plus the
        upstream fast BLE profile (LE 2M, 7.5 ms interval, no slow mode).
        Ring battery (field 106, mode 17) and ALS (field 105, mode 16) come
        from upstream; the ring report follows a settings read as a separate
        notification.
  24 -> local graphics moved to modes 36-38 and ANCS to fields 125/126.
  19-23 -> inline text, ANCS relay, compiled paths and rotation.

The string is a normal rodata literal now that build.py emits/relocates .rodata
(earlier this had to be spelled out byte-by-byte to avoid a rodata section).
```

## patches/shapes.c

```text
---- Software vector rasterizer for the packed-4bpp shadow ------------------

Everything here is integer math (no floats, no 64-bit division) and writes
through two clipped primitives: a single pixel and a horizontal span. Solid
spans fill whole bytes (two pixels) at a time. Circles, rings and rounded
corners are scan-converted exactly per row from an integer square root; every
polygonal shape (triangles, quads, wide lines, pie sectors) goes through one
even-odd scanline filler working in 1/16 px units (Q4), sampled at pixel
centers, so shared edges never gap or double-cover. Curves and arcs are
flattened to short line segments. Hairlines (width <= 1) use Bresenham.

Coordinates are clamped to +-1024 px before any Q4 math so intermediate
products stay within 32 bits; anything that far outside the 640x480 panel is
invisible anyway.
```

## patches/shapes.h

```text
---- Shape records (mode 36 and the object cache) --------------------------

Geometric records are 20 bytes: [type:u8][flags:u8][color:u8][width:u8][p0..p7:int16 LE].
Geometry parameters are signed pixel coordinates in the 640x480 panel space
(negative and oversized values are clipped). Types and their parameters:

  1  LINE          x1 y1 x2 y2                      width = stroke (1 = hairline)
  2  RECT          x y w h r                        stroked rounded rect, r = corner radius
  3  RECT_FILL     x y w h r
  4  CIRCLE        cx cy r                          stroked ring
  5  CIRCLE_FILL   cx cy r
  6  TRI           x1 y1 x2 y2 x3 y3                stroked
  7  TRI_FILL      x1 y1 x2 y2 x3 y3
  8  QUAD          x1 y1 x2 y2 x3 y3 x4 y4          stroked
  9  QUAD_FILL     x1 y1 x2 y2 x3 y3 x4 y4
 10  BEZIER2       x0 y0 cx cy x1 y1                quadratic, stroked
 11  BEZIER3       x0 y0 c0x c0y c1x c1y x1 y1      cubic, stroked
 12  ARC           cx cy r a0 a1                    stroked arc, degrees, 0 = +x, clockwise
 13  PIE           cx cy r a0 a1                    filled sector

Asset-bearing records (revision 38) reference versioned assets of the object
cache by 32-bit id; there are no raw storage offsets on the wire:

 14  IMAGE         [14][flags][options][0][x:i16][y:i16][image asset:u32]           12 bytes
 15  TEXT          [15][flags][options][0][x:i16][y:i16][string asset:u32]          12 bytes
                   string drawn with the built-in 20 px font
 16  TEXT_CACHED   [16][flags][options][0][x:i16][y:i16][string asset:u32][font asset:u32]
                   16 bytes; the string drawn with a cached font asset
 17  TEXT_INLINE   [17][flags][options][0][x:i16][y:i16][w:i16][h:i16][len:u8][bytes]
                   built-in font, string carried in the record; w/h > 0 clip to the
                   box. 13 header bytes + len (1..128).
 18  PATH          [18][flags][color][rule][x:i16][y:i16][scale:u16][len:u16][commands]
                   compiled filled contour (VECTOR_PROTOCOL.md); object cache only.

`color` is the 4-bit gray for geometry. For IMAGE/TEXT types it is the
options byte (low nibble top color, bit 4 transparent source color 0, bit 5
inverse ramp). `flags` bit 0 = visible (retained objects only); bits 1-7 are
the lens shift (revision 73), a signed 7-bit pixel count the right lens adds
to every x coordinate of the record and the left lens ignores.
Circles are centered on pixel (cx,cy) and cover an odd 2r+1 px diameter (r = 1
is a 3x3 dot); polygons, wide lines and curves are sampled at pixel centers.
```

## patches/texture_cache.c

```text
Cached image format:

  [width:u8][height:u8][4bpp RLE tokens...]

RLE uses the same tokens as modes 3/6, but covers exactly width*height
pixels (there is no packed-row pad nibble). Since an image has no encoded
byte length, a valid stream ends at the first token that completes that
pixel count. The scanner never reads past the region it was given.

Revision 38: nothing here knows about the asset store. The object cache
(scene.c) resolves a versioned asset id to a (base, size) region and these
helpers draw inside that region only. Revision 55: an asset's bytes are
validated once, when its upload completes (cfw_asset_content_valid), and
stay unchanged while it is resident, so the draws take a complete cached
asset as valid and check only what a message still chooses: the characters
and which glyphs they use.
```

## patches/volume_gate.c

```text
Microphone volume gate (revision 40): stop streaming audio while the glasses
hear nothing louder than a phone-chosen floor, so the LC3 encoder and the
radio idle through silence. See volume_gate_core.h for the state machine.

HOOK. thread.audio hands every captured PCM chunk to the stock dispatcher
SVC_PcmAppProcessData(source, pcm, bytes) (2.3.0.24: 0x00599780) from two
`bl` sites: 0x5596fe (source 0, codec DMIC/I2S) and 0x55973a (source 1,
Ambiq PDM). Both are retargeted at mic_gate_process below, which measures
the chunk, runs the gate and tail-calls the stock dispatcher only while the
gate is open. Everything downstream (the production callbacks, the stock
mono LC3 path, this fork's four-microphone array tap) sits behind the
dispatcher, so one gate covers every stream the temple can send. Nothing
else in the capture path is touched; a closed gate simply means the chunk
is never dispatched.

CONTRACT (sid-0x09 settings hooks, no further patch sites):
  field 132 (RX)  ['V','G', ver=1, op, <payload>]
    op 1 CONFIGURE [enabled, thrLo, thrHi, holdLo, holdHi, openLo, openHi]
         thr   LE16 linear RMS amplitude the chunk must reach (0..32767)
         hold  LE16 ms of quiet before the gate closes
         open  LE16 ms the gate stays open at least once it opens
         Also renews the lease (below).
    op 2 QUERY     push the status now
  field 133 (TX)  status, appended to every settings READ reply and pushed
                  as a notify on CONFIGURE/QUERY:
    ['V','G',1, enabled, open, thrLo,thrHi, holdLo,holdHi, openLo,openHi,
     rmsLo,rmsHi, peakLo,peakHi, passed u32, dropped u32, side]
    `rms` is the last chunk, `peak` the loudest chunk since the previous
    status (cleared on read), `passed`/`dropped` count chunks while enabled.
    `side`: 1 = right temple, 2 = left temple.

AUDIO-PATH RECORDS. The stock pb notify path drops settings notifications
on the LEFT temple, and the phone's mic watchdog restarts a mic that goes
quiet for 5 s, so gate state travels on the streaming-notify (audio
characteristic) path from both temples, where the phone already listens:
    ['V','G',1, event, side, open, rmsLo, rmsHi, tick u32]   (12 bytes)
      event 1 OPENED, 2 CLOSED, 3 HEARTBEAT (every 2 s while closed)
    ['V','G',1, 4, <status body from byte 3 on>]             (25 bytes)
      the CONFIGURE/QUERY status mirror
Stock LC3 chunks are 200+ bytes, so the lengths alone keep these apart.

LEASE (fail-open, the house paradigm). The gate only drops audio while the
phone keeps configuring it: CONFIGURE pushes the deadline VG_LEASE_MS out,
and once it lapses chunks pass untouched (status still shows enabled=1 with
open=1 and the phone's next CONFIGURE re-arms it). An app that never sends
field 132 -- the stock Even app on a CFW temple -- therefore never loses
audio to a gate a previous app left behind.
```

## patches/volume_gate_core.h

```text
Microphone volume gate (revision 40). Pure state machine shared by the
firmware (volume_gate.c) and the host test (host/volume_gate_host_test.c).

Every PCM chunk the audio thread hands the stock dispatcher passes through
vg_process first. While the gate is OPEN the chunk is encoded and sent as
stock does; while it is CLOSED the chunk is dropped before any encode, so
neither the LC3 encoder nor the radio runs for silence. The gate is
level-driven: a chunk whose RMS reaches `threshold` is loud. A loud chunk
opens the gate (for at least `min_open_ms`); the gate closes once no loud
chunk has been seen for `hold_ms` AND the minimum open time has elapsed.

A session restart (first chunk, or a gap of VG_SESSION_GAP_MS between
chunks) opens the gate unconditionally so the start of a capture is heard
and the codec driver's "audio check" (which reboots a codec whose frames
are not consumed in its first 2 s) is never tripped by the gate.

The phone's mic watchdog restarts a mic that sends nothing for 5 s, so a
closed gate reports itself: VG_EVENT_CLOSED on the transition and
VG_EVENT_HEARTBEAT every VG_HEARTBEAT_MS while closed. The caller emits
those on the audio path (see volume_gate.c).

Integer only: no division by a 64-bit value, no sqrt libcall.
```

## patches/zlib_glue.c

Before `cacheflush_fn`:

```text
Image/control handlers for the G2 CFW. DEFLATE is handled by the transport.

Entered only through private SID-0xf0 messages (message_transport.c): the
transport has reconstructed, inflated and CRC-checked the record before
cfw_message_received() runs the dispatcher on the BLE-RX or bridge task. The
stock EvenHub image path is unmodified (revision 31 dropped the legacy hooks).
Dispatch on the first byte of the reconstructed message:
  3           -> [3][l/4][t/2][w/4][h/2][fid16][rle]  bounding-box delta: composite a
                             tight-4bpp rectangle onto the persistent 640x480
                             shadow, then queue a direct physical-framebuffer
                             refresh. Box origin/size is quantized (left/width *4,
                             top/height *2). Needs a prior mode-6 keyframe.
  5           -> [5][...]    play a UI sound on the arm buzzer (no display change).
                             The G2 "speaker" is a PWM piezo buzzer — it can only
                             emit square-wave tones, not PCM/WAV — so this drives
                             the firmware's own buzzer driver instead of streaming
                             samples. Sub-dispatch on src[1]:
                               0 [0][type]            -> DRV_BuzzerPlayAfterQueue:
                                    play preset voice `type` (0..8) from the flash
                                    preset table (single beep / alarm / ringtone).
                               1 [1][note][oct][beat] -> DRV_BuzzerPlayNote: one
                                    tone. note 1..7, oct 0..3 (freq from the 28-
                                    entry note table), beat = duration in ~62ms
                                    units. Good for click/beep on tap/notification.
                               2 [2]                  -> stop/silence the buzzer.
                               3 [3][freqLo][freqHi][duty][msLo][msHi] -> raw tone:
                                    program the PWM to an ARBITRARY frequency
                                    (1..20000 Hz, 16-bit LE) at `duty` percent
                                    (0..100) for `ms` milliseconds (16-bit LE).
                                    Bypasses the 7-note x 4-octave lookup table
                                    entirely (that table is just a convenience);
                                    the hardware timer takes any Hz. Auto-stops
                                    by arming the buzzer's own osTimer with a
                                    null note list so the driver's timer callback
                                    shuts the PWM off after `ms`. Enables fine /
                                    microtonal pitch, chirps and pitch sweeps
                                    (send a run of these), and sub-62ms durations.
                             The preset/note/stop entries are self-contained fw
                             entries that queue into the buzzer's osTimer; the
                             raw-tone entry drives the low-level PWM start and
                             arms that same osTimer for auto-stop. None spin or
                             block here. Returns 0 (success).
  6           -> [6][rle]  headerless 4bpp full frame: RLE-decode the
                             tightly packed 640x480 pixels into the persistent CFW
                             shadow (seeding it for mode-3 deltas), then queue a
                             direct physical-framebuffer refresh.
  7           -> [7][sub]    diagnostic control (no display change): 0 clears the
                             overlay flags, 1 hides the overlay, 2 shows it.
  8           -> [8][count][len16][submsg]...  multi-segment: apply each sub-message
                             to the shadow with the panel push DEFERRED, then present
                             once — an atomic multi-op update (e.g. scroll = rect-copy
                             + delta). Bounded by the private message length; no
                             nesting. Intended for shadow ops (modes 3/6/9).
  9           -> [9][srcrect][dstrect]  rect-copy inside the 4bpp shadow (full uint16
                             L/T/W/H each; same size; may overlap), then present.
                             Pairs with a delta (usually via mode 8) to scroll.
  10          -> [10][enabled] compass control (no display change): invokes the
                             firmware's own compass start/stop routines on the
                             right arm. enabled=2 adds [interval16][min-change16],
                             both little-endian; interval is clamped to 50..2000 ms
                             before configuring the stock compass event filter.
                             Navigation heading notifications carry the result plus
                             optional sample diagnostics (see compass.c).
  11          -> [11] cleanup the custom-app session before disconnect: release
                             leases/direct-framebuffer ownership, stop and delete
                             CFW timers, stop custom buzzer/compass activity, release
                             owned framebuffer shadow, and restore stock behavior. The
                             singleton CFW context and sticky allocation flag remain.
  12/13/14    -> retired (rejected).
  15          -> [15][x16][y16][options8][strlen8][UTF-8 string] draw with the
                             stock background 20 px font chain and its default
                             pair kerning. Bytes 1..31 adjust x by -10..20 as in
                             mode 20; options and clipping also match mode 20.
  16          -> [16][op]... ambient light sensor (no display change; master lens
                             only, see als_sensor.c). op 0 = QUERY one report; op 1
                             [flags][interval16][min-delta16][heartbeat16] = PASSIVE
                             START: the CFW polls the OPT3001 itself and the stock
                             auto-brightness adjuster never steps the panel; op 2 =
                             PASSIVE STOP. Reports arrive as sid-0x09 field 105.
  17          -> [17][0] query cached R1 battery (no display change).
                             Master replies on sid-0x09 field 106; see ring_battery.c.
  18          -> retired (rejected): raw texture writes are gone; assets are uploaded
                             through the object cache (mode 37 PUT_ASSET).
  19          -> [19][asset id32][x16][y16][options8] draw an image asset:
                             [width8][height8][4bpp RLE], decoded directly into
                             the full-panel shadow with clipping.
  20          -> [20][font asset id32][x16][y16][options8][strlen8][string]
                             draw cached glyphs. Options contains a low-nibble
                             top color plus transparency (bit 4) and inverse (bit 5).
                             The font asset is a 96-entry uint32 table of glyph image
                             offsets (relative to the asset) for characters 32..127.
                             Bytes 1..31 adjust x by -10..20; each glyph advances x by
                             its image width.
  36          -> [36][count8][shape record x count] draw vector shapes straight into
                             the shadow (shapes.h). Composable inside mode 8.
  37..41      -> retained object cache (scene.c): 37 PUT objects/assets, 38 SHOW an
                             ordered list of (id, version) references with animation
                             ops, 39 HIDE, 40 STATE query, 41 CONTROL (reset, drop,
                             frame period). Each answers with a transport reply
                             (kind 5) before its ACK; the formats are at the top of
                             scene.c.
  anything else / too short  -> reject the custom message (NACK).

The HIGH BIT of the mode byte is a "lenses differ" flag; most modes ignore it. For
mode 3 it carries two boxes (left then right, same size) sharing one RLE payload —
a stereo shift without duplicating pixels; each lens draws at its own box. For mode 9
it carries two rect-sets (left then right); each lens uses its own.

Custom modes 3/6/8/9/15/19/20/36 use a lazily allocated 153600-byte CFW
framebuffer shadow (image_buffers.c), independent of EvenHub containers; a
running scene (38) is frozen and hidden before a raster mode composes onto
the shadow (panel ownership, revision 27).

RLE (modes 3 and 6 only): message bodies contain run-length encoded pixels.
Transport DEFLATE wraps the entire message (including mode and image headers).
RLE runs over the pixel NIBBLES of tightly packed rows in wire order (high nibble
first), including each odd-width row's padding nibble. One token is:

  [cnt4|color4]                       cnt 1..15   (1 byte)
  [0|color4][cnt8]                    cnt 1..255  (2 bytes)
  [0|color4][0][cntLo][cntHi]         cnt 1..65535, little-endian (4 bytes)

The low nibble is always the 4bpp color; the high nibble is the repeat count, and 0
escapes to the wider forms. 65535 is the longest single run — an encoder splits
anything longer into consecutive tokens. A run may cross row boundaries. Tokens
are decoded directly from the validated message without image scratch allocation,
and same-color pixel pairs are written as
whole bytes (color*0x11) rather than nibble at a time. A stream that decodes to
anything other than exactly rows*rowbytes*2 nibbles is rejected and the previous
frame is left on screen.

Every invocation (any mode) first kicks the EvenHub keepalive: stock firmware
resets the ticks-since-heartbeat counter only on the sid-0x0c heartbeat msg, so
a client streaming image updates to maximize throughput would otherwise trip the
"Connection lost" teardown. See FW_KEEPALIVE_RESET in image_worker_locked.

Shadow modes serialize with the stock display semaphore (taken directly so a
timeout is known, never inferred); display_copy_hook copies only the dirty rows
of the packed shadow into the physical framebuffer before the panel refresh.

Self-contained: no external symbols, no writable globals. Firmware entry points
are called by absolute constant address (movw/movt + blx, no relocation).
Addresses of OUR OWN functions (the z_stream zalloc/zfree pair, the seq_tick
osTimer callback) are taken with plain `&fn`: under -fropi clang materializes an
intra-CU function address PC-relatively (movw/movt of a resolved constant +
`add rX, pc`, Thumb bit included) with no relocation at all, so it needs no load
address at build time and stays correct wherever the blob is placed.
```

Before `FW_DISPLAY_WAIT`:

```text
FUN_004f3d76: EvenHub keepalive
counter = 0. This is the exact leaf the stock
sid-0x0c heartbeat handler in the EvenHub UI
event handler calls; it takes no args and reads
the counter pointer from its own literal pool.
```

Before `sem_take_fn`:

```text
2.2.10.69: the stock display gate. FUN_00479482 is xSemaphoreTake(*0x20077a34, 1000 ticks)
plus a log on timeout, but it returns its saved r7 (pop {r0,pc}), so the caller cannot tell a
take from a timeout. Take the same semaphore through the same FreeRTOS entry (xQueueSemaphoreTake,
identical bytes in 2.2.9.22 and 2.2.10.10) and branch on pdTRUE/pdFALSE.
```

Before `FW_KEEPALIVE_RESET`:

```text
An inbound image message proves the phone is still connected, so kick the
EvenHub keepalive back to life exactly as the stock heartbeat handler does.
Stock firmware resets the ticks-since-last-heartbeat counter (@0x20077364)
ONLY on the sid-0x0c heartbeat message; the periodic evenhub_ui_event_handler
periodic EvenHub event handler increments it every tick and, once it passes 899,
fires the display auto-reflash heartbeat-timeout path, which closes the
"Connection lost" context teardown. A client streaming image updates to
maximize throughput would otherwise have to interleave heartbeats to avoid
that teardown; resetting here lets a steady image stream keep the context
alive on its own. The private transport still keeps the existing layout
alive while it is present; the reset helper only updates the global counter.
```

Before `if`:

```text
Compass control (no display change):
  [10][0] stops
  [10][1] starts with the stock 1000 ms / 5 degree configuration
  [10][2][interval16][min-change16] starts, then applies the supplied
      little-endian configuration through the stock sensor-hub API.
      interval is clamped to 50..2000 ms; min-change is passed through.
From revision 53 a timer stops the compass about 15-30 s after the
right lens loses its phone link, if nothing stopped it before.
The stock compass implementation owns the sensor setup, calibration,
sampling, and heading computation. Heading events normally reach the
sid-0x08 notifier only through Navigation's UI handler; mode 10 also
enables compass_report_event(), which forwards the sensor-hub report
with sample diagnostics without needing Navigation in foreground.
This deferred image handler runs on both lenses, but the stock firmware
logs that the left arm cannot open the IMU, so invoke it only on right.
```

```text
Bounding-box delta, composited onto a PERSISTENT 4bpp shadow of the last
frame kept in the CFW-owned allocation (see cfw_shadow_buffer),
then the packed shadow is queued for a direct framebuffer refresh.

Messages arrive in stream order and the parser owns their input until
this handler returns.

  [3][left/4][top/2][width/4][height/2][fid_lo][fid_hi][rle(box pixels)]
left/width are *4 (=> multiples of 4 => even) so left>>1 and bw>>1 are whole
byte offsets: each box row lands in the 4bpp shadow as a plain byte run, no
nibble shifting. fid is a uint16 per-frame counter (diagnostics). Rejected
(old frame kept) if the box isn't wholly in bounds. The sender must have sent
a mode-6 keyframe before/among deltas.

lenses-differ variant: [3|80][Lbox 4][Rbox 4][fid 2][shared RLE]. Both boxes
must be the same size; each lens draws the SAME decompressed pixels at its own
box — a stereo shift (e.g. a raised dialog) with the pixel data sent once.
```

## Retired stock apps

Findings behind revision 78 (`patches/offline.c`, `patches/patch_compress.py`), for stock 2.3.0.24.

### App table

`init_ui_modules` (0x4440fe) takes the rows at 0x6c60f8..0x6c63d8 and copies them to RAM 0x20067f90. A row is
`{app id, data handler, UI handler, page descriptor}`. `find_ui_DataHandler_by_id` (0x44407c) and
`call_ui_event_callback_by_id` (0x443e9a) skip a row whose handler is 0. Every phone message for the service of the
same number goes to the data handler.

The UI handler is `int handler(event, data, len, root)` on the UI task: 2 opens, 3 delivers a refresh message, 4 is a
tick about every 16 ms, 5 closes. On open it stores its LVGL object at descriptor +4. The page callback at descriptor
+0x18 is read after that, when the page is registered: `int callback(page, target, code, param)`, with 0x42 covered by
another page, 0x43 uncovered, 0x48 double tap, 0x49 head down.

`RequestDisplayReflash` (0x46a6f6) and `RequestDisplayStop` (0x46a77a) take `(app, data, len, 0)` and run on both
lenses when the master, the right lens, calls them. Every start of an app ends in `RequestDisplayStartUp` (0x46a672).

| App | Id |
| --- | --- |
| dashboard, dashboard layouts | 1, 0x1f |
| translate, teleprompter, navigation | 5, 6, 8 |
| Conversate, quick list, health, terminal | 0x0b, 0x0c, 0x0e, 0x30 |

`system_monitor_common_data_handler` (0x5a2080) still calls `dashboard_data_reset`, which clears the quick list, stock
and news buffers. Those buffers are therefore not reused.

### Memory

Only navigation's functions hold literals for these regions. They read as zero after boot, and nothing in RAM or in
initialized data points into them.

| Region | Stock owner | Use from revision 78 |
| --- | --- | --- |
| 0x2029f99c..0x202cd2fc | navigation map buffers | EvenHub heap, 0x2d800 bytes |
| 0x202de2fc..0x202fb7d8 | navigation map buffers | saved frame, rows 0 to 374 |
| 0x20304720..0x20312904 | rotated map images | saved frame, rows 375 to 479 |
| 0x2020219c..0x2027299c | EvenHub heap | asset store, 400 KiB at 0x202021a0, then the cache block at 0x202661a0 |

A literal alone does not prove an owner: 0x20094a7d looks like a Conversate buffer and lies inside the panel
framebuffer at 0x20094400.

`heap_memory_configure` (0x48d8c8) sets the memory protection regions. The heap at 0x2013519c..0x2020219b, the LVGL
buffer at 0x20080000..0x200943ff and the panel framebuffer at 0x20094400..0x200b9c06 are not cached. Everything in the
table above has the default attributes, before and after.

Navigation's UI code at 0x56322c..0x56dbec has no caller or branch from outside, except app 8's own UI handler
(0x5a4232, call at 0x5a42c2). The literal pool at 0x5637ec..0x563843 inside it is not navigation's alone: the sensor
functions at 0x562f2c..0x5631f8, compass start (0x56311a) and stop (0x5631a2) among them, read it. Its page action tables
in RAM (0x20003ae0..0x20003cb8) are reached only through app 8's descriptor.

### Other addresses

- 0x20078504 bits 2 and 3: phone link of this lens and of the other one. Bits 4 and 5 are the same for the ring.
- 0x20076668: clock mode, 1 is 12-hour. 0x487f5a saves the unit settings and sends them to the other lens.
- 0x20000744 + 0x2000074c and 0x20000748 + 0x200777f4: x and y of stock's 576x288 window, clamped to 64 and 192.
- The JBD4010 driver ignores the refresh rectangle and always sends the whole panel.
- `ID_EVEN_AI_BLUETOOTH_DISCONNECTED` (0x78999c) is the short text in all nine languages.
  `ID_GENERAL_BLUETOOTH_DISCONNECT` is a two-line sentence.
