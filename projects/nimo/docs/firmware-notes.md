# NIMO firmware notes

What the source comments recorded about the stock firmware, its addresses and the wire formats, as of
2026-12-24. Comments are banned in this repository, so add new findings here. Code that has changed since
is right where it and these notes differ.

## runtime/nimo/ancs.c

```text
Notification relay for the stock ANCS client (GLASSLYCFW/10). The stock
1.1.5.1 application fetches each iOS notification into its record at
0x02084328, applies its app whitelist and hands a ten-word intake struct to
ancs_intake (0x0428c846), which queues the stock popup. While the phone
holds the 90 s lease it renews with 0x7E/0x27, the intake call is diverted
here and the notification goes to the phone as 0x7E/0x28 records in the G2
relay's format, which the phone decodes with its existing code; the
whitelist answers "allowed" under the lease so the phone's own filter
decides. Without a lease the stock behaviour is untouched. Runs on the
stock ANCS task: no heap, no UI calls. MIT.
```

## runtime/nimo/entry.S

```text
Router gate. The stock command router (0x0426dfa8) jumps here from its
unrouted branch (0x0426e02e) with s1=cmd, s2=key, s5=payload, s4=len live.
The runtime gets first look; anything it leaves goes on to the stock
NOT_SUPPORTED reply exactly as before.
```

```text
Flush gate. The frame task's only panel write (0x041fd63c) calls here with
`auipc ra; jalr ra` in place of `c.mv a4,s2; c.li s3,0; c.lw a5,16(a5);
c.jalr a5`, so ra = 0x041fd644 and a0..a3 hold the flush arguments. Replays
the two register moves, then either tail-calls the panel op (stock path) or,
while the runtime owns the panel, reports the rows as sent without writing
them; the frame task's own bookkeeping runs on unchanged. Only temporaries
the call would clobber anyway are used.
```

```text
Kick gate. The frame kick (0x041f703c) jumps here from its entry with
`auipc t1; jalr x0` in place of `lbu a5,1157(gp); c.beqz a5,0x041f705c;
c.addi sp,-32`, so ra is still the kick's caller. While the runtime owns
the panel the kick does nothing and reports success: no commit, so the
stock framebuffer indices stay pinned and the canvas buffer has no stock
writer. Otherwise it replays the three instructions and rejoins the kick.
Only temporaries are used, which the kick's callers do not keep.
```

```text
Input gate. The stock UI dispatcher (0x04208dd2, UI task) jumps here from
its entry with `auipc t1; jalr x0` in place of `c.addi16sp sp,-128;
c.swsp s0,120(sp); c.swsp s1,116(sp); c.swsp s3,108(sp)`, so a0 = message
id, a1 = parameter bytes, a2 = their length and ra = the dispatcher's
caller. Head/touch messages, auto-brightness and the private peer records
(notifications 0x7e28, light readings 0x7e2d) pass through glassly_input, which decides from the relevant lease whether
to consume them. Other messages replay the prologue and rejoin stock.
```

```text
Notification intake gate. The stock ANCS attribute handler (0x04273e38)
calls ancs_intake at 0x04274006 with `auipc ra; jalr ra` in place of
`jal ra,0x0428c846; li a2,0x1ca`, so a0 = the intake struct and ra =
0x0427400e. While the phone holds the relay lease the notification goes
to it and the stock intake never runs; otherwise the stock intake is
called as before. Either way the displaced `li a2,0x1ca` is replayed.
```

```text
Whitelist gate. The stock ANCS app whitelist check (0x042767d0, a0 = app
id) jumps here from its entry with `auipc t1; jalr x0` in place of
`c.addi sp,-16; c.swsp s0,8(sp); c.swsp s1,4(sp); c.swsp ra,12(sp)`.
Under the relay lease every app is allowed, so the phone's own filter
decides; otherwise the four instructions are replayed and the stock check
continues at 0x042767d8.
```

```text
Head gate. The head detector's result call in the accelerometer drain
(0x0422c7c8: `jal 0x041faeca; jal 0x04277b18`, a0 = 1 for head-up) calls
here instead. The phone hears the event first, then the stock head
callback and stillness reset run as before; returns to 0x0422c7d0.
```

