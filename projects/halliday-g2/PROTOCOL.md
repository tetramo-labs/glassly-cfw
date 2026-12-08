# Halliday app↔glasses command catalog (Android 1.2.0, `static-1.2.0`)

Confirmed means the business, command and flags values were read from the `sendCommand*` / `_buildPacket` call sites, or from the `cmp ... #imm` switches in the `_handlePacket` listeners. Inferred means the meaning of a payload field was not fully decoded.

**Reading the tables**
- Flags are written as `0xNN`. The low nibble is the data type (0 = no payload, 1 = u8, 2 = u16, 3 = u32, 5 = length-prefixed bytes, 6 = length-prefixed string, 7 = JSON). Bits 4-5 are the message type (0 = request, 1 = ACK, 2 = NCK, 3 = IND).
- Bit 6 (0x40) is set on many requests (Wi-Fi/OTA, the JSON settings writes, BT name, CmdLanguage, CmdSetting). I did not determine what it means.
- "ACK-wait" means the app calls `sendCommandAndWaitResponse` and requires an ACK (message type 1). "fire" means `DeviceProtocolStack.sendCommand` with no wait. In `sendCommand(cmd, flags, data)` the business is hard-wired to 7 (`_buildPacket` call at 0x65e314).
- "Evidence" gives the file and the call-site address of the `sendCommand*` call. `bm/` is `services/halliday_bluetooth/business/`, `core/` is `services/halliday_bluetooth/core/`, `repo` is `modules/device/oasis_device_settings_repository.dart`, and `devsvc` is `modules/global/services/device_services/device_service.dart`.
- Listeners are registered with `addBizListener` for businesses 0, 1, 2, 3, 5 and 7 only. Businesses 4 and 6 are never used.

## Business 0: session and file upload

| Cmd | Name | Flags | Dir | Payload | Evidence |
|---|---|---|---|---|---|
| 0 | CmdVersion | 0x00 | app→gl ACK-wait | none. ACK required. | `halliday_ble_transport` `negotiateVersion` 0x7d292c. Confirmed. |
| 1 | CmdBond | 0x07 | app→gl ACK-wait | JSON, shape already in STATIC_ANALYSIS.md. NCK 24 = already bound to another phone (pp string at pp.txt line 15192). | `devsvc` 0x7b7010; `buildCmdBondPayload` 0x7d5754. Confirmed. |
| 2 | CmdUnbond (request) | 0x06 | app→gl ACK-wait | UTF-8 string, probably the bond key (inferred). | `devsvc` `_sendHallidayUnbindCmd` 0x7d2430. Confirmed. |
| 2 | CmdUnbond (IND) | 0x30 | gl→app | No payload. The app checks message type 3, data type 0 and that bits 6 and 7 are clear. It then runs its local unbind. | Listener 0x7cd254 (cmd 2, type 3) and `_shouldIgnoreDeviceUnbondInd` 0x7d4988. Confirmed. |
| 3 | Heartbeat | 0x00 | app→gl | none | `core/device_protocol_stack` `sendHeartbeat` 0x7d77c8. Confirmed. |
| 4 | CmdUploadStart | 0x07 | app→gl ACK-wait | JSON `{"filename":str,"size":int}`. The ACK carries a u16 segSize, and the app throws if the ACK length is wrong. | `bm/base_upload_manager` `_uploadStart` 0x7e0c38. Confirmed. |
| 5 | CmdUploadStop | 0x03 | app→gl ACK-wait | u32. A checksum or CRC of the content is likely, but not decoded (inferred). | 0x7e0694. Confirmed. |
| 5 | (IND) | 0x3x | gl→app | `_handleBasePacket` handles it. The meaning is not decoded. | 0x7dfc70. Unknown. |
| 6 | CmdUploadCancel | 0x01 | app→gl ACK-wait | u8 reason | 0x7e0504. Confirmed. |
| 6 | (IND) remote cancel | 0x3x | gl→app | Logged as "remote cancel ind received, reason=". It aborts the upload. | 0x7dfc70. Confirmed. |
| 7 | CmdData (upload chunk) | 0x05 | app→gl ACK-wait | Raw file bytes, in chunks of at most segSize. | 0x7e07e4. Confirmed. |

The upload manager is used only by the cheatsheet sync (`cheatsheet_device_sync_gateway` `_sendContentToDevice` 0x7dfa6c). The file name is built as `<id>_<…>.txt`, which is inferred.

## Business 1: device info, settings, dashboard, OOBE

