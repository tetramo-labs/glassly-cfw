# Halliday G2 (build 2279) sensors for the Glassly module

Static analysis of the AP image in the 2026-12-04 backup (`ap.bin`, `00069R00CNHU11PA0000100-20261204T001209Z`). Nothing here has been run on the glasses.

**Confirmed** means read from disassembly or data in the image. **Inferred** means a conclusion drawn from that code that the code doesn't prove.

## Address map (new finding)

The image has two code regions:

- **Main region.** Runs at file offset + `0x10190000` (XIP). Apps, the services and the PLT stubs at `0x106d0fc8`–`0x106d40b8` are here.
- **Low region.** Runs at file offset + `0xf6400` (file `0x9c00`–`~0x110000` → VA `0x100000`–`~0x206400`). The NuttX kernel, libc, the drivers and the IMU service/AHRS are here. Its `.bss` is SRAM at `0x2026xxxx`–`0x2027xxxx`.

Every PLT stub target (`0x100001`–`0x1fd9bf`) falls in the low region. Confirmed: `imu_service_init` passes `0x1fa5ed` as the task entry, which is the function at file `0x1041ec`; `open` → `0x1e3105` lands on a variadic `push {r4,r7,lr}` at file `0xecd04`; and the PLT stub `0x106d3ea8` → `0x1faa0d` = `imu_service_request_aging_high_rate`.

The low region is reached from main code through PLT stubs. It calls back out through its own veneers at `0x1fcb18`–`0x1fd760` (`ldr.w pc,[pc,#-0]`). Older notes that list "ROM targets" for PLT stubs mean this region. Inferred: it is copied to SRAM at boot, given the code-alias address and the SRAM `.bss`.

Addresses below are runtime VAs. A function address is given without the Thumb bit, as `FN()` expects.

## 1. Which sensors exist

| Sensor | Part / driver | Node / interface | Evidence | Confidence |
|---|---|---|---|---|
| 6-axis IMU (accel + gyro) | SCS3301 (`sensors/scs3301_algo.c`). WHO_AM_I reg `0x0f` = `0x64`. Read over I2C (`XC_SCS3301_I2c_Spi_Read`). FIFO tags at reg `0x78` (1 = gyro, 2 = accel), 6-byte LE int16 xyz at `0x79`, FIFO count at `0x3a/0x3b`. | `/dev/accgyro0`, an "algorithm driver" (see below). | `scs3301_algo_register` `0x1849d0`, check `0x1841e0`, worker `0x1846b8` | Confirmed |
| Ambient light | Sensortek STK31860 (`chip/stk31860.c`). ALS = regs `0x13:0x14` (big-endian u16), C channel `0x15:0x16`. | `/dev/alsensor`, ioctls `ALSENSORIOC_*` | ioctl `0x10472218`, `read_als_data` `0x10472170`, `STK_Read_ALS` `0x1047211c`, test app `alsensor_daemon` `0x105143f4` | Confirmed. The fops at `0x103739dc` belonging to the node name is Inferred from matching ioctls. |
| Wear (capacitive) | Awinic AW933xx touch bar (`REG_WEAR_STATE`, `AW933XX_EVENT_WEAR/UNWEAR`). Also the touch bar `/dev/input0`. | Bus event `wear` → `0x18246dd5` | strings `0x19c8ee`–`0x19c95c`, hook table `0x10766e74` | Confirmed (path). That the bus event comes from the AW933xx is Inferred. |
| Wear (motion) | Computed by `posture_evaluate` from the IMU | Bus event `wear/imu` → `0x18246dd4` | `0x10646b00`–`0x10646b9c`, hook `0x10766e6c` → `0x10686ce5` → `0x10686df0` | Confirmed |
| Magnetometer / compass | **None found.** No mag driver strings (mmc/qmc/ak09/bmm/lis*mdl/ist83…). `sensor_mag` appears only in the generic `uorb_listener` name table. | — | string scan | Confirmed no driver. Hardware absence is Inferred. |
| HX3221 (PPG/proximity) | Only one board-init string: `hx3221_initialize() failed` next to `/dev/alsensor`. No hx3221 driver code or strings. | — | string `0x1bd5c` | Inferred: a stale log line, not a populated sensor. |
| `AW2110X accel driver` | The string `0x19c144` is an LED driver (`user_aw2110x_set_led_brightness`). | — | | Inferred: a copy-paste log line |

