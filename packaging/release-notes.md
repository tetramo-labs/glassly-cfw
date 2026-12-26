Installs the Glassly firmware on the 8BitDo Zero 2, 8BitDo Micro, IINE Gamebrick Mini, IINE Ananke Gen 2, MemoMind One and Halliday G2, or puts the official firmware back where that has been verified. The firmware is built in; nothing is downloaded while flashing.

New in 0.2.9:

- **MemoMind One** now gets Glassly revision 32, the same as in the Glassly App. Coming from revision 29, it adds the glasses' microphone on iPhone, nods, head shakes and head turns as controls, "Hey Memo", and showing content in one eye only. The dashboard should open right away even after a while; that needs an app version newer than 0.5.6.
- **Aizo TM21**: the tool can record the ring's identity and firmware version. It can't install or restore ring firmware; use the Glassly App to install it.

| Computer | Download |
| --- | --- |
| Mac with Apple silicon | `Glassly-Flash-Tool-macOS-AppleSilicon.dmg` |
| Mac with Intel | `Glassly-Flash-Tool-macOS-Intel.dmg` |
| Windows 10/11, 64-bit | `Glassly-Flash-Tool-Windows-x64.exe` |
| Linux, x86_64 | `Glassly-Flash-Tool-Linux-x86_64` (`chmod +x` it, then run it) |

First launch: on macOS use **System Settings > Privacy & Security > Open Anyway**; on Windows choose **More info > Run anyway**. Neither build is code-signed yet. For Halliday G2, allow Local Network access when macOS asks; the tool joins the glasses' own Wi-Fi for a few minutes and then rejoins your usual network.

Experimental firmware: a failed flash can leave a device unusable. Windows and Linux have not been tried against a real controller yet. MemoMind One revision 32 has only been tested in simulation, and we have no report of it running on glasses yet. Revision 31 has been installed on one pair from the Glassly App. MemoMind One glasses are accepted on any official or Glassly firmware version. Halliday G2 module revision 3 runs on the developer's glasses. See the [README](https://github.com/tetramo-labs/glassly-cfw#quick-start) for the steps for each device.
