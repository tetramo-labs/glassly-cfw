# Gyro stabilization

From revision 57 the firmware can shift the whole 640x480 frame against head
rotation, so text holds still against the world while the head shakes or bobs.
The phone turns it on and tunes it with one settings field. Nothing runs until
the phone sends that field under a framebuffer lease.

Revision 57 ran on glasses on 2026-12-03; what that showed, and what is still
open, is at the end. Revision 58 presents as soon as samples arrive and reports
its own latency, and revision 59 lets the frame travel across the whole panel;
neither has run on glasses.

## Control: settings field 134

Sent on sid 0x09 like the other private controls, to both lenses.

    ['G','S', 1, op, ...]

| op | meaning |
| --- | --- |
| 1 | CONFIGURE, followed by the 16-byte configuration below |
| 2 | QUERY |

Both ops answer with a status (field 135). A CONFIGURE with a different batch
restarts the IMU work mode, which takes about 100 ms.

Configuration, little-endian:

| byte | field | range | meaning |
| --- | --- | --- | --- |
| 0 | flags | | bit 0 on, bit 1 keep the stock FIFO batch |
| 1 | horizontal axis | 0..2, bit 7 inverts | gyro axis that moves the frame sideways |
| 2 | vertical axis | 0..2, bit 7 inverts | gyro axis that moves the frame up and down |
| 3 | horizontal travel, low byte | 0..320, even | most pixels the frame may move sideways |
| 4 | vertical travel, low byte | 0..480 | most pixels the frame may move up or down |
| 5 | lead | 0..100 ms | how far ahead the offset is extrapolated from the current rate |
| 6 | frame period | 10..100 ms, 0 = 20 | how often a moved offset is put on the panel |
| 7 | batch | 1..10, 0 = 2 | gyro samples the IMU hands over at a time |
| 8..9 | horizontal gain | 0..960 | pixels per degree, in sixteenths |
| 10..11 | vertical gain | 0..960 | pixels per degree, in sixteenths |
| 12..13 | recentre time | 0..65535 | time constant in units of 10 ms; 0 never recentres |
| 14 | horizontal travel, high byte | | revision 59; before it travel stops at 64 |
| 15 | vertical travel, high byte | | revision 59; before it travel stops at 96 |

A gain of 0 switches that direction off (from revision 59 it also puts that
direction back in the middle at once), and with both at 0 the configuration
counts as off. Travel beyond the room the content has on the panel moves it
off the edge. Values outside a range are clamped; an axis above 2 or a short
message is ignored.

The two modes the app offers are the same filter with different recentre times.
A short one (about 300 ms) damps shake and brings the frame back to its place.
A long one, or none, leaves the frame pinned in space until it reaches the
travel limit, where it follows the head.

## Status: settings field 135

Sent as a settings notify after every CONFIGURE and QUERY. The stock notify
path only works on the right lens, so the phone sees the right lens's status.

| byte | field |
| --- | --- |
| 0..2 | 'G','S', 1 |
| 3 | bit 0 on, bit 1 lease live, bit 2 IMU held, bit 3 this code opened the compass, bit 4 work mode rows changed, bit 5 stock compass open, bit 6 tick armed, bit 7 taking samples |
| 4 | lens: 1 right, 2 left |
| 5 | IMU work mode |
| 6 | FIFO batch in effect |
| 7 | work mode rows that did not look as expected and were left alone (bit 0 row 1, bit 1 row 2) |
| 8..23 | the configuration in effect |
| 24..25 | measured sample period, microseconds |
| 26..29 | gyro samples taken |
| 30..31 | offset-only frames presented |
| 32..33 | frames skipped because the display gate was busy |
| 34..35 | offsets sent to the left lens |
| 36..37 | offsets received from the right lens |
| 38..41 | offset on the glass, x then y, signed pixels |
| 42..47 | largest rate seen on each gyro axis since the last status, signed, sixteenths of a degree per second |
| 48..53 | learned bias of each gyro axis, signed, 1/256 degree per second |
| 54 | times the compass was opened |
| 55 | bits 0..6 work mode re-applies since the IMU was taken, bit 7 gyro enabled |
| 56 | revision 58: milliseconds from the gyro samples that moved the offset to that offset being copied to the panel buffer, last frame |
| 57 | revision 58: the largest such time since the last status |
| 58..59 | revision 58: ticks that found the previous frame not copied yet |
| 60 | revision 61: why the IMU is handed back while on, bit 0 nothing on the panel, bit 1 the glasses are off the head (right lens only) |

