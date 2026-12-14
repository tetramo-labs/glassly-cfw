# GLASSLYCFW/15

One eye's panel can be turned off while the other keeps showing the scene, on
top of GLASSLYCFW/14. Built and verified offline; not flashed or physically
accepted. Untested on hardware.

## Runtime changes

- Key 0x2E `[eye off]` (0 none, 1 left, 2 right) turns one eye's panel off or
  both back on; the reply is `[0][eye off][answering arm 1 left / 2 right]
  [display on]`. The identity advertises it as `scene.eye_panel`. Both arms run
  it and keep the setting until the next 0x2E or a reboot, also across a
  release and the next acquire.
- The arm whose eye is off blanks its panel once (14 flushes of 20 black rows
  from a heap buffer), then holds every runtime flush: presents, pending rows,
  the acquire's canvas, repins and the test pattern. It counts as dark, so the
  stock auto-off switches that display off as it does for a black canvas in
  revision 14. Touch, head events, the IMU and light leases, notifications and
  brightness are unchanged on both arms.
- When the eye comes back on, the arm sends its whole canvas, waking the
  display first when there is content (`DISP_WAKE`, as in revision 14).
- Fix: revision 14's pump flushed rows that a SHOW for the other eye had left
  pending on the next 10 ms tick, so per-eye SHOWs (flags 0x10/0x20) reached
  both panels. The pump now leaves those rows for the next present for this
  eye.

See "Revision 15" in [runtime.md](runtime.md). RAM: `eye_off` takes the
reserved byte 0x247; the heap session gains `deferred`. No new stock call or
hook. The runtime is 48,151 of 83,488 bytes (35,337 free); the deepest UI chain
stays at 2,192 B.

## Matching app changes

The Glassly App's NIMO drivers (iOS and Android) use key 0x2E only when the
identity reports `scene.eye_panel`, for the Mono Display settings (one eye
only, or alternating eyes). They report mono support to the app on
revision 15 and later, and on revisions 9 to 13 when the identity reports
`show_eye_bits`, where they blank the off eye with a HIDE and flag every
SHOW for the active eye. Revision 14 is not offered mono display because of the
pump issue above. While one eye is shown the phone renders without stereo, so
the dashboard depth and element depth are centered, and it keeps the lease on a
blank frame instead of releasing it to the stock screens.

## Verification

```sh
python3 tests/run_tests.py --revision 15 --output <new-evidence-directory>
```

Run on 2026-12-14: 01, 02, 03, 05 and 06 passed. 04 (the portable scene core
against the pinned G2 reference) could not run on this machine: the reference
checkout at `../memomind-one/tests/g2_compat/upstream` is absent, and it fails
the same way for revision 14. No portable source changed. Host tests cover the
eye panel on both arms (the blank, held presents and pump ticks, the lit flag
left clear, the wake and whole canvas when the eye comes back on, the setting
kept across a release, invalid payloads) and the pump leaving rows deferred
for the other eye, which fails on the revision 14 source. The RV32 emulator
runs the same eye panel checks on the linked blob for both arms (19 checks in
all) and replays `tests/hardware/steps-15.json` (67 steps) on both arms.

Image and source hashes are in [the manifest](../analysis/cfw15-manifest.json).

## Physical acceptance still required

Steps 61 to 65 of `steps-15.json`, none of which has run on glasses:

- that the off eye goes black at once and its display switches off within a
  few seconds, while the other eye keeps its content;
- that touch on both arms, head-up, battery and the microphone keep working
  with one display off;
- that the display comes back on with the scene when the eye is turned on
  again, without the stock UI flashing through;
- that a stock wake (head-up) of the off display shows black and the auto-off
  takes it down again.
