# SAFETY — read before flashing

**Revision 20 booted after an iOS update from stock 1.0.7.22.** The phone
offered 2.0.0.0 and the glasses reported 2.0.0.12 after reboot. That version
may affect future upgrades and prevent a restore to 1.0.4.12. The stock ZIP
is unchanged. Upgrading from 1.0.8.13 and rollback are both unverified.
See the [v20 hardware check](V20.md).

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

* Every firmware address the module calls is resolved by name from the AP symbol
  table and checked byte-for-byte against the stock image (`patches/build.py`).
* Every patched byte is a verified in-place edit of known stock bytes, or the
  appended module. Only version fields change in BTH and APC1. The AP stays under the
  9,600,000-byte ceiling with the build-info footer relocated intact.
* The OTA archive repacks deterministically and the protocol codecs pass tests.

Hardware checks still needed for v20:

* IDENT and DIAG confirmed that the link answered after reboot. Check page
  rendering, Mono Display, touch and crown input separately. See the
  [remaining hook checks](HOOKS.md#remaining-checks).
* There is **no verified recovery path**. If the glasses do not boot after
  flashing, they may not be able to accept another OTA.

## If you flash anyway

* Charge the glasses to **≥ 50 %** first. The OTA flow also refuses below 50 %.
* **Never interrupt** the flash: keep the phone next to the glasses, do not let
  either sleep, do not close the app, do not power anything off until the glasses
  reboot and reconnect and report `OtaValidationConfirmed` + `idle`.
* Keep the matching stock OTA package (`rayneo-io-stock-1.0.4.12.ota.zip`,
  produced by the same build) so you can attempt to reflash stock. This is *not*
  a guaranteed recovery — it only works if the device still accepts an OTA.
* The firmware changes behavior only after the launcher is up and a Glassly
  message arrives; it allocates no state and runs no code on the boot path beyond
  the one enlarged allocation and the file-sink callback install. That is a
  deliberate risk-reduction choice, not a safety guarantee.

## Scope

The module adds the Glassly page (a 540×220 overlay driven by the phone over
business 0xF0) with gesture forwarding, and the ANCS relay (one retargeted
call inside the notification service; the stock popup and whitelist run as
before).
It does not touch the other stock businesses, the OTA flow, audio, or the
radio.