**No uORB topics are registered.** `sensor_custom_register` (`0x1046c91c`) is called only from the `/dev/usensor` ioctl at `0x1046cb20`. The SCS3301 and the STK31860 use plain `register_driver`, so `/dev/uorb/sensor_accel0` and similar nodes don't exist unless user code registers them. Confirmed for the drivers. Inferred that nothing else registers them.

## 2. IMU data path (Confirmed unless marked)

```
SCS3301 FIFO IRQ ─► scs3301_interrupt_handler 0x184038 ─► work_queue(1 [LPWORK, Inferred], scs3301_worker)
scs3301_worker 0x1846b8:
  read FIFO count (0x3a/0x3b); for each (gyro, accel) pair:
    ts_us = now - k*9615 us            (0x258f per sample → ~104 Hz ODR, Inferred from the spacing)
    imu_algo_update(ts_us, ax,ay,az, gx,gy,gz)   0x1faf48   (raw int16 LSB as float, hard-float s0..s5)
  if imu_cfg.head_up_wake: posture_get() → event 1 (up) / 2 (down) for /dev/accgyro0 readers
```

- **`/dev/accgyro0` never returns raw samples.** fops at `0x180ce50c` = open `0x184504`, close `0x1845e4`, read `0x1840a8`, ioctl `0x18442c`, poll `0x183f4c`.
  - `read` requires `len == 4` and returns a u32 head event (1 = up, 2 = down) from `priv+0x3c`. It blocks on a semaphore, or returns `-EAGAIN` with `O_NONBLOCK` (`0x40`).
  - Events are produced only while `head_up_wake` is on (`0x18490c`–`0x18497c`).
  - `ioctl` accepts only `0xaf0` (arg 1 → rate code 2 / watermark 8, else 4 / 128). Anything else returns `-ENOTTY`.
  - `open` and `close` keep a refcount in `priv[0]`. The first open powers the chip up and starts the worker. The last close disables the chip and drains the FIFO. `poll` has two waiter slots.
- **Raw accel and gyro are consumed inside the driver.** No node, uORB topic or global buffer holds them. The only consumer is `imu_algo_update`. Getting raw samples would need a code patch of the `bl 0x1faf48` at `0x184900` (low region, Inferred to be in RAM). That isn't recommended: it is untested, it runs on the LP work queue, and the cache/IRQ state is unknown.
- **The stock IMU stream is always on.** `imu_svc` (task `0x1fa5ec`, 4 KB stack) opens `/dev/accgyro0` with `O_RDONLY|O_NONBLOCK` (`0x41`) whenever `imu_active()` (`0x1fa5ac`) is true:

  `aging(0x20277ff6) || calibration(0x20277ff5) || head_up_wake copy(0x201901bc) || (0x20277ff4 & 1)`

  `imu_service_init` (`0x1fa7e8`, called from `system_init` at `0x1062a938`) sets `0x20277ff4 = 1`, and no other reference writes it. So the IMU and the AHRS run all the time, whatever `head_up_wake` says. The worker `poll`s with a 1000 ms timeout and reads and discards the 4-byte event. When inactive, it waits on a semaphore with a 5000 timeout (unit Inferred as ms). Confirmed for the literal references. A write through a computed pointer wasn't searched exhaustively.
