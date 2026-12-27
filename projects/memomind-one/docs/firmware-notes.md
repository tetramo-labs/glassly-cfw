# MemoMind One stock firmware notes

Findings about the stock firmware, its addresses and its wire formats. Each section says which
stock version it was read from, and what was read from code and what was seen on glasses.

## Display power and the head sensor on stock 1.0.3.127

Read on 2026-12-26 from a disassembly of segment 3 of 1.0.3.127 (body SHA-256 `81346c77…`, mapped
at 0x041eb020, objdump only, no decompiler). The question was whether the MemoMind One has the
defect found that day on NIMO, where each head-up powers the panel behind Glassly's black canvas.
Nothing in this section has been seen on glasses, except the two observations named as such.

```text
Panel power, display_adapter.c. Screen on 0x0425f91c: returns at once while
the boot block byte (gp+1649) is set; otherwise, when the panel is off
(0x042ae15a answers non-zero), it restores the brightness (0x042adf54).
Screen off 0x0425f854 ends in the panel-off primitive 0x042ade3a. Fade in
0x042601e4(done) and fade out 0x042602be(flag, done) end in the same two
states. The SDK wrappers are wake 0x042a88a8 (fade time 200 through
0x042604ea, then screen on), off 0x042a88d0, fade in 0x042a88f0 and fade out
0x042a88fe. 0x0425f99e reads the screen state, 0x0425f9f8 the boot block.

Boot block. Set once in the display init (0x04260194) when 0x041fc9cc and
0x0425f1e6 both answer non-zero (neither identified), followed by screen
off. Cleared by 0x0425f9e8, which the display dispatcher 0x0425b38a calls
before it routes a button (class 2), a head raise (class 3 id 2), wear ids
1 and 3 (class 8) and a few class 0 ids, and by the manual toggle
0x04260446. Clearing it powers nothing.

No idle timer. The panel-off primitive has five callers, all in
display_adapter.c: screen off, the two fade ends (0x0425ece0, 0x0425eef4),
the fade cancel 0x04260388 and the deinit 0x0425f49c. Neither the display
task loop (from 0x0425bf8c) nor jbd013_api.c has a timeout that leads there.
Screen off and fade out are called from:
  the dispatcher, for class 8 id 0 and id 2 (0x0425bc54) and for class 18
    id 4 (0x0425b6e0; posted from 0x04210c96, source not identified);
  display_main_event.c 0x04262eec, for one pair of stock apps;
  the boot app's tick 0x0426fda8 (state gp+1796, five seconds);
  launcher_app.c (0x04271cda; 0x04273728 inside the init callback);
  the terminal, phone call, navigation and plugin host apps;
  the factory and aging tests.

Head. The app_gmimu worker 0x04227eca posts display class 3 with the
gesture id, and app topic 10 event 8. The dispatcher's class 3 branch
(0x0425b9c4) builds {id, 1} and routes app event kind 2 (0x0425dbfc); it
calls no panel function. The stock launcher's event callback 0x04272a36
takes kind 2 at 0x04272d1c: for id 2 it reads the head-up screen-on setting
0x500a (0x04272e0e) and, when it is 1, shows the dashboard (0x0427290e(1))
and schedules the fade in 0x04271974; ids 3, 5 and 6 hide it again. Its
kind 13 branch (display class 17, sent by the display adapter) fades in for
id 2 (0x04273030). Topic 10 event 8 also reaches app_pm.c (0x0424222a): a
raise records the activity 'imu_head_raise', which restarts the automatic
power-off count, and sets bit 4 of 0x0200fb0c; a lower clears the bit.
app_pm.c calls no panel function.

Wear. The dispatcher's class 8 branch (0x0425bbc2) routes app event kind 10
and then, unless 0x0428ad74 answers 0 (it answers 1 when the aging test
0x042893d0 is not running), fades in for id 1 and id 3 and fades out for
id 0 and id 2. The wear handler 0x04225a7c posts ids 1 and 0 only while
wear detection (0x5204) is on and the glasses are not charging. Ids 2 and 3
come from 0x0422748c, next to the hall sensor code; not identified further.

IMU power, gm_imu_manager.c. 0x04227dd0 is registered as the handler of the
GMIMU_INT interrupt (0x0422755a). It switches the interrupt off
(0x0422a0c4(0)), starts sampling (0x04227cfc), stamps the time at +36 of
0x0200f968 and sets a window of 5 at +63. Once the window has passed, the
worker calls 0x04227e4c (from 0x042282b0), which suspends the IMU
(0x04229d46) and arms the interrupt again (0x0422a0c4(1)). It does not
suspend while bit 7 of 0x0200f9af is set (setting 0x5904) or while bits 0,
1 or 3 of that byte are set; bit 1 is left and right detection
(0x042286a2). The head-up screen-on setting 0x500a writes only 0x0200f9ac
and 0x0200f9ad (0x042283b2) and is not among these conditions. Not read:
the unit of the window, what renews the stamp while the head keeps moving,
and which bit nod and shake detection (0x0422877c) holds.
```

What follows for the runtime, by reading only:

- A head-up does not power the panel. The only stock code that turns a head raise into a lit
  display is the launcher's event callback, and every Glassly build with the minimal launcher
  replaces that callback with one that returns 0 (`CALLBACKS` in
  `scripts/build_memomind_minimal_owner.py`, `glassly_launcher_event`). Revision 32 is such a build
  (`minimal_launcher` in `analysis/quiet-renewal-20261225/build-32-01/build.json`). The setting
  0x500a is read nowhere else on that path, so its value makes no difference. The NIMO defect is
  not present here, and no revision was built for it.
- Nothing powers the panel off while the runtime shows a black canvas. The stock five-second
  timers that did so belong to the launcher and to the boot app. After a frame acquire (op 5 of
  command 0x79) or a double press the panel is on, and it stays on until the glasses are taken off
  with wear detection on, or a stock app or one of the class 8 and class 18 messages above turns it
  off. Putting the glasses back on fades it in again, whatever the runtime shows. The renewal of
  revision 32 (op 7) keeps the scene without a wake, but there is no sleep for it to preserve.
- The head IMU is not held on by any setting the Glassly App writes. It sleeps behind its motion
  interrupt and samples for a while after each movement, as on stock. Observer mask 2 only reads the
  detector's state byte on the 20-tick timer. Masks 8 and 16 hold a detector bit, so the IMU samples
  without pause for as long as they are subscribed; the app asks for them only while something
  listens for those gestures.

Seen on glasses, 2026-11-02 and 2026-11-03, on the wake-control builds
(`analysis/wake-background-20261102/`): the screen state read 1 in all 16 records that carry it, the
first of them 35 s after the last draw, and the wearer reported a bright rectangle that stayed lit
after the 90 s frame lease had ended. Both agree with a panel that stays powered. Neither shows what
happens over a longer time, and no record here has the screen state at 0.

Not established: how much a powered JBD013 panel draws while every pixel is black, whether it gives
off visible light then, and the three points listed as not read above.

Not built: an operation that powers the panel off while the scene is blank (screen off
0x0425f854, or the fade out) and leaves the wake to the next frame acquire, which already calls
0x042a88a8 and keeps a held frame. It would need the Glassly App to send it after a blank frame. The
wear branch above would still fade the panel in when the glasses are put on, so that message would
have to be answered as well, and the first try belongs on the developer's glasses.
