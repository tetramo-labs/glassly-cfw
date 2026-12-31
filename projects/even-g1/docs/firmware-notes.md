# Even G1 firmware notes

What the source comments recorded about the stock firmware, its addresses and the wire formats, as of
2026-12-24. Comments are banned in this repository, so add new findings here. Code that has changed since
is right where it and these notes differ.

## cfw/src/fw_abi.h

Before `fw_ticks_fn`:

```text
sys_clock_tick_get_32: kernel ticks at 32768 Hz (k_msleep at 0x7fef6
converts ms << 15 / 1000). Wraps after 36 hours.
```

Before `FW_CFW_RAM2_BASE`:

```text
Navigation/translation scratch ends BEFORE the live word at 0x2001db40.
The display dispatch is replaced; this region has 328 spare bytes.
```

Before `fw_dequeue_fn`:

```text
Stock ANCS client, on the temple whose state byte 0 reads 2. Its request
thread fetches one notification into a 0x1b4-byte record: [time:u32]
[incall:u32][uid:u32, set only for a removal][u32], NUL-terminated
strings (app id 0x10, display name 0x30, title 0x50, subtitle 0x70: 32
bytes each; message 0x90: 256; ANCS date 0x190: 32) and the event id as
the u32 at 0x1b0. dequeue_ancs
copies the next queued record out and returns 0. The uid-queue entry the
thread last took, [uid:u32][event][flags][category][count], sits at
0x20006c8c.
```

Before `fw_ancs_conn_fn`:

```text
The stock client subscribes to ANCS only after discover_gattp on a link
at security level 2 (ancs_security_changed, 0x185f4), and the stock asks
for that level itself only from low_speed_peripheral_dispatch_thread
(0x2cd70) behind state flags the Even app sets. The CFW does both when
the host arms the lease. FUN_00019cec returns the phone connection the
ANCS client works on (DAT_20007ef4), NULL while none. discover_gattp's
second argument supplies the uuid type in its high byte: pass 0.
bt_conn_get_security is the two-instruction reader of conn->sec_level
(byte 9: ldrb r0,[r0,#9]; bx lr) that ancs_security_changed calls; the
neighbouring 0x84cde (adds r0,#0x90) is bt_conn_get_dst and returns a
pointer, which G1CFW/52 mistook for a level and so never asked for 2.
```

```text
ancs_security_changed's count of failed security changes in a row: it
re-requests level 2 after each failure, reboots once the count reaches 10
and clears it on any successful change (its only reference, literal at
0x1871c; increment and compare at 0x186ae). Not cleared on disconnect.
```

## cfw/src/g1cfw.c

```text
G1CFW/60: injected handler for the private 0xF0 command on Even G1 1.6.3.

Compiled by tools/build_blob.py into a position-independent blob that is
appended to the stock application image. The stock BLE receive entry calls
spec_ble_command_hook(data, len) and dispatches the packet further only when
the hook returns non-zero; the profile redirects that call here. Packets that
are not ours are passed through unchanged. Stock entry points are called via
absolute addresses verified against the exact 1.6.3 binary (see fw_abi.h).
```

Before `STOCK_DASHBOARD`:

```text
Stock commands that feed screens the CFW replaced and write the RAM those
screens read, 0x20010dbc..0x20017d2f, which holds the CFW's third region
(0x0A navigation clears 0x20012a4f + 0x40d0; 0x06 subcommand 7 copies to
0x200143cb): dashboard 0x06 subcommands 3-7 (1 and 2, time and weather,
stay stock), 0x09, navigation 0x0A, quick notes 0x1E subcommands 3 and 8.
```

```text
--- view: where the canvas lands on the panel -------------------------------
The stock UI realises the phone's height gear as the panel row origin
((8 - gear) * 35 rows; both temples read 210 = gear 2) and the depth gear
as an opposite horizontal shift of the two lenses' content (pos_x table in
cal_panel_canvas_coord: gears 1..9 -> 22, 8, 0, -4, -8, -10, -12, -14, -16,
negated on the master temple). The panel's column space is exactly 640
wide (a column origin clips one edge and wraps the other), so `dy` moves
the row origin while `dx` shifts the content: every push temporarily
shifts the affected frame rows by dx, blanks the strip the canvas no
longer covers, pushes, and restores the rows. Drawing stays in canvas
coordinates. State lives in the second RAM region after the input state;
the per-row edge bytes saved during a shifted push live in the third.
```