- **What `head_up_wake` gates.** The setting is NV `user.disp_headup_en`, mirrored at `imu_cfg+5` by `0x1062a3ec`, which also calls `imu_service_set_normal_rate_enabled` (`0x1fa990`). It gates three things: `posture_evaluate` past its first stage (`0x10646c1e`, "suppress posture evaluation because headup_wake disabled"), the driver's `/dev/accgyro0` events, and the `0x201901bc` copy. It doesn't gate the IMU or the AHRS. That is why `0x1823a1bc` never moves with it off.

### AHRS state (SRAM, Confirmed)

| Address | Field |
|---|---|
| `0x20277ff8` u8 | algo state: 0 not initialised, 1 calibrating (collects 200 still samples), 2 ready |
| `0x20277ffc` ptr | AHRS mutex (`0x1062c624(m, ms)` = timed lock, returns 1 on success; `0x1062c6a4` unlock) |
| `0x20278060..0x2027806c` 4×f32 | quaternion w,x,y,z (identity at reset `0x1fac9c`, normalised `0x1fae4c`) |
| `0x20278070` f32 | baseline pitch (deg), set on the first ready sample after reset/calibration |
| `0x20278074` f32 | posture angle = pitch − baseline, blended 2% toward the accel tilt delta |
| `0x20278098` 20 B | cached copy of the last `posture_get` result |

- **Pitch.** `0x1fadd8` computes `pitch = atan2(2(q0q2−q1q3), sqrt((q0²−q1²−q2²+q3²)² + (2(q0q1+q2q3))²)) · 57.29578`.
- **Gravity.** In the algo frame it is `g = (2(q1q3−q0q2), 2(q0q1+q2q3), q0²−q1²−q2²+q3²)`. The algo frame is the chip frame with Y negated: `imu_algo_update` negates ay and gy at `0x1faf8c`/`0x1faf90`.
- **Units.** Gyro is `(raw − bias) · imu_cfg.gyro_scale(0.035) · π/180` (rad/s). Below 1°/s the gyro is zeroed (still deadband, `0x1fb2a2`). Accel is used normalised, and `|a| < 100 LSB` is rejected.
- **Axes.** Physical axis orientation on the frame isn't determinable statically.
- **Reference.** On a normal boot the stored gyro calibration makes the state 2 immediately, with q = identity. The baseline is then ≈0 and the angle ≈ absolute pitch versus gravity once Mahony converges, a few seconds. After an on-glasses gyro calibration (IMU calibration page, `0x1fb610` → state 1), the baseline is the pitch held during calibration until the next restart. Code Confirmed, semantics Inferred.

### `posture_get` — the call a module should use

`void posture_get(struct imu_posture *out)`, function `0x1fb588`, PLT stub `0x106d1518`. Confirmed (`0x1fb588`–`0x1fb606`; the factory command `AT+DevIMU=` prints the fields at `0x105ec51c`: "eff=%.1f, singed=%hf, abs=%hf, delta=%hf, state=%d").

```c
struct imu_posture {          /* 20 bytes */
    uint8_t  state;           /* +0  copy of 0x20277ff8: 2 = ready */
    uint8_t  pad[3];
    uint32_t signed_deg;      /* +4  f32 bits, posture angle (deg) */
    uint32_t abs_deg;         /* +8  f32 bits, |signed| */
    uint32_t delta_deg;       /* +12 f32 bits, change since previous posture_get call (any caller) */
    uint8_t  calib_pct;       /* +16 calibration progress 0..100 (100 when not calibrating) */
    uint8_t  still;           /* +17 */
    uint8_t  pad2[2];
};
```

- It takes the AHRS mutex with a **20 ms** timeout. On timeout it copies the cached result and sets `delta = 0`. It never blocks longer, it allocates nothing, and it returns immediately for `out == NULL`.
- It writes the cache and the delta reference (AHRS `+0x9c`, `0x20278094`). Stock `posture_evaluate` reads only `state` and `signed`, so extra calls don't disturb it. Confirmed at `0x10646a2c` and `0x10646ce0`.
- The fields are hard-float values in memory. The module is built soft-float, so read them as `uint32_t` bits. There are no FP arguments or returns, so the ABI is safe.

