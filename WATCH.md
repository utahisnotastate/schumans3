# SCHUMANS3 WATCH — CoreS3 wrist build

Firmware for wearing a bare M5Stack CoreS3 on your wrist: nine swipeable
faces, real timekeeping, battery telemetry, and the existing Schumann wave
engine kept intact underneath.

Built specifically for the **base removed** case, because that is what you can
actually strap to an arm.

---

## 1. What removing the DIN base actually costs you

This is the part worth getting right, because the answer is better than you
think.

| | Bare CoreS3 | With base |
|---|---|---|
| **Grove Port A** (I2C, G1/G2) | **Yes — it is on the core itself** | Yes |
| Grove Port B (G8/G9) | No | Yes |
| Grove Port C (G17/G18) | No | Yes |
| Battery | ~500 mAh internal | +500 mAh |
| IMU, RTC, mic, speaker, camera, light sensor, SD, Wi-Fi | All present | All present |

**Port A survives.** M5Stack's own docs state the CoreS3 carries a standard
Grove connector (Port A) plus the M-Bus on the back; the M5GO Bottom3 is what
adds the two extra HY2.0-4P groups and the second 500 mAh cell.

So your ENV III is not lost — it plugs straight into the core.

### You never needed three sockets

Port A is an **I2C bus**, not a single-device socket. Every I2C Grove unit —
ENV III, ToF, light, colour, RTC, IMU, OLED — can share it at once through a
passive Grove hub. One €5 hub restores the multi-sensor setup you had with the
base, on the one port you kept.

The only thing genuinely gone is Port B, i.e. the haptic motor. See §4.

---

## 2. The nine faces

Swipe **left / right** to move between them. The footer always tells you what
tap and hold do on the current face.

| # | Face | What it shows |
|---|------|---------------|
| 0 | **CHRONO** | Big 7-seg clock, date, battery ring, runtime estimate, steps, activity |
| 1 | **VITALS** | Battery %, mV, mA, source, endurance estimate, draw sparklines, heap/PSRAM, uptime |
| 2 | **WAVE** | The original Schumann dashboard: Ohm carrier, duty, breath envelope, ramp, mode chips |
| 3 | **ENV** | ENV III temp / humidity / pressure / altitude, ambient-tune readout, internal light + proximity |
| 4 | **OMNI** | 32-band live FFT of the microphone, peak Hz, level dB, mains-hum detector |
| 5 | **MOTION** | Steps, tilt-compensated compass, pitch/roll bubble level, activity, raw accel |
| 6 | **MESH** | ESP-NOW peers, RSSI-ish liveness, peer battery, tx/rx counters, last intent |
| 7 | **LEDGER** | SHA-256 hash-chain sequence, head hash, last sealed event, SD status |
| 8 | **SYSTEM** | Brightness, auto-backlight, wrist wake, screen timeout, clock format, timezone, mesh, speaker haptic |

### Gestures

| Gesture | Effect |
|---|---|
| Swipe left / right | Previous / next face |
| Swipe up | Sleep the screen immediately |
| Tap | Face-specific primary action (shown in footer) |
| Hold ~0.7 s | Face-specific secondary action (shown in footer) |
| Raise wrist | Wakes the screen (IMU gesture, toggleable) |
| Palm over screen ~0.7 s | Sleeps the screen (LTR-553 proximity) |
| Touch a sleeping screen | Wakes only — never fires an action by accident |

---

## 3. Endurance — the real constraint

Bare CoreS3 is ~500 mAh. The ESP32-S3 plus a lit 2" LCD is roughly 95–205 mA
depending on brightness. That is **2.5–4 hours screen-on**, which is not a
watch.

The firmware is built around fixing that. Rough budget:

| Configuration | Draw | Endurance |
|---|---|---|
| Screen on, full brightness, mesh on | ~290 mA | ~1.7 h |
| Screen on, full brightness | ~205 mA | ~2.4 h |
| Screen on, auto-brightness indoors | ~120 mA | ~4 h |
| **Screen off, wrist-raise wake, 8 s timeout** | **~42 mA idle** | **~10–12 h** |
| Screen off, wave engine stopped | ~40 mA | ~12 h |

**To actually wear it all day**, set on the SYSTEM face:

- Backlight → `AUTO`
- Wrist wake → `ON`
- Screen timeout → `4 s` or `8 s`
- Sovereign mesh → `OFF` unless you are using it
- Speaker haptic → `OFF` unless you want to feel the breath

