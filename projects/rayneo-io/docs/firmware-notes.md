# RayNeo iO firmware notes

What the source comments recorded about the stock firmware, its addresses and the wire formats, as of
2026-12-24. Comments are banned in this repository, so add new findings here. Code that has changed since
is right where it and these notes differ.

## patches/ancs.c

```text
ANCS relay: forward the iOS notifications the stock firmware already reads
over the Apple Notification Center Service to the phone, as business-0xF0
records. The RayNeo iO counterpart of the G2 Glassly CFW ancs_relay.c.

WHY. iOS never lets a third-party app read other apps' notifications, but it
hands them to a paired BLE accessory over ANCS, and the stock firmware's
ANCSAdapter subscribes, fetches every attribute and serialises each
notification as JSON (NotificationConverter::ancsRawNotificationToJson:
notificationUID, appId, appName, title, subtitle, content, location,
carrier, timestamp, eventId, eventFlags, categoryID, categoryCount). That
JSON only travels in-glasses, through the message processor to
NotificationService (on-glass popup, whitelist). This taps it on the way.

STOCK SEAM (1.0.8.13). NotificationMessageHandler::handleMessage calls
handleAncsNotificationReceived(this, msg) once, at 0x10807af4; `msg` is a
TIONativeMessage whose data/bytes are the JSON text. build.py retargets
that one `bl` to cfw_ancs_hook, which queues the JSON and tail-calls the
stock handler, so stock behaviour is unchanged.

THREADING. handleMessage runs from message_processor_handle, the LVGL
timer: the same thread as the CFW page tick that drains the uplink, so the
queue needs no locking. Records go out >= 100 ms apart like every reply.

CONTRACT (glasses -> phone, business 0xF0):
  ANCS [0x17][seq u8][total u16 LE][offset u16 LE][chunk]
The JSON of one notification, split into <= 185-byte chunks that share a
seq; the phone concatenates by (seq, offset) and parses the JSON once
offset + chunk == total. A notification that does not fit the free uplink
slots is dropped whole (ancs_drops in the context). Nothing is relayed
before the phone has sent QUERY on this connection; there is no enable/
lease: the phone decides what to show, and the stock on-glass popup is
untouched. eventId 2 is a removal, eventFlags bit 2 a pre-existing
notification replayed at subscription time.
```

## patches/anim.c

```text
Animation engine for the object cache: the SHOW ops of the G2 Glassly CFW
(scene.c) on the RayNeo page. Objects carry a from/to geometry, color and
stroke width, a frame count and a cubic-bezier easing; an LVGL timer
(CFW_ANIM_PERIOD_MS) advances every active object one frame, re-renders the
canvas and, once nothing moves, reports SETTLED for a tagged SHOW.

Ops (after the refs of a SHOW; id 0xffffffff = every active object for
VISIBLE/MOVE/GLIDE/FREEZE/FINISH):
  [2][id][visible u8]                                   VISIBLE
  [3][id][dx i16][dy i16]                               MOVE   (jump)
  [4][id][dx i16][dy i16][frames u8][curve x4]          GLIDE  (eased move)
  [5][id][mask u16][frames u8][curve x4][i16 per bit]   TWEEN  (bits 0-7 = p0..p7,
                                                        0x100 color, 0x200 width)
  [6][id]  FREEZE      [7][id]  FINISH
  [9][id][angle i32 deg*256][pivot x i16][pivot y i16][ms u16][curve x4]  ROTATE
         (geometry 1..13 and paths; an independent channel clocked in ms)
Easing is Q15 with no 64-bit division (as on the G2). Everything here runs
on the LVGL thread: the message handler applies, the timer advances.
```

## patches/compass.c