| Cmd | Name | Flags | Dir | Payload | Evidence |
|---|---|---|---|---|---|
| 0 | CmdInfo | 0x00 | app→gl ACK-wait | The reply is JSON with keys `battery, charger, hfp, a2dp, firmware, sn, model, variant, bt_name, bt_addr, build_no` (`HallidayDeviceInfoPayload.parse` 0x7a231c). | `devsvc` `_requestDeviceInfo` 0x7a21c4; `tutorial_pairing_session` 0x82e774. Confirmed. |
| 2 | read settings by key | 0x06 | app→gl ACK-wait | Request is a UTF-8 string. The reply is JSON. Used for `disp_y` (display height 0-90). | `device_settings_manager` `readSettings` 0xbbee00. Confirmed. |
| 2 | write one setting | 0x47 | app→gl ACK-wait | JSON `{"timezone":…}` (`setTimeZone` 0xbfa748) or `{"disp_y":int 0-90}` (`setDisplayHeight` 0x8f52fc). The type of the timezone value is unknown. | `_sendSettingsNow` 0x82cfd8 (generic writer, flags 0x47). Confirmed. |
| 8 | CmdStatus (IND) | type 3, JSON | gl→app | JSON `{battery, charger, hfp, a2dp}` (`HallidayDeviceStatusPayload`). | Handler closure 0x7bbde0 (biz-1 listener registered at 0x7bbdb8, cmd 8, type 3). Confirmed. |
| 9 | CmdBtName | 0x46 | app→gl ACK-wait | UTF-8 name string | `repo` closure 0xa8be1c, call 0xa8bf88. Confirmed. |
| 16 | Daily weather | 0x05 | app→gl ACK-wait | protobuf `WeatherForecast` | `daily_weather_strategy` `pushToDevice` 0xc900d4. Confirmed. |
| 17 | CmdSound | 0x47 | both | JSON `{"sound":{"sound_msg":int,"sound_interact":int}}` | `writeRingtoneVolume` 0xa859ec. Confirmed. |
| 18 | CmdDisplay | 0x47 | both | JSON `{"wakeup":{"head_up_wake","head_up_angle","head_down_angle","screen_timeout"}}` | `writeDisplaySettingsPatch` 0x8f9ddc. Confirmed. |
| 19 | CmdTimeFormat | 0x47 | both | JSON `{"timedate":{"date_fmt","time_fmt"}}` | 0x8f2ad8. Confirmed. |
| 20 | CmdNotify | 0x47 | both | JSON `{"notify":{"enable":0/1}}` | `writeNotifySettings` 0x9a8460. Confirmed. |
| 21 | (IND only) | 0x3x | gl→app | Accepted as a settings-patch IND. No writer exists, and the meaning is not found. | `_supportsIndCommand` 0x650f90. Unknown. |
| 22 | OOBE start | 0x06 | app→gl ACK-wait | UTF-8 string | `tutorial_oobe_repository` 0x9d0690. Confirmed. |
| 23 | OOBE finish | 0x06 | app→gl ACK-wait | UTF-8 string `"oobe"` | 0x9d15b8. Confirmed. |
| 24 | OOBE cancel | 0x01 | app→gl ACK-wait | u8 | 0x9d0ea0. Confirmed. |
| 25 | OOBE report (IND) | type 3, string | gl→app | UTF-8, passed to `handleOobeReport`. The content is not decoded. | 0x64e79c. Confirmed (routing). |
| 26 | CmdCenter | 0x47 | both | JSON with `autoBrightness, brightness, dndMode, stealthMode, volume, headphonesMode, lowPowerMode`. The app's `isPowerSaving` maps to `lowPowerMode`. | `setCenterSettingsWithResult` 0x82c788 (calls `_enqueueSettingWrite` with cmd 26). Confirmed. |
| 27 | Dashboard config save | 0x05 | app→gl ACK-wait | protobuf `DashboardConfig` | `dashboard_device_sync_gateway` `saveConfig` 0x8e49e0. Confirmed. |
| 28 | Dashboard config read | 0x00 | app→gl ACK-wait | none. The reply is a `DashboardConfig`. | `readConfig` 0xbb9a64. Confirmed. |
| 29 | Calendar | 0x05 | app→gl ACK-wait | protobuf `CalendarEvents` | `syncCalendar` 0x6129f4. Confirmed. |
| 30 | Dashboard cheatsheet (legacy) | 0x05 | app→gl ACK-wait | protobuf `DashboardCheatsheet` | `pushCheatsheet` 0x7deb7c. Confirmed. |
| 31 | CmdSettingsSync | 0x00 | app→gl ACK-wait | The request has no payload. The reply is a `DeviceSettingsPatch` JSON, applied with `_applyConfirmedSettingsPatch`. | `devsvc` `_syncDeviceSettingsAfterHandshake` 0x7e5bc8. Confirmed. |

