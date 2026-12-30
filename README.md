# Glassly Flash Tool

Glassly Flash Tool installs the Glassly firmware on supported game controllers and smart glasses so they work with the Glassly App on iOS and Android. It can also put the official firmware back, back up a device before anything is written, and check that an installed CFW works.

### Aizo TM21

Glassly CFW v133 for the Aizo TM21 is installed from the Glassly App. Leave Mira rings on their original firmware. The packaged flasher can save a stock TM21’s identity and version. There is no verified recovery path. The Glassly App offers Glassly firmware and the vendor's stock package for the ring; the stock restore has not run on a ring yet. The [development procedure](projects/aizo-tm21/README.md#development-update) covers the tested updates from 1.3.1 to 1.3.2 and from 1.3.2 to 1.3.3 on a replacement H25_017 already running Glassly firmware.

<a id="flash-a-controller"></a>

## Quick start

1. **Download the tool** from the [releases page](https://github.com/tetramo-labs/glassly-cfw/releases/latest).
   - Mac: open the Apple silicon or Intel disk image and drag the app into Applications.
   - Windows 10/11: run the 64-bit installer. If SmartScreen stops it, choose **More info > Run anyway**.
   - Linux x86_64: `chmod +x Glassly-Flash-Tool-Linux-x86_64.AppImage`, then run it.
2. **Choose your device on the left** and follow **Get it ready**: update mode and a USB data cable for a controller, Bluetooth for glasses.
3. **Choose Glassly CFW under Firmware to install and select Flash.** Keep the device connected or close by until the tool says it is done.
4. **Add the device in the Glassly App.** The tool shows what to do once it finishes.

The tool does not download firmware. Every image it installs is bundled with it. It downloads two other things from this repository: the install counts it shows for glasses, and new versions of itself, which it installs only when you select **Update and restart**. Version 0.2.9 and older can't update themselves.

See the [Glassly CFW changelogs](changelogs/README.md) for changes by device and firmware revision. Some revisions are experimental and unavailable in the Flash Tool.

## Supported devices

| Device | Connection | Runs on | Compatible models and starting firmware |
| --- | --- | --- | --- |
| 8BitDo Zero 2 | USB | Mac, Windows, Linux | YC3121 board with official firmware v1.08 |
| 8BitDo Micro | USB | Mac, Windows, Linux | Official firmware v1.05 |
| IINE Gamebrick Mini | USB | Mac, Windows, Linux | L1161 or L1162 from the supported 2025 production run, with factory firmware or the official IINE update. The tool checks your unit, and offers backup and recovery only for models it has not been verified on. |
| IINE Mini Retro Ananke Gen 2 | USB | Mac, Windows, Linux | Purple, Gray or Cream Yellow (L1254, L1255 or L1277) with official firmware V0900 |
| MemoMind One | Bluetooth | Mac, Windows, Linux | H001Y, H001F or H001M glasses with official or Glassly firmware |
| Halliday G2 | Bluetooth and Wi-Fi | Mac | Official build 2279 (1.2.0), at least 50% battery |

Windows and Linux have not been tried against a real controller yet.

## What the tool can do

- **Check the device.** Reads which firmware it runs and writes nothing. IINE controllers take longer, because the tool has to read their whole flash.
- **Install Glassly CFW.** On Halliday G2 this first backs up every partition, then writes the Glassly startup hook and Glassly module revision 3.
- **Put the stock firmware back.** Halliday G2 gets back the stock startup files from the backup made during install.

These are in the **…** menu:

- **Back up only.** Reads the device and writes nothing to it. For MemoMind One and Aizo TM21, checking already records everything a backup holds.
- **Put back this controller's backup** (Gamebrick). Writes a `flash-pass1.bin` from an earlier session.
- **Run CFW test suite** (Halliday G2). Checks the firmware already installed on the glasses.

Backups and session logs go to:

- macOS: `~/Library/Application Support/Glassly CFW Flasher/backups`
- Windows: `%LOCALAPPDATA%\Glassly CFW Flasher\backups`
- Linux: `~/.local/share/glassly-cfw-flasher/backups`

**Open backup folder** opens the folder of the last session. If something goes wrong, **Upload logs** sends that session's log to Glassly and copies a report ID to quote when you ask for help. Firmware backups are never uploaded.

## Halliday G2

Before you start:

- Charge the glasses to at least 50%.
- If the glasses are paired with the Halliday app, unpair them there, or choose **Unpair & Factory Reset** on the glasses, so they show their pairing screen. Glasses you already use with the Glassly App are ready as they are.
- Close the Halliday and Glassly apps on your phone, or switch the phone's Bluetooth off, so the glasses accept the Mac.
- When macOS asks, allow Local Network access. The tool joins the glasses' own Wi-Fi for a few minutes, then rejoins your usual network.

After the install, restart the glasses. The Glassly module starts about 45 seconds after they boot. Then add them in the Glassly App, or select **Run CFW test suite** to check the install. The test suite checks:

- the glasses' build
- the startup hook and the Glassly strings
- the boot marker
- that the module has not been switched off
- the module file and the startup scripts
- that the module is running

It then has the module draw a test box, reads the panel back to confirm the box is there, and hands the display back to the stock interface. Each result is printed in the log and saved as `test-report.json` in the session folder.

[projects/halliday-g2](projects/halliday-g2/README.md) has the research behind this, along with developer commands for things like the shell and screenshots.

## Run from source

The app in `desktop/` is a Tauri 2 window. It starts the Python worker in `glassly_flasher/`, which does all the flashing and reports back through a file of JSON lines. You need Python 3.13, [Bun](https://bun.sh) and [Rust](https://rustup.rs). Linux also needs the packages in `scripts/linux_packages.sh`.

```sh
python3.13 -m venv .venv
.venv/bin/pip install -r requirements-build.txt
.venv/bin/python scripts/build.py --worker                            # the worker the app bundles
(cd desktop && bun install && bunx tauri dev)                         # the app
.venv/bin/python -m glassly_flasher --cli zero2 backup                # a mode from the terminal
.venv/bin/python -m glassly_flasher --cli halliday test               # the CFW test suite from the terminal
.venv/bin/python -m glassly_flasher --cli halliday-g2 --help          # Halliday G2 developer commands
```

The IINE controllers need administrator rights, and so does every controller on Linux. The app asks for them when it needs them. From the terminal, use `sudo`, or an Administrator prompt on Windows. Install and restore from the terminal need `--i-accept-the-risk`.

Run the checks that CI runs:

```sh
.venv/bin/python -m pyflakes glassly_flasher tests scripts
.venv/bin/python -m unittest discover -s tests
(cd desktop && bun run lint && bun run test && cargo clippy --all-targets && cargo test)
```

The app reads its device list from `desktop/src/devices.json`. After a change to `glassly_flasher/devices/__init__.py`, write it again with `.venv/bin/python -m glassly_flasher --describe > desktop/src/devices.json`.

## Releases

`scripts/build.py` builds the download for the OS it runs on into `dist/release/`, and `scripts/smoke.py` runs the built app's worker for every device without touching any hardware. CI keeps unsigned builds of every push to `main` for a week.

The version is in `glassly_flasher/__init__.py`, `desktop/package.json` and `desktop/src-tauri/Cargo.toml`; a test keeps them equal. Pushing a tag `vX.Y.Z` that matches it makes the Release workflow build all four downloads, sign and notarize the Mac ones, write `SHA256SUMS.txt` and `latest.json`, and publish the GitHub release with `packaging/release-notes.md` as its notes. Installed copies read `latest.json` from the newest release and offer the update.

The Apple Silicon jobs, and the jobs that don't depend on the OS, run on our own Macs, kevin and bob, set up with `scripts/setup_runner.sh`. kevin has the `apple-signing` label, so it builds the signed release. Windows, Linux and Intel Mac builds use GitHub's machines. This repository is public, so a job may use our Macs only for a push to `main`, a tag, the schedule or a manual run, never for a pull request. Python there comes from uv, because Homebrew's needs the macOS it was built on.

The workflow needs these repository secrets: `APPLE_DEVELOPER_ID_P12_B64`, `APPLE_DEVELOPER_ID_P12_PASSWORD`, `ASC_API_KEY_P8_B64`, `ASC_API_KEY_ID` and `ASC_API_ISSUER_ID` for Apple, and `TAURI_SIGNING_PRIVATE_KEY` for updates. Without that last key, installed copies can't be updated.

## Repository layout

| Path | What it holds |
| --- | --- |
| `desktop/` | The Tauri app: the window in `src/`, the part that starts the worker in `src-tauri/` |
| `glassly_flasher/` | The worker, the command line and one module per device |
| `firmware/` | Bundled images, each pinned by size and SHA-256 in its folder's `manifest.json` |
| `projects/` | Device research, firmware sources and build scripts, one folder per device |
| `native/` | macOS helpers for USB (Jieli) and MemoMind One's Bluetooth link |
| `packaging/` | PyInstaller spec of the worker, icon and release notes |
| `tests/` | Unit tests, run on macOS, Windows and Linux in CI |

Read [AGENTS.md](AGENTS.md) before changing what the tool writes. Every write mode keeps a way back.
