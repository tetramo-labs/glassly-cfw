# Per-eye panel power: the stock path

Scope: static analysis of stock 1.0.3.127 segment 3 (app body SHA-256 `81346c77…`), disassembled
with the pinned RISC-V objdump. No device commands. The finding is used by GLASSLYCFW/30.

## The panel-enable setter

`042ae172(mask)` is the JBD013 driver's panel enable (`jbd013_api.c`). Bits 4 and 5 of the byte at
`0x02010318` enable panel 1 (calibration "right") and panel 2 ("left"); `mask` is those two bits
shifted down (1 right, 2 left, 3 both, 0 none). When the display is awake (bit 1 clear) it sends
display-off (`042ad850(0, removed)`) to each panel it drops, cuts panel power (`042acefc(0)`) only
when no panel is left, stores the bits, then powers up (`042acefc(1)`) if none was on, sends
display-on (`042ad850(1, added)`) to each panel it adds and refreshes (`042adc2a(0)`). While the
display sleeps (bit 1 set) it only stores the bits. Every panel command goes through `042acd3c`,
which masks its panel argument with the stored bits, so the stock wake (`042ae8b6`, which sends
`042ad850(1, 3)`) and every brightness write (`042acfea`, `042acdb0`) reach only enabled panels.

`0425ffa0(mode)` wraps it in the stock display lock (`0425ec64` / `0425ea86`) and maps a mode
0 both, 1 right, 2 left, 3 none to the mask. The boot path calls it with settings key `0x5008`
(byte, 0..3, default 0; descriptor at `0x0435a570`), and `04261720(mode)` writes that key and
applies it. Service 1 command `0x2b` accepts a type-8 byte 0..3 and posts it to the UI task as
display class 0 message 140, whose global handler (`042624cc`) calls `04261720`. Whether that
handler runs while the Glassly launcher is the current app was not established: the UI dispatcher
(`04262c8e`) routes messages to the current app's callback first. The setting is persisted, so a
phone that left one eye off would leave it off across reboots.

## Brightness of a panel that comes back

A panel that is off misses brightness writes. The cached level is the u16 at `0x0201031a`;
`042adfd6()` returns it as the float `042acfea(level, mask, 1)` takes, which is how the stock
calibration load (`042ae81c`) re-applies it per panel.

## What GLASSLYCFW/30 does

Graphics mode 42 (`42, eyes`, eyes bit 0 left, bit 1 right, 1..3) takes the stock display lock,
calls `042ae172` directly (nothing is persisted, so a reboot shows both eyes), re-applies the
cached brightness to each panel it turned on while the display is awake, and releases the lock.
The raw present skips a submit for an eye whose panel is off, and a panel turned back on is sent
its whole box on the next present.

## Not established

- Which physical eye panel 1 is: "right" is the calibration label (revision 22 notes).
- That `042adc2a(0)` after a panel comes back shows the current raster on it.
- That the stock lock may be taken from the display task at any moment the graphics queue runs.