Settings INDs (type 3) are accepted for biz 1 cmds 17-21 and 26, and routed to `DeviceSettingsPatch` via `_handlePacket` 0x64e33c. Cmd 25 is handled separately as the OOBE report.

`DeviceSettingsPatch` JSON top-level keys (`device_patch.dart` `_$DeviceSettingsPatchFromJson`): `sound, wakeup, timedate, notify, lang, muteMode, stealthMode, autoBrightness, dndMode, volume, brightness, headphonesMode, wear_detect, selected_action, vad_enable, device_bt_name, lowPowerMode, weather_fmt, scheduled_poweroff, auto_poweroff`. Sub-object keys: `auto_poweroff{enable}`, `scheduled_poweroff{enable, minute_of_day}`, `lang{lang}`.

Enum numeric values (action button, weather format, time format, etc.) were not extracted.

## Business 2: OTA

| Cmd | Name | Flags | Dir | Payload | Evidence |
|---|---|---|---|---|---|
| 0 | CmdOtaStart | 0x46 | app→gl ACK-wait | File name string such as `ota_2279.zip`. The ACK is JSON with keys including `transport` (wifi/ble) and `cause` (`parseCmdStartAckInfo` 0x919f0c). | `bm/halliday_ota_transfer_manager` 0x919e60. Confirmed. |
| 1 | CmdOtaStop (finish) | 0x43 | app→gl ACK-wait | u32 CRC32, big-endian | `halliday_ota_wifi_manager` `requestOtaStop` 0x91789c. Confirmed. |
| 2 | CmdOtaCancel | 0x41 | app→gl ACK-wait | u8 | 0x917e54. Confirmed. |
| 2 | (IND) | type 3, data type 1 | gl→app | u8, handled in `_handleOtaPacket`. It is probably a device-side cancel or reason code (inferred). | 0x651190. Partly confirmed. |
| 3 | CmdOtaProgress | 0x43 | app→gl ACK-wait | u32 progress | `sendOtaProgress` 0x91d954. Confirmed. |
| 4 | CmdOtaData (BLE path) | 0x45 | app→gl ACK-wait | Bytes over BLE big-data segments. | `sendOtaDataByBigData` 0x93a258. Confirmed. |
| 6 | OTA status (IND) | type 3, u8 | gl→app | 0 = rebooting, 1 = success, 2 = failed. Other values count as failure. | `_handleOtaPacket` 0x651190; `_handleOtaStatusNotify` 0x9b29b0. Confirmed. |

## Business 3: Wi-Fi AP and FTP

| Cmd | Name | Flags | Dir | Payload | Evidence |
|---|---|---|---|---|---|
| 0 | CmdWifiStatus | 0x00 | app→gl | The reply is JSON with `state` and a failure `cause`. | `requestWifiStatus` 0x937b98. Confirmed. |
| 1 | CmdWifiStart | 0x40 | app→gl | none | `requestWifiAP` 0x940bcc. Confirmed. |
| 2 | CmdWifiStop | 0x40 | app→gl | none | 0x918034. Confirmed. |
| 3 | AP parameters (IND) | type 3, JSON | gl→app | `ssid` (fallback `ap_ssid`) and `pwd` (fallback `passwd` / `password`). | Log strings in `firmware_upgrade_logic` ("等待设备下发 AP 参数(0x03)", "解析 WiFi 参数"). Command number and key names confirmed from strings. |
| 5 | CmdWifiFtpStart | 0x46 | app→gl | The payload is the scene string (`ota`, per STATIC_ANALYSIS.md). The reply carries `ip`, `port`, `ftp_user` (or `user` / `username`) and `password`. | `requestFtpServer` 0x9296c0, "send CmdFtpStart(0x05) withScenePayload=". Confirmed. |
| 6 | CmdWifiFtpStop | 0x40 | app→gl | none | 0x91820c. Confirmed. |

## Business 5: custom features

