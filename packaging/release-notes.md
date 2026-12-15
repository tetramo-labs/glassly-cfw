Installs the Glassly firmware on the 8BitDo Zero 2, 8BitDo Micro, IINE Gamebrick Mini, IINE Ananke Gen 2, MemoMind One and Halliday G2, or puts the official firmware back where that has been verified. The firmware is built in; nothing is downloaded while flashing.

New in 0.2.8:

- **Halliday G2** (macOS only). Install backs up every partition, then writes the Glassly startup hook and Glassly module revision 3. Restore puts back the stock startup files from that backup. The glasses need official build 2279 (1.2.0) and at least 50% battery.
- **Run CFW test suite** button. For Halliday G2 it checks the startup hook, the Glassly strings, the boot marker, the module file and scripts, and that the module is running. It then has the module draw a test box, reads the panel back to confirm it, and hands the display back. The report is saved as `test-report.json` in the session folder.

| Computer | Download |
| --- | --- |
| Mac with Apple silicon | `Glassly-Flash-Tool-macOS-AppleSilicon.dmg` |
| Mac with Intel | `Glassly-Flash-Tool-macOS-Intel.dmg` |
| Windows 10/11, 64-bit | `Glassly-Flash-Tool-Windows-x64.exe` |
| Linux, x86_64 | `Glassly-Flash-Tool-Linux-x86_64` (`chmod +x` it, then run it) |

First launch: on macOS use **System Settings > Privacy & Security > Open Anyway**; on Windows choose **More info > Run anyway**. Neither build is code-signed yet. For Halliday G2, allow Local Network access when macOS asks; the tool joins the glasses' own Wi-Fi for a few minutes and then rejoins your usual network.

Experimental firmware: a failed flash can leave a device unusable. Windows and Linux have not been tried against a real controller yet. The MemoMind One image, Glassly revision 29, has passed the firmware's offline regression and emulator suites and has not yet been flashed on glasses; revision 28, which it adds wear state to, has. MemoMind One glasses are accepted on any official or Glassly firmware version. Halliday G2 module revision 3 runs on the developer's glasses; this is the first release that installs it from the app. See the [README](https://github.com/tetramo-labs/glassly-cfw#quick-start) for the steps for each device.
