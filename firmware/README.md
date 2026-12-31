# Firmware files

The folders hold the hardware-verified images the desktop flasher bundles.

`catalog.json` is the list of firmware the Glassly App offers. The app downloads it from the `main` branch when
glasses connect and when the firmware screen opens, so a push to `main` reaches every installed app the next time it
does either, without an app release. Nothing signs it: write access to `main` is what protects it.

## Publish a revision

1. Upload the image to the `app-assets` release under a name it has never had, with the revision in it. Files there
   are never replaced or deleted, because phones keep them by name:
   `gh release upload app-assets <file> -R tetramo-labs/glassly-cfw`
2. Edit the glasses' entry in `catalog.json`. `stat -f %z <file>` and `shasum -a 256 <file>` give the pins.
3. Run `.venv/bin/python -m unittest tests.test_firmware_catalog`.
4. Push the list only after the upload is done. The app cannot flash a file that is not on the release yet.
5. Copy the list to `mobile/modules/bluetooth-sdk/src/firmware/catalog.json` in `glassly-monorepo`. The app uses that
   copy until its first download works.

To withdraw a revision, delete its entry and push.

RayNeo iO glasses below Strix OS 1.0.8 need stock installs before the CFW. When its revision changes, change `revision`
and the number in `displayName` on those stock entries too. A test fails otherwise.

## What's new

`changelog.json` holds the title from [the index](../changelogs/README.md) and the `## What's new` bullets of every
revision, by the app's model name and newest first. The app downloads it together with the list, right before the
image, and shows the revisions between the installed and the offered one. On stock firmware it shows only the offered
one. Revisions with nothing for the wearer are left out. `scripts/update_changelog.py` writes the file from
`changelogs/`, so do not edit it by hand. A push to `main` that changes it reaches every app that reads it.

## Which versions it works on

`compatibility.json` says whether anyone has installed a file on a given version. The Glassly App reports every install
that starts, and counts it as `installed` only once the glasses reconnect on the new firmware. The `Firmware
compatibility` workflow reads the totals from the production backend every hour and commits this file, so do not edit it
by hand. It covers every file on the `app-assets` release, withdrawn revisions included.

`glasses` maps the model name to rows, one per file and version it was installed over. No row means nobody has reported.

| Field | Meaning |
| --- | --- |
| `file`, `sha256` | The file on the release. |
| `from` | The vendor version the glasses ran before, or `glassly-cfw` when they already ran a Glassly revision. |
| `installed` | How many people installed it from there and saw it start. One is enough for the app's check mark. |
| `failed` | How many people tried and never got it to start. This includes lost Bluetooth connections. |
| `good`, `bad` | How many people ran the app's test after installing it from there and called the results good or not good. The app suggests the test after every install. When `bad` is higher, the app warns before the install. |

The app lets people try a CFW on a vendor version with no row, with a stronger warning. `installsOn` still decides what
is offered at all, so leave the upper end open unless a newer version is known not to work.

## Fields

`glasses` maps the model name the app uses to its entries, in the order the app shows them.

| Field | Meaning |
| --- | --- |
| `id` | `glassly-cfw` or `stock`. A pair of glasses may match one entry of each; use `installsOn` to keep them apart. |
| `displayName` | The name in the app. |
| `version` | The vendor version the image is built on or reports. |
| `revision` | The Glassly revision, required for `glassly-cfw`. The app offers an update when it is above the installed one. On a `stock` entry it is the Glassly revision that this install leads to, for glasses that cannot take the CFW directly. |
| `file` | `name` on the release, `size` in bytes and lowercase `sha256`. The phone checks both before it writes. Only Halliday G2's `stock` has none, since removing the module needs no download. |
| `installsOn` | The vendor versions that accept the image, for example `[">=1.0.8 !=2.0.0"]`. One item must match, and an item matches when all its conditions do. A comparison covers only the numbers given, so `=2.0.0` includes 2.0.0.12. Left out, every version matches. Glasses that have not reported a version match only entries without it. |
| `channels` | The app builds that see the entry: `dev`, `beta`, `production`, `local`. Left out, all of them do. |
| `minSdkVersion` | The oldest Bluetooth SDK that can flash the image. Set it when an image needs new app code. |
| `bootedVersion` | What NIMO and MemoMind One report after the restart. Required for both. |
| `bootedHeader` | SHA-256 of the application header the MemoMind One CFW reports. Required for it. |

An app that finds one invalid entry or an unknown `schema` ignores the whole download and keeps the list it has. Add
fields freely, since older apps ignore them. Raise `schema` only when older apps must stop reading the list.

## What stays in the app

Each driver still decides how an image is written and refuses one it cannot check: the G2 brick guard, the G1 image
hash, the NIMO and MemoMind containers, the battery limits and the Halliday G2 backup. A new image format, or a guard
that needs new pins such as another stock G2 version, needs an app release.