```text
Compass: a heading from the sensor hub's synchronized IMU+magnetometer
stream (the G2 reads the stock quaternion; the RayNeo AP exports no fused
orientation, see docs/RAW-LINK-PLAN.md item 10).

sensor_rpmsg_start_report_sync_imu_mag asks the BTH core to stream, and
the registered handler runs on the sensor rpmsg thread with the record the
stock factory handler prints as "timestamp(ms), ax ay az, gx gy gz, mx my
mz": a u64 timestamp in r0:r1, a word the stock ignores in r2, then nine
IEEE floats (softfp: in r3 and on the stack). The module is built without
float support, so the bits are decoded by hand into fixed point and the
heading is integer math: down = -accel, east = down x mag, north = east x
down, heading = atan2(f.east, f.north) for the device's forward axis f.
Hard iron: the midpoint of the magnetometer's min/max per axis (the wearer
looks around once); accuracy counts the axes whose span is wide enough.
Since v25 the range outlives a stop and start of the stream, and it starts
over when an axis spans more than 130 uT, twice the strongest earth field. The page timer (UI thread) sends COMPASS
`[0x1b][heading u16 deci-degrees][accuracy u8]` when the heading moved
(change only, >= COMPASS_MIN_GAP_MS apart) and, in raw mode, COMPASS_RAW
`[0x1d][ax ay az][gx gy gz][mx my mz][heading u16][accuracy]` (i16 each:
accel x1000, gyro x100, mag x100) every COMPASS_RAW_MS for calibration.

CONTROL 6 arg: bits 0-1 mode (0 stop, 1 headings, 2 headings + raw),
bits 4-5 forward axis (0 the device's own, 1 x, 2 y, 3 z), bit 6 forward
negated, bit 7 mirror (counter-clockwise sensor frame). The mapping is
settable live so a device's axes can be found from the harness without a
rebuild. The RayNeo iO's (2026-10-10, worn): +x up (the accelerometer
reads +g there, tilted 26 degrees toward +y), +y forward (a nod down
pitches +y below the horizon and spins +z positive, so +z is left), a turn
to the right spins the vertical axis negative (a right-handed frame) and
raises the heading with forward +y and no mirror (checked live through the
control byte: 0x21 read 226 -> 326 -> 230 degrees on a right turn and
back, 0xa1 the mirror image), so the device map is 0x20.
```

## patches/disp.c

```text
Revision 5 display probe (docs/RAW-LINK-PLAN.md, revision 5 plan item 1).

Reports the stock LVGL fbdev driver's geometry and exercises the two ways of
presenting a frame without LVGL drawing it:
  fb path   write the mmapped framebuffer and issue the ioctls flush_cb issues
  dual path fill the LCDC's per-eye 4-bit buffers and call the dual update
plus the refr_pass flag that makes flush_cb a no-op (the stock driver's own
switch, lv_rayneo_fbdev_set_refr_pass). Everything runs on the LVGL thread
from the control channel; the Mac harness triggers it and the person wearing
the glasses reports what each pattern looks like.

Offsets below are the lv_rayneo_fbdev driver data as lv_rayneo_fbdev_set_file
and flush_cb lay it out in both stock images (bases.py): a NuttX
fb_videoinfo_s at +4, fb_planeinfo_s at +0xc, the mmap at +0x28.
```

Before `cfw_lcdc_hook`:

```text
Display thread, in place of both rayneo_lcdc_layer_update calls inside
rayneo_pandisp_exec (build.py LCDC_SITES). While the module holds a frame
the stock conversion/compose is skipped and the module's eye buffers go
out as they are; otherwise the stock update runs unchanged.

`flag` asks for a panel power change, and only the stock update performs it.
Up to revision 21 the hook ignored it: a panel that was off when the page
opened never came on again, and each screen timeout stalled the UI for the
stock's 10 s wait. Power-on goes to the stock. A page keeps the panel lit, so
power-off is refused at once unless the glasses are folded.
```

## patches/geom.c

```text
Geometry rasterizer for the 540x220 L8 lens canvases: the 20-byte shape
records of the object cache (types 1..13), ported from the G2 Glassly CFW
shapes.c and retargeted from a 1-bit panel to 16 gray levels with
anti-aliased edges. Every primitive is scan-converted per pixel row at four
sub-rows, each sub-row's spans in 1/16 px (Q4), into a coverage row
(0..64 per pixel) that is then blended over the canvas with the record's
gray: edges get up to 4x16 shades, axis-aligned integer rectangles stay
crisp. Integer math only (no floats, no 64-bit division).

  1 LINE x1 y1 x2 y2 (width)      2 RECT x y w h r (width)   3 RECT_FILL x y w h r
  4 CIRCLE cx cy r (width)        5 CIRCLE_FILL cx cy r
  6 TRI / 7 TRI_FILL x1 y1 .. x3 y3   8 QUAD / 9 QUAD_FILL x1 y1 .. x4 y4
 10 BEZIER2 x0 y0 cx cy x1 y1    11 BEZIER3 x0 y0 c0x c0y c1x c1y x1 y1
 12 ARC cx cy r a0 a1 (width)    13 PIE cx cy r a0 a1    (degrees, 0 = +x, clockwise)
```