| Cmd | Name | Flags | Dir | Payload | Evidence |
|---|---|---|---|---|---|
| 16 | cheatsheet SyncHello | 0x05 | app→gl ACK-wait | Encoded short device id string plus version bytes. The ACK is 6 bytes, `deviceVersion` and `appVersion`. | `cheatsheet_device_sync_gateway` `syncHello` 0x7e481c. Confirmed. |
| 17 | cheatsheet settings | 0x05 | app→gl ACK-wait | protobuf `CheatsheetSettingsRequest` | 0x8dbd5c. Confirmed. |
| 18 | cheatsheet manifest get | 0x05 | app→gl ACK-wait | protobuf `CheatsheetManifestGetRequest`. The ACK is `CheatsheetManifestGetAck`. | 0x7e4334. Confirmed. |
| 19 | cheatsheet sync begin | 0x05 | app→gl ACK-wait | protobuf `CheatsheetSyncRequest{count,totalLength}` | 0x7e105c. Confirmed. |
| 20 | cheatsheet item upsert | 0x05 | app→gl ACK-wait | protobuf `CheatsheetItemMetaRequest` | 0x7df764. Confirmed. |
| 21 | cheatsheet item delete | 0x05 | app→gl ACK-wait | protobuf `CheatsheetItemDeleteRequest{slotId}` | 0x7df15c. Confirmed. |
| 22 | cheatsheet sync end | 0x00 | app→gl ACK-wait | none (the `flag: 0` argument) | 0x7dd380. Confirmed. |
| 23 | CmdScheduledPowerOff | 0x05 | app→gl ACK-wait | 3 bytes: `[enable, minuteOfDay>>8, minuteOfDay&0xff]` | `repo` 0x8f13ac. Confirmed. |
| 24 | CmdAutoPowerOff | 0x05 | app→gl ACK-wait | 1 byte, enable | 0x8f199c. Confirmed. |
| 25 | Hourly weather | 0x05 | app→gl ACK-wait | protobuf. `WeatherForecast2` is likely, since it is the only hourly message in `weather.pb.dart` (inferred). | `hourly_weather_strategy` 0xc909cc. Confirmed (number). |
| 26 | Track event (IND) | type 3 | gl→app | protobuf `DeviceTrackEvent{eventId int32, payload string}`. It is forwarded to `TrackService.trackEvent` as telemetry. | `halliday_custom_biz_manager` `_handlePacket` 0x62b9d4 and `_handleTrackEvent` 0x63a7a4. Confirmed. |
| 28 | Push-app added (IND) | type 3 | gl→app | protobuf `NotificationAppAdded{bundleId, appName}`. The phone adds the app to its notification allow-list. | `handlePushApp` 0x62bea8. Confirmed. |
| 29 | Notification push | 0x05 | app→gl ACK-wait | protobuf `NotificationMessageUpdate{packageName, id, title, text, removed, timestamp, appName}` | `notification_device_gateway` `pushNotification` 0x692078. Confirmed. |
| 30 | CmdRaiseToWakeAngle | 0x05 | app→gl ACK-wait | 2 bytes: `[head_up_angle, head_down_angle]` | `repo` 0x8f6de8, `encodeRaiseToWakeAnglePayload` 0x8f719c. Confirmed. |
| 31 | Level calibration | 0x00 | app→gl ACK-wait | none | `requestLevelCalibration` 0x8f8690. Confirmed. |
| 31 | Calibration result (IND) | type 3, u8 | gl→app | A result code, `fromCode`. | `_handleLevelCalibrationResult` 0x62bba0. Confirmed. |

## Business 7: AI, translation, meeting, and AI-switch settings