```text
IMU gate. The drain's batch copy (0x0422c5e0: `jal 0x0422c3a4; lhu
a1,-556(s0)`, a0 = FIFO records, a1 = count, s0 = the drain's frame) calls
here instead. The stock copy runs first, then the batch goes to the IMU
ring; the displaced reload of the count is replayed before returning to
0x0422c5e8.
```

## runtime/nimo/glassly.h

Before `glassly_ancs_control`:

```text
Breadcrumbs (ram.h): a lane starts a stage with its command's identity and
moves through the later stages; each lane has a single writer.
Notification relay (ancs.c): the router answers 0x27 with the STATUS record;
the stock ANCS client's completed notifications reach glassly_ancs_intake
through the call hook at 0x04274006 and its whitelist check asks
glassly_ancs_leased through the hook at 0x042767d0.
```

## runtime/nimo/ram.h

```text
The runtime's fixed RAM on 1.1.5.1. GLASSLYCFW/6 carves 0x0209be74..0x0209cf74 off the
start of the only heap region (heap table entry 0x04414f5c: the region now
starts at 0x0209cf74) and widens the boot .bss clear (lui at 0x041c3b96) to
0x0209ce74. So the 4 KB block is zero after every boot, the 256 breadcrumb
bytes above it keep what the previous boot left there (the record is
trusted only behind its two magic words), and no stock code touches either.
Zero is a valid state for every block field. Also included by entry.S: keep
the offsets below in step. MIT.
```

## runtime/nimo/stock.h

```text
Stock app entry points the runtime calls (XIP addresses, app load
0x041b4020). Addresses in these notes refer to 1.1.5.1. Rebuild against another
firmware only after re-finding every one. With NIMO_HOST the same names are
plain functions and variables a host test provides.
```

Before `nimo_set_brightness_fn`:

```text
Brightness 0..32, not persisted; takes the display mutex itself. Returns the
panel op's result (0x04202646): 0 set, 1 panel down or level out of range;
3/7 when the panel has no op. The op keeps the level it set (u16 below).
```

Before `nimo_critical_enter`:

```text
Critical section: masks interrupts (csrrci mstatus, MIE) with a nesting
count; the OS wrappers the GUI task guards its own async ring with
(0x041fa74e -> 0x0200a432, 0x041fa760 -> 0x0200a45c). The core has no A
extension: shared read-modify-writes go through these, never AMOs. Keep
sections a few instructions long, with no call inside.
```

Before `NIMO_FB`:

```text
The two stock framebuffers, 75,600 bytes each (540x280 GRAY4, stride 270).
LVGL's flush, the frame task, the scroller and the clear routine write the
back one (index byte 0x020120fb); the frame commit 0x041fdb08 copies back to
front (index 0x0201198a) and is the only code that writes either index. It
runs only through the frame kick 0x041f703c, which the kick gate skips while
the runtime owns the panel. The build re-checks both claims.
```

## runtime/nimo/text.h

```text
src is [x s16][y s16][options][len][len UTF-8 bytes], the MemoMind/G2
built-in text record: y is the top of the font's line, options' low nibble
the level a full-ink pixel gets, 0x10 leaves zero pixels untouched, 0x20
inverts. Bytes 1..31 move the pen by (byte - 11) px. Kerning is not applied,
so a line is as wide as the sum of its glyph advances.

The whole string is checked first: malformed UTF-8 or a character the face
lacks returns -1 with the pixels and dirty unchanged. Glyphs are clipped to
target; the box they cover is added to dirty as one entry (the last
entry grows instead of filling the list). No allocation; user is unused.
```

## Display power on stock 1.1.6.4

Read on 2026-12-26 from the disassembly of the 1.1.6.4 Release image (db4148), after a wearer on
GLASSLYCFW/18 reported coloured streaks with nothing on the display and poor battery. Nothing in this
section has been seen on glasses.