## 3. How `posture_evaluate` decides (Confirmed, `0x10646a1c`–`0x10646ede`)

- **Called from** the UI main loop (`0x1062ae62`, `0x1062b066`). It rate-limits itself to one evaluation per ≥20 ms (`[0x1823a1c0]` = last ms from `0x1062c5dc`, the monotonic ms clock). `posture_service_init` logs `poll=20`, `hyst=2.0`.
- **Order of stages.**
  1. `posture_get` and wear-from-motion. These run whether or not `head_up_wake` is on.
  2. Page, OTA, popup and deep-sleep suppression.
  3. The `head_up_wake` gate.
  4. The state machine.
- **Configuration.** Read from `imu_cfg` at `0x1821648c` (getter `0x1062a3e0`, defaults copied from `0x181628e4` by `0x1062a24c`):

| `imu_cfg` offset | Meaning | Default |
|---|---|---|
| +0 u32 | magic `CUMI` (`0x494d5543`), +4 version 3 | |
| +5 u8 | `head_up_wake` (NV `user.disp_headup_en`) | 1 |
| +8 f32 | head-up angle (NV `user.imu_head_up_angle`, 1–90) | 15.0 |
| +0xc f32 | head-down angle (NV `user.imu_head_down_angle`, 1–90) | 15.0 |
| +0x10 f32 | angle offset | 0.0 |
| +0x14 f32 | gyro scale | 0.035 |
| +0x18 / +0x1c f32 | max/min sample dt (s) | 0.1 / 0.005 |
| +0x20 u8, +0x24..0x2c f32 | gyro calibration valid, bias (NV `calib.gx/gy/gz` / 1000, gz negated) | |

- **Angle settings.** Stock command 5/30 (`cmd_imu_angle_settings` `0x10666920`) saves the two NV angles and publishes `imu/head_angle/reload`. `0x1fa4ec` then writes `imu_cfg+8`/`+0xc` through the setters `0x1062a404`/`0x1062a418`.
- **State machine** (state byte `0x1823a1bc`; `+8`/`+0xa` latch flags):
  - `eff = −signed − offset`, `U = imu_cfg+8`, `D = imu_cfg+0xc`, hysteresis 2°.
  - **State 0 (uncalibrated).** Moves to 1 (NEUTRAL) once `posture_get().state == 2` with `head_up_wake` on.
  - **NEUTRAL → HEAD_UP (2)** when `eff ≥ U`. It publishes `screen/wake` (trigger 1) and calls `0x10683600(1)`.
  - **NEUTRAL → HEAD_DOWN (3)** when `eff ≤ −D` and `0x10648108()` is non-zero (Inferred: the display is on). It publishes `screen/sleep` and calls `0x10683600(0)`.
  - **HEAD_UP → NEUTRAL** when `eff < U − 2`. **HEAD_DOWN → NEUTRAL** when `eff > −(D − 2)`.
  - **Latches.** A latch stops a repeat until `eff` passes 2° the other way (`0x10646cfc`, `0x10646d38`).
  - **Reset.** A display off/on resets the state to 0 and sets both latches (`posture_service_notify_display_changed` `0x10646f90`).
- **Sign.** Head up means `signed ≤ −(U + offset)`.
- **Wear-from-motion.** Runs on every evaluation with the IMU ready. Motion (`|Δsigned| > 0.1°`, reference reset at ≥10°) marks the glasses worn. No motion for >9999 ms marks them idle. A change publishes `wear/imu`.

## 4. Light and wear

### Ambient light (Confirmed)

| ioctl on `/dev/alsensor` | Value | Arg | Driver action |
|---|---|---|---|
| `ALSENSORIOC_ENABLE` | `0x1d01` | unused | power on (`0x104720e0`, includes `usleep(50000)`), then `0x104721b0` |
| `ALSENSORIOC_DISABLE` | `0x1d02` | unused | power off, then `usleep(5000)` |
| `ALSENSORIOC_INT` | `0x1d03` | struct ptr (field +4 used) | not needed |
| `ALSENSORIOC_GET_ALS` | `0x1d04` | `uint16_t *` | I2C read, raw ALS count |

