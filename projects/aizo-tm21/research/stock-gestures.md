# AIZO TM21 gesture delivery on stock 4.17.06

**Decision, 2026-12-20. Stop cycling stock modes.** None of the six modes exposed by AIZO RING 3.2.5 produced the non-HID gesture stream Glassly needs. The replacement reproduced the failure with the Glassly setup on a working BLE link. Treat H25_017 on 4.17.06 as unverified for gesture input even if it reports touch enabled. Keep the replacement on stock firmware.

## What the two rings did

The December 16 Mac session with the first ring tested the following modes. These are observations of that unit. No mode produced a gesture on the vendor channel.

| Mode | Name | Mac observation |
| --- | --- | --- |
| 1 | Music | HID play/pause, next and previous |
| 2 | Photo | HID volume up |
| 3 | Short Video | HID pointer movement, drags and clicks |
| 4 | Reading | HID pointer movement and clicks |
| 6 | Slides | HID scroll wheel |
| 8 | Browsing | No input observed |

The December 20 test used only mode 8 on the replacement. It advertised 1812, DF31 and 5286. Service discovery found FE02, 0101 write and 010A notify. The identity reply identified AIZO H25_017 on AB2026 with firmware 4.17.06. The Mac reported ATT MTU 512. The first connection ended after authorization. The subsequent connection completed setup through Glassly’s Swift AizoSession and recorded 180 seconds after mode confirmation. The wearer reported swiping, then completing the wake and gesture check. macOS listed a TM21 HID device but did not grant access to observe its reports. The second test measured FE02 notifications directly.

| Seconds from authorization write | Token | 010A body, identity omitted | Meaning |
| ---: | --- | --- | --- |
| 0.059 | 0004 | 7070 01 … | Authorization accepted |
| 0.270 | 0005 | 8128 01 | Wake command acknowledged |
| 0.271 | 0006 | 8127 00 | Awake |
| 0.271 | 0007 | 8204 01 | Touch setting acknowledged |
| 0.272 | 0008 | 7901 01 64 | Charging, 100% |
| 0.286 | 0009 | 8203 01 08 | Enabled, Browsing |
| 21.000 | 000A | 7901 00 64 | Off charger, 100% |
| 110.743 | 000B | 8203 01 08 | Follow-up query still reports enabled, Browsing |

All eight frames passed length, direction and CRC checks. Tokens were consecutive. No 8161 frame arrived. Glassly sent 8163 01 during setup and no distinct acknowledgement for that command appeared. No mobile background test was performed. The missing packet occurs before delivery to a mobile app could be tested. The Mac client ended without entering FF12 or changing firmware.

## Decompiled Android path

The base APK is com.eiot.be.ring 3.2.5 (300205), SHA-256 `8a52f2cb826bc27efb9eead1b2d8835f4c4a8b4272556997bb063ad53117777b`. REA 6.8.0 with JADX headless 0.7.1 returned complete Java method bodies for these targets. Names below are relative to com.eiot.be.ring.

| Class and method | Finding |
| --- | --- |
| `base.n.ZHk9` | Constructs modes 1, 2, 4, 3, 6 and conditionally 8. Browsing depends on getSupportTouchBrowsingMode. |
| `ui.tabdevice.DeviceFm$setTouchMode$1$1.invokeSuspend` | Builds 8104 followed by an enable byte and mode ID. Expects 8204. |
| `view.tabSmart.DeviceSwitchView$uploadSmtSleepState$1$result$1.invokeSuspend` | Builds 8118 with 00 for wake. Expects 8128. |
| `ui.activity.TouchDiyModeAc.eventDia_delegate$lambda$2$lambda$1$lambda$0` | Updates a list item and refreshes the adapter. No BLE send in this selection callback. |
| `be.BeDataReceive.PAvDuLgust5uMtp9DPjr2mx` | 67 distinct literal command comparisons. The 81xx and 82xx cases are 8123, 8127, 8148 and 8203. 8148 handles SOS records. 8203 supplies enabled state and mode. |

JADX warned about switch ordering, so the dispatcher was cross-checked against classes2.dex with Android SDK dexdump. Its literal string comparisons include those four codes and no 8161. The app's 7161 case handles health data. The 8127 zero value maps to true in the working-state observer. The inspected touch command builders contain no 8163 stream request. These findings cover the inspected APK paths and cannot exclude undocumented commands inside the ring.

The Mira reference at revision `238c32062` explicitly consumes 8161 in `bt_aizo_ring.c`, function `aizo_notification`. Glassly at `8dbe6e25c1` uses 8203 to mark setup ready and 8161 to produce gestures. Its native sessions handle these separately. The same FE02 characteristic layout on both products does not establish identical notification behavior.

## Reproduction and limits

The [offline replay](../tests/test_live.py) uses the captured setup and battery packets with an anonymized authorization response. Run `../../.venv/bin/python tests/test_live.py` from the project after the host build. A second case supplies a corrupt synthetic frame and a valid synthetic swipe. Only the valid swipe should generate an acknowledgement.

The [stock package](README.md) is an OTA, SHA-256 `d16b0985e3b3c58e2c8ed7398d94fa47aece80c50d940479ff6bb598babaa8ec`. REA did not recognize it as an executable. The application at 0x200–0x30000 remains packed. The decompilation above is the Android software, not the AB2026 application. No firmware-level claim about every possible mode or the first unit's radio failure follows from this evidence.

For this model, require evidence of a vendor event-capable build or a verified custom implementation before claiming non-HID support. An update to a working ring would also need verified charging and board configuration and an independently demonstrated recovery path. The 1.0.7 trial failed the reconnect test. The subsequent bench builds have no hardware validation.
