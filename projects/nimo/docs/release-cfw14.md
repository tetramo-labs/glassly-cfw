# GLASSLYCFW/14

The display goes off behind a hidden scene, and the display lease expires, on
top of GLASSLYCFW/13. Built and verified offline; not flashed or physically
accepted.

## Runtime changes

- A flush whose canvas is all black marks the lease dark. While dark the pump
  and the flush gate stop holding the stock auto-off off, so the stock
  auto-off switches the display off after its few black ticks, as it does
  for a black stock screen. Revisions 13 and earlier kept the display lit for
  the whole connection behind the phone's black idle page.
- The next flush with content, from a UI job, calls the stock wake
  `0x04269de2` (`DISP_WAKE` with source 1, as the stock UI dispatcher does)
  when the display is off, then flushes. Rows a refused flush left pending go
  out on the next pump tick with the display on.
- The display lease lasts 90 s. Key 0x21 `[1]` renews it without redrawing;
  when it runs out the runtime releases itself and answers key 0x22. A phone
  that disappears no longer leaves the panel owned until a reboot.

See "Revision 14" in [runtime.md](runtime.md) for addresses and the RAM
layout. The runtime is 47,551 of 83,488 bytes (35,937 free); the deepest UI
chain stays at 2,192 B.

## Matching app changes

The Glassly App's NIMO drivers renew the lease on GLASSLYCFW/14 and later:
iOS from its 45 s relay loop, Android from its 30 s input lease timer. A
renew answered "not owned" drops the app's ownership so the next frame
acquires again. On iOS a blank frame is a HIDE that keeps the lease, so the
display now goes off while idle; Android releases the lease on a blank frame
and was not affected.

## Verification

```sh
python3 tests/run_tests.py --revision 14 --g2-source <pinned-G2-reference> --output <new-evidence-directory>
```

All six stages passed on 2026-12-07 with the G2 reference at
`e889569fe77775ed5822af6f7e47210f2984f15d` (archived
`glassly-memomind-one-cfw` at `9ba340c`, `tests/g2_compat/upstream`). The
stock 1.1.5.1 image rebuilt GLASSLYCFW/13 byte for byte before the change.
Host tests cover the dark canvas, the lit flag left clear, the wake when
content arrives with the display off, a refused flush retried, the renew,
the renew refused when nothing is owned, and the expiry and its release. The
RV32 emulator checks the dark path of the flush gate, a wake called on the UI
task outside the display mutex, the renew and the expiry on the linked blob,
and replays `tests/hardware/steps-14.json` (62 steps) on both arms. Step 22
renews the lease instead of reading the status, so the run stays inside 90 s.

Image and source hashes are in [the manifest](../analysis/cfw14-manifest.json).

## Physical acceptance still required

Steps 58-62 of `steps-14.json`, and step 8's new behaviour, none of which has
run on glasses:

- that the stock auto-off switches the display off within a few seconds of a
  black canvas while owned;
- that `DISP_WAKE` brings the display back for content without the stock UI
  flashing through and without a refused first flush;
- that the lease runs out about 90 s after the last renew and the stock
  screens come back;
- the battery saving, which has not been measured.