Revision 57 sends the first 56 bytes and revisions 58 to 60 the first 60. In
revisions 58 and 59 bytes 56..57 can read far too high (95 and 255 were seen):
an offset that went back to what the glass showed before it was presented left
its timestamp behind. Revision 60 drops it.

Bytes 42..47 are how the axis mapping is found: nod, read the status, and the
axis with the large value is the vertical one. Its sign says whether to invert.

## How it runs

Stabilization is active while it is on and the framebuffer lease is live. A
lapsed or released lease, a CONFIGURE with bit 0 clear and a mode 11 cleanup all
stop it, hand the IMU back and put the frame back in the middle.

From revision 61 it also hands the IMU back, and stops its timer, while the
panel shows nothing (the rows a full-frame present left lit are empty, as after
the phone's HIDE) or, on the right lens, while the stock wear status says the
glasses are off the head. Before 61 the gyro and the compass mode it rides on
kept running at about 100 samples a second through both. The next present with
content, or the stock wear handler reporting the glasses back on, starts the
timer again, and the IMU is taken on its first tick. A restart keeps the
learned bias and waits 8 samples instead of 64 when the filter has run before.
Only a full-frame present can find the panel empty, so content cleared by a
partial update keeps the IMU on, as before.

From revision 63 the right lens's panel can be turned off (settings field 136,
see the README). While it is off, an empty panel on the right lens does not
count as idle, because the left lens may be showing content that needs the
offsets. Off the head still does.

The right lens does the measuring. A one-shot timer on the RTOS timer task
runs every frame period, and from revision 58 also 1 ms after each batch of
gyro samples, so an offset no longer waits up to a frame period for the next
tick. It reads the filter, and when the offset moved it
sends the new offset to the left lens over the frame bridge (kind 4:
`[4][origin = right][x s16][y s16]`) and presents. The left lens applies what
it receives. The offset is repeated every 25 ticks in case a bridge message was
lost.

Presenting an offset does not touch the shadow. `display_copy_hook` copies the
shadow into the panel buffer shifted by the offset, a whole number of bytes
sideways, so horizontal steps are 2 pixels and vertical steps are 1. Rows the
shift exposes are cleared. The present path keeps the row range of everything
shown in the session; when the offset moves it queues those rows at the old and
the new position, and after a full-frame present it measures the rows that hold
anything, so a small dashboard does not cost a full-panel refresh per step.
While the offset is 0 the copy is the one revision 56 had.

The filter (`patches/stabilize_core.h`) integrates the gyro rate into pixels,
leaks toward 0 with the recentre time, and clamps to the travel. It tracks a
slow bias per axis from samples under 3 degrees per second, and does only that
for the first 64 samples after the IMU starts (8 when it has run before,
revision 61). It measures the sample period
from the tick rather than assuming 100 Hz. The offset on the panel changes only
when the filter is three quarters of a step away from it. When no sample
arrives for 250 ms the offset decays to 0.

## The IMU

Gyro samples are taken at one patched call. DRV_IMUDataParserCallback
(0x4b95b0) converts each sample, already bias-corrected and in Q16 degrees per
second, to float with `mov r0, sp; bl 0x4b93dc` at 0x4b9a44. That `bl` now goes
through `stab_gyro_capture`, which calls the stock helper and then feeds the
filter.