- **Driver behaviour.** `open`, `close`, `read` and `write` are stubs that return 0. There's no refcount and no lock. Any other ioctl returns `-ENOTTY`. Values are raw counts, not lux.
- **Stock use.** `lightsensor_service` keeps its own fd (state struct `0x181886d0`: +0 fd, +4 initialised, +5 **enabled**, +8/+0xc last raw). It enables the sensor only while auto-brightness is on and disables it when auto-brightness turns off.
- **Brightness mapping.** `lightsensor_service_process` (`0x10642374`, main loop) treats `0xffff` as invalid, smooths with an EMA (0.9 / 0.55) and maps raw counts to brightness levels 1–10. The table at `0x18164a74` has the upper bounds 8, 24, 50, 90, 160, 280, 480, 800, 1500 and 2800.
- **Alternative to the ioctl.** `lightsensor_service_get_data(uint32_t out[2])` at `0x1064207c` returns 1 and `out = {raw, raw}`, but only once the stock service is initialised.

### Wear (Confirmed)

| Address (u8) | Meaning | Writer |
|---|---|---|
| `0x18246dd4` | IMU wear (from `wear/imu`) | `0x10686df0` |
| `0x18246dd5` | Touch-bar wear (bus `wear`, 100 ms debounce timer) | `brn_glass_onoff` `0x10686e0c` |
| `0x18246dd6` | Effective worn = `dd5 ? 1 : dd4` (getter `0x10686e58`) | `glass_update` `0x10686d10` |

- **Already sent to the phone.** On every change `glass_update` calls the status broadcaster `0x1067226c(2, worn)`, which sends `{"wear":N}` on 1/8, and publishes the bus event `wear` when NV `user.wear_detect` is on.
- **Phone-side option.** Per DETAILS.md the broadcast is filtered by `status_filter` bit 2, and the default `0x8780` drops it. Setting `status_filter |= 0x0004` (1/2 `{"status_filter":34692}`) should give wear events with no module. Inferred end to end.
- **No ALS broadcaster.** No call site was found that passes type 6 (`als`) to the broadcaster.

## 5. Hazards and how this design avoids them

| Hazard | Risk | Mitigation |
|---|---|---|
| Opening `/dev/accgyro0` from the module | The refcount keeps the chip on after a crash, it takes one of two poll slots, a blocking `read` waits forever while `head_up_wake` is off, and the first open re-initialises the chip if `imu_svc` ever closed it. | Don't open it. The stream is already on, so read the AHRS through `posture_get`. |
| `posture_get` | Blocks ≤20 ms on the AHRS mutex. Shared with the LP-workqueue driver worker (100 ms lock timeout). | Call it at ≤20 Hz from the module task only. Never call `imu_algo_init` (`0x1faed0`), `imu_algo_recalibrate` (`0x1fb610`) or `imu_algo_update`, which reset or corrupt the AHRS. |
| Float handling | The firmware is hard-float and the module soft-float. Compiler FP helpers (`__aeabi_f2iz`…) would be undefined symbols. | Read `f32` as `uint32_t` and convert with integer code (below). Never pass or return floats across the call boundary. |
| ALS ENABLE/DISABLE | ENABLE sleeps 50 ms in the caller. There's no refcount, so DISABLE from the module turns off the sensor auto-brightness is using. | Use only `GET_ALS` when `[0x181886d5] == 1`. If it is 0, ENABLE once and later DISABLE only if `[0x181886d5]` is still 0. Or report `"als":""` when the stock service has it off. Poll ≤1 Hz. The STK31860 active current is small (Inferred). |
| BLE traffic | Each 1/8 status is a BLE notification, and the firmware drops it when no phone is connected. | Send on a head-state change and every 10 s. Debounce the head state (dwell) so a nod doesn't flood the link. |
| File I/O | Writes to `/data` and deletes on `/data2` from a background task have crashed the glasses. | The sensor path does no file I/O. `/tmp/glassly.mod` stays as it is. |
| Stack | 12 KB module task. | Under 200 B of locals. `posture_get` and the ioctl paths are shallow. |
| Power | The IMU already runs all the time in stock (`0x20277ff4 = 1`). | The module adds no IMU current. ALS ENABLE adds sensor current only while the module keeps it on. |
| Crash off the charger leaves the glasses off | | Use only the read-only memory accesses and the two calls above. Validate `posture.state == 2` before using the angles. Check the ioctl return codes. |