## patches/launcher.c

```text
CFW v14: no stock launcher while a phone is linked.

ViewManager::onEnterState hides every view, then shows the one its state
names: the app list (the crown carousel of RayNeo apps) through its one
`bl AppListView::show`, the board (RayNeo's dashboard cards) through its one
`bl BoardView::show`. Both calls come here. While the launcher's LinkMonitor
reports the phone connected they stay hidden (the app list's crown-wheel
listener unregistered) and the screen stays black until the Glassly page
takes it. Unlinked they show as stock, so the disconnected, setup and pairing
views (other states, other views) are untouched.
Verified by disassembly of Strix OS 1.0.8.13; byte-checked by build.py.
```

## patches/link.c

```text
Business 0xF0 link: the downlink packet channel, the control channel, and the
uplink replies.

DOWNLINK: on 1.0.4.12 the module registers its own RNLink callback table for
business 0xF0 with rnlink_if_register_callback, from the same launcher init
routine (LinkMonitor::registerLinkCallback) that registers the stock tables.
On 1.0.8.13 it takes business 0xF0 inside rnlink_if_on_data_recv (ctx.c).
Each business-0xF0 AA55 frame payload is one packet [opt u8][stream u8][chunk]:
opt bits 0x01 LENS, 0x80 RESET, 0x40 END, 0x10 CONTROL; `stream` is the low
byte of the RESET frame's AA55 messageNumber (RNLink does not hand the number
to the callback, so the phone repeats it in every packet) and is echoed in
ACK/NACK/REPLY. A control packet is [0x10][stream][ctrl].

The RX callback runs on the RNLink thread: it answers QUERY with IDENT (and a
DIAG) right there, then validates, deep-copies and enqueues every packet to
the LVGL thread through message_processor_send (module 5, or 3 if 5 is
taken; ids must be 1..15 and a taken id is refused without side effects).
All packet parsing, LVGL mutation and queued uplink run on the LVGL thread;
replies (<= 192 bytes) go out in order as soon as they are queued, after
the packet that produced them (revision 8; the G2 sends its inline too).
The UPLINK uses rnlink_if_send_payload(0xF0, ...).
```

## patches/page.c

```text
The Glassly page: while open, the module owns the panel.

Revision 5 draws nothing through LVGL. Each lens has an L8 canvas the scene
renders into (scene.c); the display thread converts both into the LCDC's
per-eye 4-bit buffers and presents them (disp.c, cfw_lcdc_hook) whenever
the page asks for a present (a pan request on the framebuffer device, the
same ioctls LVGL's flush issues). The stock LVGL flush is parked with the
driver's refr_pass switch for as long as the page is open, so the
launcher's repaints never reach the panel; on close the launcher screen is
invalidated and the stock path resumes. A black placeholder object on the
launcher screen remains only to take key focus (input.c).

Everything here runs on the launcher UI thread (reached from the message
pump, never from the RX callback). A phone-initiated open is gated on the
launcher being idle; the carousel-item entry ("Glassly") is deferred to a
device-validated build (see docs/HOOKS.md).
```

## patches/patches_main.c

```text
Single translation unit for the Glassly CFW injected code (RayNeo iO).

Compiling every module as ONE unit yields a SINGLE absolutely-linked blob:
build.py's mini-linker resolves cross-module calls and absolute references, so
each injected entry point is just module_va + its offset in the one blob. The
modules share no typedef/macro/function names, so the plain #include chain
compiles cleanly. There are no mutable globals (no .data/.bss): all state lives
in one heap block whose pointer sits in the module's RNLink registry entry (ctx.c).
```

## patches/raster.c