Stock firmware hands the IMU's FIFO to the CPU 10 samples at a time, a burst
about every 100 ms, which is too late to cancel a 2 Hz bounce. The batch is not
a constant. Each IMU work mode has a 16-byte row in RAM at 0x20000ec0: byte 0
bit 1 enables the gyro, +4 is the sample period in microseconds, +12 is the
FIFO batch. DRV_IMUSetMode (0x4b7b54) power-cycles the IMU, loads the row
(0x4b6c46) and programs the chip, FIFO watermark included
(DRV_IMUSetSensorParameters, 0x4b6d98).

While stabilization runs, rows 1 and 2 (the modes a compass can be in) get the
configured batch and the gyro bit. The stock compass is then opened with
StartIMUCompassFunc, which makes the sensor hub set work mode 2 and so load the
changed row. If a compass was already open, the same hub message the stock
open and close handlers post (0x4baa40) re-applies the current mode. Once a
second the tick checks that the compass is still open and that the batch and
gyro flag in effect match the row; it reopens or re-applies when they do not,
at most three re-applies. Stopping restores both rows and either closes the
compass or, if mode 10 is using it, re-applies the mode with the stock batch. A
row whose period or batch is not what was decoded is left alone and reported in
status byte 7.

Mode 10 and the stabilizer share the compass: a mode 10 stop while the
stabilizer holds the IMU leaves it open, and the stabilizer closes it later.

## Seen on hardware (revision 57, 2026-12-03)

 * The lowered batch works: the status reported work mode 2, a batch of 2, the
   gyro on, no table fault, no re-applies and about 98 samples a second (a
   measured period of 10.22 ms).
 * A nod shows on gyro Z. A head turn shows mostly on Y with about minus half
   of it on X, so the IMU sits rotated about Z by roughly 25 degrees and X is
   not the yaw axis. The app's horizontal default moved from X to Y.
 * Vertical is right with Z inverted, in both directions. Horizontal on X went
   the wrong way; Y as it comes is the same correction with about twice the
   movement per degree of head turn, and is the app's default now.
 * Nearly every offset change was presented within its own 20 ms tick, and the
   display gate was busy for 4 ticks in about 2,400. The wearer still saw a
   large delay, which is why revision 58 presents on sample arrival and the app
   now sends a lead by default.

## Seen on hardware (revision 59, 2026-12-03)

 * A batch of 1 works: about 100 samples a second, no table fault, and the
   IMU is handed back and taken again cleanly when stabilization is switched
   off and on.
 * From samples to the panel buffer takes 3 to 18 ms, about 16 ms at worst in
   most 5 s windows. About a third of the ticks find the previous frame still
   uncopied, so the display path shows up to about 65 frames a second.
 * The wearer said it was all much better, with horizontal on Y, a batch of 1
   and a 40 ms lead; the direction and the delay were not called out
   separately.

## Not verified on hardware

 * Horizontal on Y, and the crosstalk from head roll that using Y alone
   leaves.
 * Where the delay the wearer sees comes from. The gyro's own low-pass filter,
   the QSPI refresh and the panel are not measured by status bytes 56..57.
 * What a FIFO batch of 1 costs in power. Flag bit 1 keeps the stock batch.
 * The pixels-per-degree figure behind the app's strength setting.
 * How late the left lens is. It follows the right over the bridge, and the
   bridge's latency has never been read off a pair of glasses. From revision
   71 the lenses measure it to start frames together, but do not report it.
 * How long a shifted full-content copy and refresh take on the display task.
 * A re-applied work mode resets the IMU's fusion, so a compass heading in use
   restarts when stabilization starts or stops.
 * Stock navigation closing the compass also closes it for the stabilizer,
   which reopens it within a second; the stabilizer closing it at its own stop
   would close it for navigation.

Checked off glasses: `patches/host/stabilize_host_test.c` (the filter, the
shifted copy against a per-pixel reference, the dirty rows under random
traffic, IMU ownership, lease loss, the bridge), and the `stabilizer` plan of
`patches/host/blackwall/run_cache_scenarios.py` on the compiled image.