## 6. Proposed module design

These addresses would join the existing table in `glassly.c`:

```c
struct imu_posture { uint8_t state, pad[3]; uint32_t signed_deg, abs_deg, delta_deg; uint8_t calib_pct, still, pad2[2]; };
#define os_posture_get FN(void (*)(struct imu_posture *), 0x106d1518)   /* PLT → 0x1fb589 */
#define os_ms          FN(unsigned (*)(void), 0x1062c5dc)                /* monotonic ms */
#define IMU_CFG   ((const volatile uint8_t *)0x1821648cu)   /* +5 head_up_wake, +8 up f32, +0xc down f32, +0x10 offset f32 */
#define AHRS      ((const volatile uint8_t *)0x20277ff8u)   /* +0 state, +0x68..+0x74 quaternion f32 */
#define WEAR_IMU  ((const volatile uint8_t *)0x18246dd4u)
#define WEAR_TP   ((const volatile uint8_t *)0x18246dd5u)
#define WEAR      ((const volatile uint8_t *)0x18246dd6u)
#define ALS_SVC   ((const volatile uint8_t *)0x181886d0u)   /* +5 enabled by auto-brightness */
enum { ALS_ENABLE = 0x1d01, ALS_DISABLE = 0x1d02, ALS_GET = 0x1d04 };
```

Float bits to a scaled int, integer only. No FP and no libgcc helpers:

```c
/* round(f * scale) for scale <= 16384 and |f * scale| < 2^30; returns 0 for 0/denormal/inf/nan */
static int f2i(uint32_t b, uint32_t scale) {
    int e = (int)((b >> 23) & 0xff);
    if (e == 0 || e == 0xff) return 0;
    uint32_t v = ((((b & 0x7fffffu) | 0x800000u) >> 8)) * scale;   /* 16-bit mantissa: < 2^30 */
    int sh = 142 - e;                                                /* 127 + 15 */
    if (sh >= 32) v = 0;
    else if (sh > 0) v = (v + (1u << (sh - 1))) >> sh;
    else v = 0x3fffffffu;                                            /* saturate */
    return (b >> 31) ? -(int)v : (int)v;
}
/* worked examples: 1.0f (0x3f800000), scale 10 -> 10; 15.0f (0x41700000), scale 10 -> 150 */
```

Head state with hysteresis and dwell, at 20 Hz (tick 50 ms; frame polling stays at every 5th tick):

```c
/* thresholds in tenths of a degree; honour the user's 5/30 angles */
int up  = f2i(*(const volatile uint32_t *)(IMU_CFG + 8), 10);     /* default 150 */
int dn  = f2i(*(const volatile uint32_t *)(IMU_CFG + 0xc), 10);   /* default 150 */
int off = f2i(*(const volatile uint32_t *)(IMU_CFG + 0x10), 10);
enum { HYST = 30, DWELL = 3 };                     /* 3.0°, 3 ticks = 150 ms */

struct imu_posture p; os_posture_get(&p);
if (p.state != 2) { c->head = 0; c->cand = 0; c->n = 0; }
else {
    int eff = -f2i(p.signed_deg, 10) - off;       /* stock sign: + = head up */
    c->pitch = eff;
    int want = c->head ? c->head : 1;
    if (c->head <= 1) want = eff >= up ? 2 : eff <= -dn ? 3 : 1;
    else if (c->head == 2) want = eff < up - HYST ? 1 : 2;
    else if (c->head == 3) want = eff > -(dn - HYST) ? 1 : 3;
    if (want != c->head) {
        if (want == c->cand && ++c->n >= DWELL) { c->head = want; c->n = 0; tell(c, ...); }
        else if (want != c->cand) { c->cand = want; c->n = 1; }
    } else c->n = 0;
}
```