```text
Auto-off tick 0x04284f14. Registered with the time module (0x041f57b4, ten
callback slots) and run once a second. While the display is on (0x04204f5c)
and the lit flag (gp+44, 0x02012154) is clear it counts in 0x02013554; any
other tick zeroes the count. At 3 it runs 0x04284680 through 0x042198bc,
which powers the panel off (0x04204f2a) when the generation 0x02013540 is
unchanged, the hold flag 0x02013565 is clear, the lit flag is still clear
and 0x0428439c (power transition flags 0x02013550 and 0x02013545) answers 0.
0x04284660 then asks for the static state. With the display off and the lit
flag set, the same tick posts UI message 177, a wake request.

Hold flag 0x02013565. Written only by 0x04284eea(on), called from
0x04225f44 and 0x0422610c (a stock feature, not identified). The runtime
never writes it.

Cancel 0x042843e0(reason). Adds one to the generation and zeroes the count.

Static state. 0x04284610(static) posts message 41; its handler 0x04285422
stores the state in 0x02013564 and calls 0x04200e2c(!static), the Bluetooth
policy. Presence (0x04285380) leaves the state: cancel with reason 4, then
static 0.

Wake 0x04285efa(src), wrappers 0x04286138 (src 1) and 0x04286128 (src 0).
Refused by 0x04285e78 while the critical battery blank is armed. Otherwise
cancel with reason 3, static 0 and the panel on. The src 1 wrapper has 13
callers, among them the touch path of the UI dispatcher (0x0421dcd8), the
head handler (0x042a0da8) and the relay between the arms (0x042c625a,
0x042c62d2, 0x042c6a32).

Head. The detector's result goes through the head gate to the stock
callback (pointer 0x02012940, 0x042482bc), which raises events 0x80 and
0x81; 0x04248dfe handles them with 0x042a0c54 (up) and 0x042a0dd6 (down).
A head-up with the head-up display setting on (settings byte 39) calls
presence, publishes the event and, when the display is off, the wake with
src 1. With the setting off it records the head position and returns
before any of that. The callback keeps the last four results (0x041dce10)
before it raises an event.

Head-up display setting. The setter 0x041d98ba stores a changed value in
byte 39 and calls 0x041d8a7c. The head sensor setup (0x0424bd60, called
once at boot from 0x0420a970) passes the same byte to 0x020041d4 with id
224 and logs it as "en".
```

What follows for the runtime, by reading only:

- While the runtime owns the display and the canvas is black, the lit flag stays clear and the panel
  goes off after three seconds. The stock firmware then enters its static state.
- The head gate runs the stock callback whether or not the runtime owns the display, and the Glassly
  App turns the head-up display setting on at every connect. So each head-up leaves the static state
  and powers the panel on. The panel shows the black canvas until three more seconds have passed. The
  input gate holds back only the UI message, which is not what wakes the panel.
- A touch on the arm that is not the master reaches its stock dispatcher, whose touch path also wakes.
- Not established: whether a powered panel that shows black gives off visible light, how often
  this happens in normal wear, and whether the head sensor stops sampling or reporting while the
  setting is off. The Glassly App logs `NIMO: idle display` lines with the panel state
  after a blank frame and after a head-up to answer the second.