That gets you into the 10–12 h band. For genuine 24 h you need more cells —
a small LiPo in the strap on the USB-C port, or a flat power bank. The VITALS
face gives you a live measured draw so you can tune this against reality
rather than against my table.

The runtime estimate uses the AXP2101's signed battery current when it is
trustworthy and falls back to a model of what is switched on when it is not.

---

## 4. Haptics without Port B

There is no motor to feel on a bare core, and the CoreS3 has no internal
vibration motor. Two options:

1. **Speaker proxy (built in).** `SYSTEM > Speaker haptic → ON`. The wave
   engine's 0.1 Hz breathing envelope is rendered as a short chirp of the Ohm
   carrier at each breath peak. You hear and lightly feel the pattern with no
   added hardware. Costs a little power and makes noise.
2. **Grove haptic on Port A.** Any I2C haptic driver unit shares the bus with
   ENV III through the hub. This is the proper fix if you want real vibration
   on the wrist.

The wave engine itself keeps running either way — the 1 ms synthesis task
still owns core 1. On the WAVE face, **hold** cycles protocols
FOCUS → BREATH → WINDDOWN → SQUARE → WAVE (see §4b).

### 4b. Protocol presets (honest pacing tools)

Observed Earth-ionosphere modes scale as √n(n+1) → **7.83 / 14.3 / 20.8 /
27.3 / 33.8 Hz** — not integer multiples of 7.83. This watch uses those rates
as haptic texture only; it does not receive or transmit planetary fields.

| Protocol | Feel | Default session | Use |
|---|---|---|---|
| **FOCUS** | Steady 14.3 Hz soft-square + light noise AM | 25 min auto-stop | Deep-work block |
| **BREATH** | Soft 7.83 under a strong 0.1 Hz swell | 12 min auto-stop | Urge-wave pacing (6 breaths/min cue) |
| **WINDDOWN** | Soft 7.83 + slower swell, lower power | 20 min auto-stop | Wind-down / sleep onset |
| **WAVE** | Ohm + multi-mode Schumann cascade + 0.1 Hz | none | General / ambient |
| **SQUARE** | Hard 7.83 on/off | none | Feel-check |

Serial: `PROTOCOL FOCUS` / `BREATH` / `WINDDOWN`, or `SESSION 30` / `SESSION OFF`.
Do **not** layer binaural audio over pink noise in the same track — use
noise **or** isochronic/monaural tones separately. Not medical treatment,
not a V2K shield, not Faraday/scalar protection.

---

## 5. Where the source documents landed

From **M5Stack Singularity**:

- *Sovereign mesh / swarm stigmergy* → the MESH face. Real ESP-NOW broadcast
  discovery, no router, no broker, no cloud account. Peers appear by
  themselves; `HOLD` broadcasts an intent that other nodes receive.
- *Omni-Probe / software-defined transduction* → the OMNI face. One
  microphone, a 512-point FFT, and the meaning decided in software: spectrum,
  peak frequency, loudness, mains-hum detection. "We no longer buy
  single-purpose sensors" is literally what that face does.
- *Forensic signal auditing / cryptographic hash chain* → the LEDGER face.
  Every boot, sync and mark is hashed together with the previous entry's hash.
  Head lives in NVS, readable log goes to microSD.
- *Grove as the "USB of the embedded world"* → §1 above. One bus, a hub,
  no soldering.

From **Utah Sovereign Engineering**:

- *Zero-daemon* → the radio and the microphone only exist while their face
  needs them. Leaving MESH or OMNI switches off costs literally zero current,
  because the peripheral is torn down, not idled.
- *Local-first, no middleman* → nothing phones home. Wi-Fi comes up only for
  an explicit NTP sync and is torn down immediately after.
- *Physics-informed* → the ambient Ohm detune from barometric pressure, kept
  as-is and still labelled the novelty it is.

**The Omega Thesis is not implemented.** See §8.

---

## 6. Serial console

115200 baud. All the original commands still work; `HELP` lists everything.