Before `CFW_TEXT_CLEAR`:

```text
[font][flags][x0:u16][y0:u16][x1:u16][y1:u16][max_lines][utf8...]: draw
text with the stock font engine. flags bit 0 clears the box first, bit 1
pushes it afterwards; a box that is cleared or pushed must lie in canvas
rows 0..199. x0/x1 must be even (the drawer truncates odd x).

The engine writes glyph rows through a row-pointer table. The CFW gives
it its own (after the path workspace in the third RAM region) with the
box translated to engine row 0: rows inside the band being composed point
into the buffer, every other row at a scratch row. So text clips cleanly
at band and canvas edges, and with the stock start-row clamp patched out
(__copy_to_frame_buffer, cfw/targets) a box may be as tall as the canvas.
```

Before `CFW_SHAPE_RECORD`:

```text
--- vector shapes (ported from g2flash patches/shapes.c) --------------------
Record: [type][flags][color][width][p0..p7 as int16 LE] = 20 bytes, types
1-13 (docs/G1_CFW_PROTOCOL.md); `flags` is the object visibility bit and
is ignored here. Integer math throughout: a clipped pixel and a clipped
horizontal span are the two primitives; circles, rings and rounded corners
are scan-converted per row from an integer square root; polygons, wide
lines, curves and sectors go through one even-odd scanline filler in 1/16
pixel units (Q4) sampled at pixel centres, so shared edges never gap or
double-cover. Coordinates are clamped to +-1024 before any Q4 product so
everything stays within 32 bits.
```

Before `cfw_panel_init_clear`:

```text
Replaces stock 0x80d76, called inside panel_init before its LED enable.
Leave output disabled; stock finishes its initialization and enables it
only after the entire physical cache and pixel latch contain black.
```

Before `cfw_blank`:

```text
Runs at the entry of the stock change_work_mode (fw_abi.h) with the
requested mode, on whichever thread asked for the change, and on every
200 ms checker pass (`tick`). The work mode follows the wear sensor
whether or not a central is connected, while the event poster above is
only fed while one is, so this is what keeps the panel in step with
wearing: on for 2 (normal run) and 3 (normal standby, worn without a
stock page), off after CFW_OFF_TICKS passes of 4 (taken off) or a low
word, off at once for 5 and 6 (in the case) and 8 (deep sleep). 0, 1, 7
and 9 are left to the stock body. Only the passes count towards the
wait; anything but taken off starts it over.
```

```text
--- ANCS relay: the iOS notifications the stock client fetches ------------
The stock ANCS client runs on the temple whose state byte 0 reads 2. Its
request thread fetches each notification into a record (fw_abi.h) and
calls recv_ble_data, which applied the Even app's whitelist and posted
the stock popup; both of its GATT handlers also discarded every event
while one of the AI-family screens, the CFW's 0x10 among them, was up.
The CFW replaces that consumer (target hooks "ancs") and compares the
gate against 0xff instead of 0x10 (raw "ancs"): while the host holds the
lease a record goes to the phone as ANCS_RECORD notifications in the G2
relay's record format (SOURCE, APP, then the attributes the stock
requests; the phone fills in 4, 6 and 7 empty); without one it is dropped, so the
stock popup never draws over the scene. Actions (op 4) are refused.
```

## Stock frame push and panel power (1.6.3, read 2026-12-27 for G1CFW/61)

```text
The frame push at 0x4abd0 (FW_REFLASH_FB) returns -1 at once while the
panel's powered word (panel + 0x35c) is 0. Otherwise it walks rows y0..y1
and sends each row as its own SPI transaction: it writes a 5-byte header
(02, three address bytes holding row << 10 | column, ff) over the frame
bytes just before the row's first pushed byte, takes the LCD mutex
(k_mutex_lock 0x75660, wait forever; the same mutex FW_LCD_LOCK takes),
writes header + (x1 - x0) / 2 bytes through the SPI device's write entry,
unlocks (0x75800) and puts the overwritten frame bytes back. After the
last row it sends command 0x97 (0x80ece) and waits 1 ms (0x80ec4). So one
push costs a transaction per row (the header plus that row's bytes) and
about 1 ms per call; rows between two changed areas are paid for in full.
```

