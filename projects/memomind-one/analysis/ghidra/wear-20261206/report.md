# Wear state: where the stock firmware keeps it

Scope: static analysis of stock 1.0.3.127 segment 3 (app image), read-only Ghidra exports in this
folder. No device commands. The finding is used by GLASSLYCFW/29.

## The setting

Service 1 command `0x10` (handler `042e88ea`, branch `param_1 == 0x10`) takes one type-8 byte,
accepts 0 or 1 and writes settings key `0x5204` through the byte setter `0422aefc`; the reply is
STATUS0 on success. The status query (service 1 command 6) prints the same key as `wear_det`
(twelfth field of the format string at `0439221c`; its getter call is `0422b05a(0x5204,1)`, so the
default is on). `bt_wear_fit` (`042e3ff2`) subscribes to the key.

## The live state

`04225a7c` handles the wear sensor's reports. For report type 1 it stores the byte in
`DAT_02011a70` first. Then, only when `DAT_02011624` is set and `0421111c()` (charging) is 0, it
posts display class 8 with id 1 for a non-zero byte and id 0 for zero (`0425add2(8,id,0,0)`) and
app event `0x42c` or `0x42d` (`04225680`). The app task (`0422441a`) turns `0x42c` into
`app_wear_fit` message 1 and `0x42d` into message 2 (`042e3ba6`); message 1 clears and message 2
sets bit 8 of `02013cd0` through `0424b156`, after link and state checks.

So `DAT_02011a70` is the sensor's last reading whether or not wear detection is on, and class 8 is
the same reading filtered by the setting and by charging.

## Not established

- That a non-zero byte means worn. It is inferred: the non-zero branch is the one whose message
  plays event 1000 and clears the standby bit.
- That the sensor keeps reporting while wear detection is off.
- What `DAT_02011624` is; it is assumed to be the cached setting.
- What turning the setting off changes while the Glassly launcher owns the display.