```
START | STOP
MODE|PROTOCOL WAVE|SQUARE|FOCUS|BREATH|WINDDOWN
SESSION n|OFF              timed auto-stop (minutes); OFF clears
POWER 0-100 | BRIGHT 5-100
AMBIENT ON|OFF | RIPPLE SOFT|SINE | ANTIFATIGUE ON|OFF | SOFTSTART ON|OFF | TEST
FACE 0-8 | SLEEP | WAKE | STEPS RESET | SAVE | STATUS | HELP
WIFI <ssid> <password>     save credentials (needed once, before SYNC)
SYNC                       connect, set clock from NTP, disconnect
TZ -7                      timezone in whole hours
MESH ON|OFF | INTENT <text>
PROBE ON|OFF               omni-probe microphone capture
SPK ON|OFF                 speaker haptic proxy
MARK <text>                seal an event into the hash chain
```

Telemetry is one JSON line per second with everything: battery, clock, steps,
heading, env, omni peak, mesh peers, ledger sequence.

### First run

```bash
py -m platformio device monitor -e m5stack-cores3 --port COM5
```

Then send `WIFI yourssid yourpassword`, then `SYNC`, then `TZ -7`. The RTC
holds the clock across reboots after that — you only sync when it drifts.

---

## 7. Build and flash

```bash
py -m platformio run -e m5stack-cores3
```

```bash
py -m platformio run -e m5stack-cores3 -t upload --upload-port COM5
```

If the upload fails with `Invalid head of packet` / `Failed to connect`, the
running firmware is talking over USB-CDC during the handshake. Put the CoreS3
into download mode by hand: **hold the side reset button ~2 s until the green
LED lights, release, then run the upload.**

---

## 8. What I did not build

`The_Omega_Thesis.pptx` describes a computer-vision system that reads an
online poker table with YOLO and Tesseract and is explicitly designed to
defeat the Warden and Aurora anti-cheat systems ("biometric invisibility",
"zero detection", "out-of-band screen scraping"). I did not put that on the
watch — a wrist display fed live table state while evading a casino's
detection is a cheating rig, and I won't build that part.

The transferable, non-adversarial half of it is already here: the OMNI face is
real-time signal processing on device, and the MESH face is exactly the
low-latency "get a reading from elsewhere onto the wrist" channel. If you want
that pattern pointed at something legitimate — a bench instrument's readout
relayed to the watch, an OCR camera reading a meter or a serial display you
own, a robot's state on your wrist — that is a good project and I'll build it.

---

## 9. Source layout

```
src/
  main.cpp            boot, gesture routing, screen policy, serial console
  watch_config.h      pins, tunables, palette-independent constants
  watch_state.h       shared state structs
  ui_theme.{h,cpp}    canvas + widget primitives (panels, bars, rings, sparklines)
  ui_faces.{h,cpp}    all nine faces and their tap/hold actions
  svc_wave.{h,cpp}    Schumann engine — unchanged logic, core-1 task
  svc_power.{h,cpp}   AXP2101 battery + endurance model
  svc_time.{h,cpp}    BM8563 RTC + NTP + timezone
  svc_motion.{h,cpp}  BMI270 steps / wrist raise, BMM150 compass
  svc_env.{h,cpp}     ENV III on Port A + LTR-553 light/proximity
  svc_omni.{h,cpp}    microphone capture + radix-2 FFT
  svc_mesh.{h,cpp}    ESP-NOW sovereign mesh
  svc_ledger.{h,cpp}  SHA-256 hash chain to NVS + microSD
  svc_settings.{h,cpp} NVS persistence, debounced
legacy/
  main_dashboard_singlefile.cpp   the pre-watch firmware, kept for rollback
```

Rendering goes through a single 320×240 16-bit PSRAM canvas, so faces are
flicker-free and each face is just drawing code — adding a tenth face means
one function and one enum entry.

---

## 10. Shopping list for the wrist build

| Item | Why |
|---|---|
| Grove I2C hub (1-to-3) | Restores multi-sensor use on the single Port A |
| ENV III unit | You already have it — plugs into the hub |
| 3D-printed or strap-adapter CoreS3 wrist mount | Mechanical |
| Small LiPo + USB-C, or flat power bank in the strap | The only real path past ~12 h |
| Grove I2C haptic driver *(optional)* | Real vibration to replace the lost Port B motor |
| microSD card *(optional)* | Makes the LEDGER face write a readable log |

---

Everything in §1's hardware table and the download-mode procedure is from
M5Stack's own documentation:
[CoreS3 docs](https://docs.m5stack.com/en/core/CoreS3) ·
[M5GO Bottom3](https://docs.m5stack.com/en/module/M5GO3%20Bottom) ·
[CoreS3 restore/flash guide](https://docs.m5stack.com/en/guide/restore_factory/m5cores3)