GLASSLYCFW/19 hooks the read of the setting at 0x042a0cbe so that stock sees it as off while the
runtime owns the display; [the runtime notes](runtime.md#revision-19) describe the gate. Skipping the
stock callback in the head gate was the other option. It would leave the callback's history and the
recorded head position stale after a release.

## GUI loop on stock 1.1.6.4

Read on 2026-12-27 from the disassembly of the 1.1.6.4 Release image (db4148), to learn how often the
runtime's display timer can run. Nothing in this section has been seen on glasses.

```text
Loop 0x042196a2, in the function that starts at 0x04219662. Each pass waits
in 0x04209730(handle at 0x02012d20, 1, 6, timeout), calls 0x0424c454(0) and
starts over with no timeout while the ready byte 0x02012d3d is clear.

Queued jobs 0x04219234. Drains the ring that 0x042198bc (the runtime's
nimo_gui_post_async) fills. A non-zero return makes the next wait return
at once.

Delayed messages 0x04218be2. Walks 48 entries of 424 bytes and returns the
milliseconds until the earliest one, or -1 with none. At 8 or less the loop
skips the timer handler for this pass and waits with timeout 0.

Timer handler 0x04260c3c. It has the shape of LVGL's lv_timer_handler: it
walks the timer list at 0x020719d4, runs what is due and returns the
milliseconds until the next timer, or -1 with none. For a due timer it
stores the tick (0x04262aa4) as the last run at 0x04260d48 and only then
calls the callback at 0x04260d56. The loop reads the tick
(0x042094ec) before and after it. A run longer than 30 ms is logged once
and then counted in the record at 0x0206608c.

After the handler: 0x04218cfe(tick), 0x042172e8(tick) and 0x04206218(1),
which jumps through RAM 0x0200f908. The next wait uses the smaller of the
handler's answer and the delayed message time.
```

What follows for the runtime, by reading only:

- The loop sleeps for as long as the nearest LVGL timer allows, so a timer period shorter than the
  runtime's 10 ms would be asked for. Whether the wait can be that short depends on the system tick.
- A timer's period counts from the start of its callback, so a callback that runs longer than its
  period is due again as soon as it returns. The tests model the timer that way. An animation frame
  whose drawing and panel write take over 30 ms counts as a slow handler run in the stock record.
- Not established: what 0x04206218(1) does (a one-tick delay or a yield would both fit), the length of
  a system tick, and how long a partial panel write blocks the UI task.

GLASSLYCFW/20 keeps the 10 ms timer and corrects the frame times in the runtime instead;
[the runtime notes](runtime.md#revision-20) give the reasons.

## Power off on stock 1.1.6.4

Read on 2026-12-28 from the disassembly of the 1.1.6.4 Release image (db4148), after a wearer asked to
turn the glasses off. Nothing in this section has been seen on glasses.

```text
Phone commands. None of the 77 entries of the router table (0x043bc198)
leads to a power off.

App queue. 0x041dd1f2(module, id, data, len) posts to one first-in,
first-out queue (0x020124a4). Module 3 takes user events through
0x041dace6(event), module 10 is the power manager, module 13 takes the
messages 0x041ffe70(1, id, data, len) posts.

Power manager. State word 0x0200fb00: 0 off, 1 on, 3 restarting, 4 a second
shutdown path. 0x041e2b7e(reason) powers off. User event 1001 calls it with
reason 1 (0x041db44e); no stock code that sends 1001 was found. It answers
11 while the byte 0x0200fb12 is clear. Event 1000 (power on) clears that
byte, and a delayed message sets it after a time from the board
configuration (offset 1308), whose value was not read. With links up it
disconnects them and waits 3 s. Then 0x041e28da ends the modules and drains
the logs, wake source 6 is enabled (0x0434163a), 8 and 9 are disabled
(0x04341652), and 0x043415a0 shuts the chip down. If that returns, the
stock restarts with a note to shut down at once.
Which hardware each wake source stands for is not established.

Arms. 0x042c6d4c reads the hall sensor through the ADC: 500 mV or more
twice in a row is closed. It assumes open at boot. Closing posts message 14
(handler 0x04248676): panel off (0x04204f2a), then time, battery, settings,
key-value store and logs are saved. Opening posts message 13 (handler
0x0424897c), which resumes the logs and looks for the phone when nothing is
connected. Neither powers off, and a running chip is needed to read the
sensor.

Charger. BQ25180 at I2C 0x6a. 0x04209e9a sets bit 5 of register 9, the
shutdown that only adapter power ends. The stock uses it for an empty
battery and in the factory command at 0x04209f1e.
```

A GLASSLYCFW/18 field log from an iPhone shows a loss of power: the link dropped, and 30 s later the
status read `boot` 1 with every counter at 0, where it had read `boot` 2 before. The breadcrumbs
survive a reset, so the RAM had lost power. The log does not say what the wearer did. Closing the arms
would fit, since the stock code saves everything within a time limit when they close.
