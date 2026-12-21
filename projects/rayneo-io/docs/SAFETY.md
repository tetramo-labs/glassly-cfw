# SAFETY — read before flashing

**Revision 21 is experimental in Glassly 0.5.3 dev.** The stock 1.0.8.13 handler accepted its
layout in emulation. No hardware install, boot or restore has been verified.
See [v21 validation](V21.md) before planning a device test.

**Revision 20 booted after an iOS update from stock 1.0.7.22.** The phone
offered 2.0.0.0 and the glasses reported 2.0.0.12 after reboot. That version
may affect future upgrades and prevent a restore to 1.0.4.12. The stock ZIP
is unchanged. Rollback after v20 remains unverified.

**Do not use v20 or the 1.0.4.12 restore ZIP on stock 1.0.8.13.** Its OTA
handler rejected both manifests with error 5 in [offline testing](V20.md#ota-error-5-on-stock-10813).
The successful iPhone test started from 1.0.7.22.

**Historical hardware status (2026-10-09):** revisions 1 and 2 flashed over the Glassly
App's OTA flow, booted, reported `OtaValidationConfirmed` and reconnected, but
never answered the phone's QUERY. Revision 3, iterated the same day from a Mac
with the SDK harness, answers IDENT and DIAG, survives repeated queries, opens
the page and applies RESET/SHOW/HIDE; `tools/suite` is the acceptance run. The
day's findings: the registry lookup keyed on a pointer the registrar never
stores, the message handler freed a buffer the queue frees too (the glasses
reset ~10 s after every QUERY), the paired gate can never pass for a guest
link, and IDENT/PAGE kinds and the cache message modes were hex on one side and
decimal on the other. Revision 4 (animation ops, SETTLED) is built but has not been flashed; the
app bundles and gates on revision 3. Flashing is still experimental and can
brick your glasses. If a phone-side change can do what you need, do that instead.

## What is and is not verified

Verified on this machine:

* The build checks the 1.0.8.13 AP hash and verifies stock call sites and pointers.
* The v21 build changes only the AP and its manifest size and digest. The
  patched AP stays under 9,600,000 bytes with its build-info footer intact.
* The OTA archive repacks deterministically. The offline protocol suites and
  simulated ARM link and sensor checks pass.

Hardware checks still needed for v21 include installation, boot, reconnect,
IDENT, DIAG, display, input, sensor behavior and notification forwarding.

* There is **no verified recovery path**. If the glasses do not boot after
  flashing, they may not be able to accept another OTA.

## If you flash anyway

* Charge the glasses to **≥ 50 %** first. The OTA flow also refuses below 50 %.
* **Never interrupt** the flash: keep the phone next to the glasses, do not let
  either sleep, do not close the app, do not power anything off until the glasses
  reboot and reconnect and report `OtaValidationConfirmed` + `idle`.
* Keep the stock OTA matching the installed baseline. The v21 build produces
  a 1.0.8.13 stock repack. Recovery depends on a bootable device that still
  accepts OTA updates. Restoring from v21 remains unverified.

## Scope

The module adds the Glassly page (a 540×220 overlay driven by the phone over
business 0xF0) with gesture forwarding, and the ANCS relay (one retargeted
call inside the notification service; the stock popup and whitelist run as
before).
It does not touch the other stock businesses, the OTA flow, audio, or the
radio.