| Cmd | Name | Flags | Dir | Payload | Evidence |
|---|---|---|---|---|---|
| 0 | CmdStart | 0x01 | app→gl ACK-wait | u8 scene | `bm/halliday_ai_audio_manager` `startVoiceAssistant` 0x7bfc1c. Confirmed. |
| 0 | CmdStart (IND) | type 3, u32 | gl→app | 4 bytes, big-endian, split into scene / result / extension fields. Exact byte positions not decoded. | `_handleAiStart` 0x6669d0; `_parseAiU32IndValue` 0x6667b0. Confirmed. |
| 1 | CmdStop | 0x00 | app→gl ACK-wait | none | 0x7c6604. Confirmed. |
| 1 | CmdStop (IND) | type 3, u32 | gl→app | Scene, cause and extension. | `_handleAiStop` 0x6539d4. Confirmed. |
| 2 | CmdData (control) | 0x41 | app→gl ACK-wait | u8 enable/disable of audio streaming | `_setVoiceDataTransfer` 0x687a04. Confirmed. |
| 2 | CmdData (IND) | type 3 | gl→app | Audio frames. They go to `MeetingFlowInMeetingService.handleDeviceAudio` or `HeyHallidayService.handleDeviceAudio` depending on the scene. The app has Opus decoder strings, so the codec is Opus (inferred). | `_handleAiData` 0x653450. Confirmed (routing). |
| 3 | CmdRequest (text) | IND 0x36 | both | UTF-8 text, the user's side. The app sends it with `sendRequestText`. The glasses also send it, and the app invokes a callback with the decoded text. | `_sendTextInd` 0xd42140; `sendRequestText` 0xd421f4; receive in `_handlePacket` 0x6515a8. Confirmed. |
| 4 | CmdResponse (text) | IND 0x36 | both | UTF-8 text, the AI or translation side. Same mechanism as cmd 3. | `sendResponseText` 0xd42074. Confirmed. |
| 5 | CmdNetwork | IND 0x31 | app→gl | u8 network state. Sent in the handshake and on connectivity changes. | `sendNetworkStatusCompat` 0x7d55d4. Confirmed. |
| 6 | CmdLanguage "from" | 0x00 query / 0x46 set | both | The payload is a language-code string (`protocols/device_protocol_language_codes`). Older firmware (version code 9 or 10 per the code path) answers a combined "from,to" string. The glasses also send a from-language IND. | `translation_config_device_gateway` 0x9c9528 (set), 0x7cc9fc (query), compat query 0x7cc788; IND `handleFromLanguageInd`. Confirmed. |
| 7 | CmdLanguage "to" | same | both | Same as cmd 6, for the target language. | Same file. Confirmed. |
| 8 | CmdSetting show-original-text | 0x41 set / 0x00 query | both | u8 | `_sendSetting` 0x7c6114; `_querySetting` 0x7dbb8c; IND `handleShowOriginTextsInd`. Confirmed. |
| 10 | translation runtime status | 0x01 | app→gl fire | u8 status | `translation_device_gateway` `_sendRuntimeStatus` 0x7be5bc. Confirmed. |
| 12 | meeting device command (IND) | type 3 | gl→app | Routed to `MeetingFlowInMeetingService.handleDeviceCommand`. The mixin body is not in the dump, so the payload is unknown. | `_handlePacket` 0x6515a8. Confirmed (routing only). |
| 14 | meeting config | 0x05 | app→gl ACK-wait | protobuf `MeetingConfig` | `meeting_flow_device_gateway` `saveConfig` 0x7dbff0. Confirmed. |
| 15 | meeting progress | 0x01 | app→gl fire | u8. Observed values 101, 102, -127 (inferred meaning). | 0x665e80. Confirmed (command number). |
| 16 | meeting captions | 0x05 | app→gl fire | protobuf `MeetingCaption{speakerId, speakerName, content}` | call 0x68d58c. Confirmed. |
| 17 | quick research | 0x05 | app→gl fire | protobuf `QuickResearch2{items[question,result]}` | 0x68c2f4. Confirmed. |
| 18 | quick summary | 0x05 | app→gl fire | protobuf `MeetingSimpleBody{title, content}` | 0x68bee0. Confirmed. |
| 19 | meeting card | 0x05 | app→gl fire | protobuf `MeetingCard{type enum, body}`. One command carries open-item checker, commitment check, thread tracker and decision confirmation, distinguished by the card type. | 0x68c7f4 and others. Confirmed. |
| 20 | silence timeout | 0x05 | app→gl fire | protobuf `SilenceTimeout{timeout, action}` | 0x68b83c. Confirmed. |
| 21 | action error | 0x05 | app→gl fire | protobuf `ActionError{code enum}` | 0x68af00. Confirmed. |
| 22 | Hey Halliday device command (IND) | type 3 | gl→app | `payload[0]` is a sub-command. Value 0 calls `_requestRecognize`, which is the glasses' AI-trigger path. Other values are logged as unknown sub-commands. | `hey_halliday_service` `handleDeviceCommand` 0x651834. Confirmed. |
| 23 | Hey Halliday progress | 0x01 | app→gl fire | u8 | `hey_halliday_device_gateway` `sendProgress` 0x65e644. Confirmed. |
| 24 | Hey Halliday ASR result | 0x05 | app→gl fire | protobuf `VoiceAssistantAsrEvent{status int32, text}` | `_sendAsrResult` 0x686f58. Confirmed. |
| 25 | Hey Halliday AI result | 0x05 | app→gl fire | protobuf `VoiceAssistantAiEvent{question, answer}` | `_sendAiResult` 0x686bb8. Confirmed. |
| 26 | meeting time-limit warning | 0x05 | app→gl fire | protobuf `TimeLimitWarning{timeout}` | 0x68b5dc. Confirmed. |
| 28 | CmdVoiceWakeWord | 0x01 / IND | both | u8 switch. Probably the `vad_enable` JSON key (inferred). | `repo` `_writeAiSwitchSetting` 0x8fba20 called with 28; IND `_handleAiSettingInd` 0x650b0c. Confirmed. |
| 29 | CmdWearableDetection | 0x01 / IND | both | u8 switch. Probably `wear_detect` (inferred). | `_writeAiSwitchSetting` called with 29. Confirmed. |
| 30 | CmdActionButton | 0x01 / IND | both | u8 action code. Probably `selected_action` (inferred). | `repo` 0x8edf3c. Confirmed. |
| 31 | CmdWeatherFormat | 0x01 / IND | both | u8. Probably `weather_fmt` (inferred). | `repo` 0x8f38a8. Confirmed. |