```text
Panel callbacks in the panel context, 1.6.3: off 0x4a720, suspend
0x4a780, on 0x4a7cc, resume 0x4a8ac. resume returns -1 when bit 8 of the
halfword at panel + 0x504 is clear, and also when the powered word is
already set. Past those checks, with the rail flag at panel - 0x48 set
it runs the driver resume (0x4aef0) and the panel id read (0x4afdc),
which takes the LCD mutex itself; with the rail flag clear it calls on
and then 0x4a830 with the byte at panel + 0x369. on returns 0 without
doing anything when the rail flag is already set. panel init (0x80e50)
calls the clear hook at 0x80d76 (cfw_panel_init_clear), which also takes
the LCD mutex. The mutex is a k_mutex, so the owner may
take it again: G1CFW/61 holds it around the callbacks to keep the BLE
thread, the work-mode checker and the event poster from switching the
panel at the same time or during a push.
```

```text
The display thread (entry 0x4c460, the loop that calls the refresh handler
at 0x4c238) is created at 0x4c7ac with a 0x1400-byte (5,120) stack at
0x200293e0 and priority -14. A G1CFW/61 tween frame is 32 bytes deeper on
it than a /60 one (the band loop's frame under the tick).
```

## Stock microphone stop (1.6.3, read 2026-12-30 for G1CFW/62)

```text
0x30458 ends a capture: on the right temple (state byte 0 = 1), or with the
test-mode byte 0x2001abc2 (getter 0x33d5c) at 1, it writes 1 to the mode
byte 0x20003052, and the session loop in 0x30520 leaves after its next
100 ms block. main then clears bit 2 of state + 0x106d. Nothing starts the
session again.
```

```text
It has callers all over the screen code, not only the phone's 0E 00. Two of
them run on head movement: the new-message task (0x2e048 onwards, case 6,
the dashboard) when the wearer looks up, and 0x80224, which the IMU thread
calls on "bow head" while screen 6 is up. 0x7ff66, the routine that closes
every open screen, calls it too and runs when the glasses are taken off or
go into the case. A phone recording through MIC_CONTROL lost its audio on
each of these in every revision up to G1CFW/61.
```

```text
The stock open command 0E 01 answers CA instead of C9 and starts nothing
while a stock screen other than 9 to 0xc, 0x10, 0x13 or 0x14 is up.
```

## ANCS subscription and silent drops (1.6.3, read 2026-12-31 for G1CFW/63)

```text
discover_ancs (0x188e0) returns early while bit 1 of the discovery flags
(0x20006c94) is set, so a Service Changed indication (indicate_sc_cb,
0x18b30) after a successful discovery only sets bit 2 and the client never
subscribes again on that link. The flags then read 6. Only
ancs_security_changed, ancs_disconnected and the phone's 14 01 (0x19c80)
clear bit 1. Every fifth indication disconnects the phone.
```

```text
bt_ancs_handles_assign (0x52108) clears the client's state word, so a
repeated discovery reaches bt_gatt_subscribe (0x5f670) again. That returns
-120 (-EALREADY) for parameters still in its list and writes nothing: the
CCC on the phone is written once per link. gatt_write_ccc (0x5d7ec) encodes
the value before it returns, and takes the parameters off the list when the
phone answers with an error. The ANCS client is 0x20006cc8; the Notification
Source parameters are at +0x1028 and the Data Source ones at +0x1048.
```

```text
The notification source (0x19048) and data source (0x18d40) handlers drop
events without a trace while state + 0xd5 is 9 to 0xc, 0xe to 0x14. That
byte is the stock's current screen, lives in RAM and survives a reconnect.
Its writers are update_persist_task_status (0xc quick note, 0xe onboarding,
0x11, 0x12, 0x13, 0x14 and more), update_temp_task_status and the
new-message task. G1CFW/51 to /62 let 0x10 through and dropped the rest.
```