```text
The direct-framebuffer family (G2 image-handler modes 3, 6, 8, 9, 11, 15,
19, 20 and 36; g2flash zlib_glue.c image_dispatch), drawn straight into
the lens canvases the display thread composes from (disp.c). Wire formats
are the G2's with the canvas at 540x220, so the phone's G2 encoders apply
with the IDENT size: mode-3 boxes are [left/4][top/2][w/4][h/2] bytes, RLE
runs are pixel nibbles top-down, left to right, crossing rows, decoded
here as L8 runs. These messages carry no epoch/request header and get an
ACK or a NACK only; a bundle (8) also relays the REPLY of its last cache
segment. A raster message takes the canvas over from the retained scene
(cfw_scene_takeover): the next SHOW/HIDE takes it back. The page lease
stands in for the G2's framebuffer lease: a closed page NACKs everything
(link.c) and closing zeroes the canvases, so the phone resends a keyframe
after reopening. A malformed message is NACKed; pixels it decoded before
failing stay on the canvas, as on the G2, so the phone resends a keyframe
after any NACK.
```

## patches/scene.c

```text
Retained object cache (modes RESET/PUT/SHOW/HIDE) and the per-lens L8 render.

Ported from the G2 Glassly CFW object cache. Revision 5 keeps one scene per
lens (cfw_lens, G2 parity: the phone sends each lens its own SHOW once any
element has depth; while flat, one SHOW targets both). Assets (images,
fonts, strings) live in the shared store, objects and the active set are
per lens. Each lens renders into its own 540x220 L8 canvas with 16 gray
levels; disp.c converts the canvases to the LCDC's 4-bit eye buffers on the
display thread. Text is drawn from the builtin bitmap font (font_builtin.h:
SF Pro 20 px, proportional, kerned, Latin-1; TEXT(15) and TEXT_INLINE(17))
or a cached font asset (TEXT_CACHED(16)); no LVGL object is involved
anywhere here.
```

Before `FONT_TABLE_CHARS`:

```text
Draw `n` bytes of `str` glyph by glyph with a font table. A cached font
(G2 texture_cache.h) is `[96 x u32 offsets][RLE glyph images]` for ASCII
32..127, the glyphs back to back, x advancing by the image width. The
builtin font (font_builtin.h, `raw`) is
`[224 x u32 offsets][kerning pairs][glyph [w][h][adv][raw rows]]`
for Latin-1 0x20..0xFF: the string's UTF-8 two-byte sequences decode to
Latin-1, any other non-ASCII character draws '?', x advances by the glyph's
advance plus the face's pair kerning, as the G2's stock font does. Bytes
1..31 are explicit kerning (x += byte - 11). Pixels are clipped to
[0, right) x [0, bottom). 1 when drawn, 0 on a bad table.
```

## patches/vector.c

```text
Compiled SVG paths and rotated primitives: the G2 Glassly CFW's vector.c
(VECTOR_PROTOCOL.md) on the RayNeo lens canvases. A PATH record's commands
(M/L/Q/C/Z in signed Q4, each contour closed) are flattened once at PUT into
Q4 edges stored with the object; ROTATE turns every active geometry object
or path around an explicit panel-space pivot. Drawing scales, translates and
rotates the edges into the shared workspace and scan-converts them with
geom.c's coverage rows (four sub-rows per pixel row, nonzero or even-odd
winding), so paths get the same anti-aliased edges as the primitives; the
G2 fills solid pixels. Rotated primitives become contours (rounded
rectangles and rings as outer/inner even-odd contours, open strokes as
flattened polylines through g_line_q4). Included after geom.c (one
translation unit), before scene.c and anim.c.
```

## Stock Strix OS 1.0.8.13

```text
Remote microphone stream: AudioAdapter::openRemoteAudioStream is 0x105516e4,
its gate StateMonitorAdapter::isRemoteAudioStreamAllowed the `return 0` stub
at 0x105538ec (callers 0x1055172e and 0x10551738 only). The control handler
MessageProcessor::handleAudioStreamControl is 0x1055b840. The message name
table starts at 0x103a1ae0; entry n names type n + 1.

Version request (handshake command 0x11, handle_rnlink_dev_info_req at
0x106763b0): while the glasses accept a new bond (pairing mode), a request
whose bond tag 0x1B is 2 is logged as "in pair mode, reject connect." and the
GATT link is dropped (0x106765f0 to 0x10676616). Any other tag is accepted in
that mode, after 0x10675374 clears the stored bond when the tag is 1 or the
phone id differs from the bonded one. Outside pairing mode the tag is not
read, and a request is dropped only when the glasses are bonded to a
different phone id ("already bonded %s, but not peer dev.", 0x10676650 to
0x1067669a).
```