AI-manager IND dispatch for biz 7 is: cmds 0, 1, 2 (start, stop, data), 3, 4 (text callbacks), 6, 7, 8 (translation config), 12 and 22 (device commands). Settings INDs 28-31 go to the `DeviceSettingsManager`.

Protobuf field tag maps for every message were extracted from `proto/**/*.pb.dart`. Examples:
- `DashboardConfig`: 2 moduleScheduleEnabled, 3 moduleDesknoteEnabled, 4 featureScheduleEnabled, 5 featureWeatherEnabled, 6 featureCheatsheetEnabled, 7 desknote, plus a layout enum.
- `CheatsheetItemMetaRequest`: slotId, revision, modifiedAtMs, title, autoScroll, speed, updateFlags, contentLength.
- `CheatsheetSettingsRequest`: progressEnabled, progressMode, timerEnabled.

## Glasses→app indications the app handles

| Indication | Business / cmd |
|---|---|
| Unbond | 0 / 2 |
| Battery, charger, HFP and A2DP status (`CmdStatus`) | 1 / 8 |
| Settings changed on the glasses | 1 / 17-21, 26 |
| OOBE report | 1 / 25 |
| OTA status and device-initiated OTA cancel | 2 / 6, 2 / 2 |
| AP parameters, FTP-ready, Wi-Fi status | 3 / 3, 3 / 5, 3 / 0 |
| Track/telemetry event | 5 / 26 |
| Notification app added | 5 / 28 |
| Level calibration result | 5 / 31 |
| AI session start and stop | 7 / 0, 7 / 1 |
| Microphone audio | 7 / 2 |
| Glasses-originated request and response text | 7 / 3, 7 / 4 |
| Language and show-original changes | 7 / 6, 7 / 7, 7 / 8 |
| Meeting device command | 7 / 12 |
| Hey Halliday trigger | 7 / 22 |
| Voice wake word, wearable detection, action button and weather format changes | 7 / 28-31 |
| Remote upload cancel | 0 / 6 |

I found no dedicated touch, button, head-gesture or raw wear-state event commands. The nearest equivalents are the settings and status INDs above, the track event (5 / 26), and the Hey Halliday and meeting device commands (7 / 22 and 7 / 12). Any wearer-gesture signalling may be carried inside those or inside track-event payloads, which I did not fully decode.

## How each user-facing feature reaches the glasses

All paths below are over the single BLE GATT service unless stated.

- **Phone notifications**: Android listener → `NotificationMessageUpdate` protobuf, sent as biz 5 / cmd 29, flags 0x05, ACK-wait. There is no Wi-Fi involved.
- **Teleprompter / cheatsheets**: metadata and control go as biz 5 cmds 16-22 (protobuf). The note body is uploaded over BLE as a `.txt` file using the biz 0 upload commands (cmds 4-7, segmented by the ACKed segSize). The `autoScroll`, `speed`, `progressMode` and `timerEnabled` fields are the teleprompter controls. A legacy single-note path exists at biz 1 / 30.
- **Translation**: the phone sends CmdStart (7 / 0) with the scene byte, then CmdLanguage (7 / 6 and 7 / 7) and CmdSetting (7 / 8), then CmdData(enable) (7 / 2). Glasses microphone audio arrives as 7 / 2 INDs (probably Opus) and the phone relays it to its server over a WebSocket. Results go back as text INDs: the source text as 7 / 3 and the translation as 7 / 4. Runtime status is 7 / 10 and network status is 7 / 5.
- **AI assistant (Hey Halliday)**: the trigger is the glasses' 7 / 22 IND with sub-command 0. The same recording path as translation then runs. Results are sent as ASR protobuf (7 / 24) and AI protobuf (7 / 25), plus progress (7 / 23). The question and answer text can also go as 7 / 3 and 7 / 4.
- **Meetings**: biz 7 cmds 14-21 and 26, all protobuf (config, progress, captions, quick research, summary, cards, warnings).
- **Weather**: daily forecast as biz 1 / 16 and hourly forecast as biz 5 / 25, both protobuf, ACK-wait. Unit format is biz 7 / 31.
- **Calendar and dashboard**: biz 1 cmds 27-30 (protobuf), including the `desknote` string in `DashboardConfig`.
- **Text display**: there is no generic "show text" command. The text-bearing paths are the dashboard desknote, the cheatsheet, meeting captions and cards, the 7 / 3 and 7 / 4 text INDs, and notifications.
- **Navigation**: I found no navigation command, protobuf or module in the app.
- **Settings**: biz 1 (JSON) and biz 5 / 7 (small scalar payloads), as listed above.
- **OTA**: biz 2 start, then biz 3 Wi-Fi AP and FTP start. The phone joins the glasses' AP using Android `WifiNetworkSpecifier` and uploads over passive FTP. Finalize is biz 2 / 1. The BLE fallback is 2 / 4 with big-data segmentation. Only the OTA flow uses Wi-Fi/FTP. Everything above uses BLE only.