Gravity vector for the phone (algo frame, milli-g, about 2 Hz or in the periodic status):

```c
const volatile uint32_t *q = (const volatile uint32_t *)(AHRS + 0x68);
int w = f2i(q[0], 16384), x = f2i(q[1], 16384), y = f2i(q[2], 16384), z = f2i(q[3], 16384); /* Q14 */
int gx = ((2 * (x * z - w * y)) >> 14) * 1000 >> 14;             /* Q28 -> Q14 -> milli-g */
int gy = ((2 * (w * x + y * z)) >> 14) * 1000 >> 14;
int gz = ((w * w - x * x - y * y + z * z) >> 14) * 1000 >> 14;
/* no lock is taken: a read torn across an AHRS update is possible, so drop the sample
   when gx*gx + gy*gy + gz*gz is outside about 0.8e6..1.2e6 */
```

Light at 1 Hz:

```c
if (c->als_fd < 0) c->als_fd = os_open("/dev/alsensor", O_RW);
uint16_t raw = 0xffff; c->als = -1;
if (c->als_fd >= 0 && ALS_SVC[5]) {                /* stock already has it enabled */
    if (os_ioctl(c->als_fd, ALS_GET, &raw) == 0 && raw != 0xffff) c->als = raw;
}
/* optional: if (!ALS_SVC[5] && c->want_als) { os_ioctl(fd, ALS_ENABLE, 0); c->we_enabled = 1; }
   and on stop: if (c->we_enabled && !ALS_SVC[5]) os_ioctl(fd, ALS_DISABLE, 0); */
```

Status on business 1, command 8. Every value is a string, as now. Send on a head change and every 10 s:

```json
{"glassly":"1","head":"2","pitch":"-183","imu":"2",
 "grav":"-312,12,950","als":"431","worn":"1","wear_tp":"1","wear_imu":"1",
 "up":"150","down":"150"}
```

| Key | Meaning |
|---|---|
| `head` | The module's own state: 0 IMU not ready, 1 neutral, 2 up, 3 down. Independent of `head_up_wake`. |
| `pitch` | `eff` in tenths of a degree, stock sign (+ = up) |
| `imu` | `posture.state` |
| `grav` | Gravity unit vector ×1000 in the algo frame (chip frame, Y negated). Axis mapping to the frame is still to be measured on glasses. |
| `als` | Raw STK31860 count, `""` when unavailable |
| `worn`, `wear_tp`, `wear_imu` | `0x18246dd6`, `0x18246dd5`, `0x18246dd4` |
| `up`, `down` | Active thresholds in tenths of a degree |

For heavier streaming, add a phone-selected fast mode (for example `grav` and `pitch` at 5 Hz) behind a flag in the frame header, and keep it off by default.

## 7. Not established offline

- Raw accel and gyro samples: not reachable without patching the driver call at `0x184900`.
- Physical axis directions: which chip axis is forward or up on the frame. The sign of head up comes from stock code. Absolute axes need one on-glasses check, for example logging `grav` while looking up and down.
- FIFO watermark and ODR registers: the 9.615 ms sample spacing is in code, but the watermark set at first open isn't. Posture updates arrive in watermark-sized bursts.
- Whether the `0x20277ff4` "normal rate" flag is cleared through a computed pointer. No literal reference writes it except `imu_service_init`.
- STK31860 raw-to-lux conversion: none exists in the firmware, which maps raw counts straight to brightness levels.
- HX3221 presence on the board.
