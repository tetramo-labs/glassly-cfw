Installs the Glassly firmware on the 8BitDo Zero 2, 8BitDo Micro, IINE Gamebrick Mini, IINE Ananke Gen 2, MemoMind One and Halliday G2, or puts the official firmware back where that has been verified. The firmware is built in; nothing is downloaded while flashing.

New in 0.3.4:

- **Update mode at a glance.** While the tool waits for a controller, it now shows which buttons or switch put it in update mode, such as Pairing + B on the IINE Gamebrick Mini.

New in 0.3.3:

- **Steady light on the 8BitDo Zero 2.** The light stops blinking once the controller is connected to the Glassly App. If your Zero 2 already runs Glassly firmware, flash it again to get this, even though the tool shows the same version.

New in 0.3.2:

- **Steady step list.** A scroll bar no longer flashes next to the steps while a device is being flashed.

New in 0.3.1:

- **Device order.** The list now shows glasses first, then rings, then controllers.

New in 0.3.0:

- **New app.** The tool now looks like the Firmware screen in the Glassly App, in light and dark. Pick a device on the left, choose Glassly CFW or stock firmware, and follow each step while it flashes. The flashing itself works as before.
- **Check first.** A new Check button reads which firmware a device runs, without writing anything.
- **Install counts.** For MemoMind One and Halliday G2, the tool shows how often others have installed the chosen firmware over your version.
- **Updates.** From this version on, the tool tells you when a new version is out and can install it. Version 0.2.9 and older can't, so download this one yourself.
- **Signed for Mac.** The Mac app is signed and notarized, so it opens without the Privacy & Security step.
- **Windows and Linux.** The Windows download is now an installer, and the Linux one is an AppImage.

| Computer | Download |
| --- | --- |
| Mac with Apple silicon | `Glassly-Flash-Tool-macOS-AppleSilicon.dmg` |
| Mac with Intel | `Glassly-Flash-Tool-macOS-Intel.dmg` |
| Windows 10/11, 64-bit | `Glassly-Flash-Tool-Windows-x64.exe` |
| Linux, x86_64 | `Glassly-Flash-Tool-Linux-x86_64.AppImage` (`chmod +x` it, then run it) |

The other files are for the built-in updater. The Windows installer is not code-signed yet: choose **More info > Run anyway** if SmartScreen stops it. For Halliday G2, allow Local Network access when macOS asks; the tool joins the glasses' own Wi-Fi for a few minutes and then rejoins your usual network.

Experimental firmware: a failed flash can leave a device unusable. The new app has not flashed a real device yet; it uses the same flashing code as 0.2.9. Windows and Linux have not been tried against a real controller yet. The new 8BitDo Zero 2 build has only been tested in simulation. MemoMind One revision 32 has only been tested in simulation, and we have no report of it running on glasses yet. Revision 31 has been installed on one pair from the Glassly App. MemoMind One glasses are accepted on any official or Glassly firmware version. Halliday G2 module revision 3 runs on the developer's glasses. See the [README](https://github.com/tetramo-labs/glassly-cfw#quick-start) for the steps for each device.