## Other transports and UUIDs

| Transport | UUIDs | Evidence |
|---|---|---|
| BLE GATT, the only one used for the command set | Service `04000400-0000-1000-8000-009078563412`, notify `05000500-0000-1000-8000-009178563412`, write `06000600-0000-1000-8000-009278563412`. Only these three appear in `pp.txt`. | pp lines 9546, 9547, 13515, 37749 |
| Classic Bluetooth RFCOMM (SPP) | UUID `88888888-8888-8888-8888-888888888888`, in the `HallidaySppPlugin` method channel `com.halliday.spp/plugin`. The Java code (`u7/*`) calls `createBond` and uses the PBAP profile proxy. Connect, disconnect and `isConnected` calls appear in `halliday_ble_service`. The socket only reads (`getInputStream` in `u7/e.java`); I found no writes. Data goes to Dart as `onBlueSppData`. It is also disconnected before OTA ("official OTA preflight disconnect SPP"). | `jadx/sources/u7/f.java` line 254, `u7/g.java`, `u7/e.java` line 75 |
| Classic BT audio profiles | A2DP and HFP state are reported in the status JSON. The `headphonesMode` setting and the `classicBtMac` (from `bt_addr`) drive an Android-side sync. | pp.txt lines 9832, 15233 |
| Wi-Fi AP + FTP | OTA only. | `halliday_ota_wifi_manager` |

Packet framing details beyond STATIC_ANALYSIS.md:
- A payload of 64 KiB or more goes through `sendBigData` (`core/device_big_data_assembler` 0x623e20). It sends a 12-byte header packet carrying seg_size and total_size, then segments, each ACKed, with retries and a 300 ms retry delay. The threshold is read from `cmp #0x10, lsl #12` at 0x614374 (inferred as 65,536 bytes).
- The stack has an OTA isolation guard (closure at 0x68f4c0) that blocks non-OTA commands during an update.

## Unknowns

- What bit 6 (0x40) of the flags byte means.
- Biz 1 cmd 21 (accepted as an IND, no writer). Biz 0 cmd 5 IND payload. Any other biz 1 cmds in 1-7 and 10-15, and unused cmds in biz 5 and 7 (such as 9, 11, 13, 27).
- The translation scene id. Known scene values are 1 (Hey Halliday) and 0x10 (meeting), read from `_handleAiStart` and `_handleAiStop` branches. The byte layout inside the u32 start/stop INDs is also not decoded.
- Biz 7 / 12 (meeting device command): the mixin body is stripped from the dump, so the payload is unknown. Biz 7 / 22 sub-commands other than 0.
- The content of OOBE report INDs, the Wi-Fi status JSON keys in full, and numeric values of enums. The latter cover the settings enums in `core/device_setting_values.dart` and the `proto/*/*.pbenum.dart` files (`MeetingCardType`, `ActionErrorCode`, `MeetingLongHoldAction`, `DashboardLayout`).
- Whether the unbond request payload is the bond key.
- Whether any data is exchanged over the SPP socket beyond what reaches `onBlueSppData`, and how the Dart side uses it.
- Why OTA with modified images fails on the device (already noted in STATIC_ANALYSIS.md).

No files were modified. Nothing was written to the scratchpad; all findings were derived by reading the asm output in-process.

## Checked on glasses, 2026-12-07

