# Working instructions

This repository contains the desktop flasher and the device firmware projects. Read README.md first.
Device sources and research live in projects/. Read the device README and its AGENTS.md when present.
The desktop app (desktop/, Tauri) bundles hardware-verified images from firmware/. All flashing stays in the Python
worker (glassly_flasher/): never port a write path to Rust or TypeScript, because only the worker's steps are verified
on hardware. Its look follows the Glassly App's Firmware screen.
The Glassly App reads firmware/catalog.json from `main`: a push there reaches every installed app. See firmware/README.md.
A workflow writes firmware/compatibility.json every hour from install reports. Do not edit it by hand.

## Comments

Comments are banned. `bun install && bun run comments` prints the few exceptions, and `bun run comments --fix`
deletes the rest. Rename, extract or type surprising code instead; the reason for a change goes in the commit
message. New findings about a stock firmware, its addresses or its wire formats go in
`projects/<device>/docs/firmware-notes.md`. Generated, vendored and sealed evidence files are exempt; they are
listed in `scripts/comments/config.ts`.

## Firmware changelogs

For every new CFW or Halliday module revision, add `changelogs/<project>/<revision>.md`
in the same commit and link it newest first in [the index](changelogs/README.md).
Use the folder name under `projects/` and the numeric device revision, such as
`even-g2/70.md`. Keep changes to the same revision in its existing file.

Follow the Glassly App format. Put wearer-visible changes under `## What's new`
and technical changes under `## Under the hood`. Use one short, plain-language
bullet per change with no trailing period. Use `- No changes.` for an empty section.
Wearers read `## What's new` in the Glassly App before they update, so call a feature
experimental when it is, and keep how it was tested out of that section. When adding a device
with numbered revisions, include its revision source in `tests/test_changelogs.py`
and its app name in `scripts/update_changelog.py`.

Then run `python scripts/update_changelog.py`. It writes `firmware/changelog.json`, which the app
downloads together with the firmware list.

When a revision changes what the wearer sees on the display, and it is more than a minor visual
edit, make a before and an after screenshot. The before is the previous revision, and a new screen
gets only the after. Save them as `changelogs/<project>/images/<revision>-<change>-before.png` and
`-after.png`, and link them on one indented line of their own under the bullet:

```markdown
- The battery screen now shows both lenses
  ![Before](images/74-battery-before.png) ![After](images/74-battery-after.png)
```

This repository is public, so use sample data only. Say so when a screenshot can't be made, for
example because the change shows only on real glasses.

## Git branches

Use `main` as the base branch for `glassly-cfw`. Never recreate the remote `dev` branch
or push a local branch to `origin/dev`. This rule applies only to `glassly-cfw`.

## Rules that exist because of the 2026-11-13 Gamebrick incident

A tester's Gamebrick of a previously unseen kind (new flash layout, new flash part, new factory
build) was accepted by identity checks, flashed with a fully verified write, and then never came
up again. The write was correct; the application did not run on that hardware. Nothing below may
be relaxed to get past a refusal.

- **Writes are gated on a hardware-verified allowlist, not on structural validity.** Each device
  module keeps an explicit set of unit kinds (for the Gamebrick: `(flash layout, flash part)` in
  `devices/gamebrick/layout.py::HARDWARE_VERIFIED`; for the 8BitDo controllers: the exact
  installed baseline hashes; for the Ananke: the exact bootloader, configuration, layout and
  application hashes) on which the shipped images have been flashed and seen booting. Any other
  unit gets backup and "restore own backup" only, with a message asking for the backup folder.
- **Accepting a new kind and writing to it are never one change.** The sequence is: the unit is
  backed up (backup-only modes exist for every controller); the dump is decoded and reviewed
  offline; the first flash of that kind happens on a developer-owned controller with a proven way
  back; only then is the kind added to the allowlist, in its own commit, citing the evidence.
- **Every write mode keeps the way back.** Backups are taken before any erase and the app can
  restore a controller's own earlier backup; a session's `flash-pass1.bin` is the recovery image
  of record. Never add a mode that writes without a backup.
- **Documented exception: MemoMind One.** Its stock firmware has no command to read its flash, so
  Back up records identity only. Restore sends the vendor's own 1.0.3.127 image (the one the MemoMind
  app installed on the developer's glasses, replayed byte for byte in the tests) through the same
  staged, CRC-checked OTA; this app has not yet run that path on glasses, so the first restore happens
  on the developer's pair. The identity gate admits models H001Y, H001F and H001M (one set of
  electronics in three frames) whose reported MAC is the address connected to, on any hardware, firmware or Glassly revision (the owner's call on 2026-11-16); keep
  the model and MAC checks.
- **Refusals name what was seen.** Identity refusals print the values the controller reported
  (flash part, layout, application build) so a new kind can be reviewed from the message alone.

- **Rokid Glasses** are switched off: `devices/rokid` and its tests stay, but the device is not in the
  `DEVICES` registry, so neither the app nor the command line offers it. When it is back, it installs an app over
  adb rather than firmware. `devices/rokid` gates install on
  `INSTALL_VERIFIED` build fingerprints and the launcher takeover on `TAKEOVER_VERIFIED`; both start empty. The
  `GLASSLY_FLASHER_DEVELOPER=1` override exists only for the first install on the developer's own glasses and must
  never be set by the app or documented as a user step.

Do not commit AI attribution. Keep `.gitattributes` (`firmware/** -text`): Windows checkouts
once rewrote a bundled JSON and broke its pinned hash.