Sent from the Mac link (`glassly_flasher/devices/halliday_link.py`) to the development pair on build 2279. Each write was read back and then restored; the final settings sync equalled the first.

| Request | Result |
|---|---|
| 1/31 settings sync, flags 0x00 | Acknowledged with the full settings JSON: `stealthMode, autoBrightness, lowPowerMode, dndMode, volume, brightness, headphonesMode, notify{enable}, lang{lang}, timedate{time_fmt,date_fmt}, wakeup{head_up_wake,head_up_angle,head_down_angle,screen_timeout}, sound{sound_msg,sound_interact}, selected_action, vad_enable, wear_detect, weather_fmt, scheduled_poweroff{enable,minute_of_day}, auto_poweroff{enable}`. |
| 1/0 device info | Also carries `charger, variant, bt_addr, bt_status, a2dp, hfp, emmc_fw_version, time, backlight`. |
| 1/26 `{"brightness":N}`, flags 0x47 | Acknowledged (flags 0x57) with the stored value. The firmware stores any number without clamping (11, 100 and 255 for -1 all read back); the default is 5, so 0 to 10 is assumed to be the real range. |
| 1/26 `{"autoBrightness":1}` | Read back 1; the acknowledgement also carries `brightness`. |
| 1/26 `{"dndMode":1}` | Read back 1. |
| 5/30 two bytes `[head_up_angle, head_down_angle]`, flags 0x05 | 25, 60, 61 and 90 read back in `wakeup.head_up_angle`; 0 is refused with code 0x0f. |
| 1/18 `{"wakeup":{"head_up_wake":1}}`, flags 0x47 | Read back 1. |
| 7/29 one byte, flags 0x01 | `wear_detect` read back 0, then 1. |
| 1/2 `{"disp_y":N}`, flags 0x47, read with 1/2 flags 0x06 and the string `disp_y` | 10, 90, 91 and -5 all read back: not clamped by the firmware. |
| 1/28 dashboard config read | Acknowledged with protobuf `08 01 18 01 28 01`. |
| 5/29 `NotificationMessageUpdate` | Acknowledged with an empty acknowledgement. Tags from `proto/notification/notification.pb.dart`: 1 packageName, 2 id, 3 title, 4 text, 5 removed, 7 timestamp, 8 appName. The display was asleep, so the notification was not seen on screen. |

Indications seen without asking: 5/26 track events (protobuf with an event id and a JSON string such as `{"local_time":…,"event":"enter_s1"}`, a boot record with `boot_trigger`, and a daily settings snapshot), and 1/17 sound settings twice while `dndMode` was toggled.

Later the same day:

| Request | Result |
|---|---|
| 1/2 read `status_filter` | 34688 (0x8780), the default the firmware image gives. |
| 1/2 `{"status_filter":34703}`, flags 0x47 | Acknowledged and read back; restored to 34688. Per the image (`DETAILS.md`), bits 0 to 3 make the glasses send touch and key events as 1/8 status indications. No event has been seen yet: nobody pressed a button during the check. |
| 7/0 scene 0x11 (translation) | Acknowledged; start indication `00 00 11 01`. Text sent as 7/3 and 7/4 indications drew nothing, but the display was off (framebuffer all black) for the whole check. |
| 7/0 scene 0x01, then 7/24, 7/25 and 7/4 | Acknowledged; nothing drawn (display on, home screen unchanged). The image says these are accepted only after the assistant is triggered on the glasses. |
| 5/29 notification, wear detection off | Drawn: a popup with an icon chosen from the package (WhatsApp, Messages, generic), the title, the app name and the text wrapped to three lines. Seen for `com.whatsapp`, `com.google.android.apps.messaging` and an unknown package. Captures in `captures/` are not kept; the check was read from /dev/fb0. |
| 5/29 notification, wear detection on, glasses on a desk | Acknowledged, nothing drawn and the display stays off. |
| 7/0 scene 0x10, then 7/2 `01` (flags 0x41) | Microphone stream: 7/2 indications of 480 bytes, each two 240-byte Opus packets (TOC 0x5f: SILK wideband, 60 ms, stereo, padded CBR, 32 kbit/s). libopus at 16 kHz and 2 channels decodes every packet (960 samples). Scenes 0x01 and 0x11 stream the same way. The decoded level stayed near silence (about -83 dBFS) even while the Mac spoke, with the glasses on a desk and wear detection switched off, so real speech is not confirmed. Capture: `captures/mic-scene11-20261207.bin`. |
| 7/6 and 7/7 language query | Both answer `en-US`. |
