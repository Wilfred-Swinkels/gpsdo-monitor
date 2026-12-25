# Project notes

Consolidated GPSDO domain knowledge pulled in from two sources so it's no
longer scattered or at risk of being lost:
1. Claude Code sessions in an unrelated project folder ("Kompas_V07", an
   Arduino compass project — GPSDO topics ended up there by context
   bleed), extracted 2026-09-04.
2. The original pre-implementation project brief
   (`docs/gpsdo-monitor-project-brief.md`, written 2026-08-13, before any
   of the drivers below existed), merged in 2026-09-05 — an early
   snapshot, not the full "Claude Project GPSDRBO" overview still
   referenced elsewhere; superseded details (e.g. the original GPS
   module choice) are flagged inline where relevant.

Supplements README.md/CLAUDE.md; skip anything already covered there.

## Hardware

**System identity:** Efratom LPRO-101 rubidium 10MHz standard,
GPS-disciplined via a VE2ZAZ FLL controller, read out (never controlled)
by a Raspberry Pi 3B+ + 480×480 touchscreen.

**Base hardware choices (from the original 2026-08-13 project brief):**
- Raspberry Pi 3B+ deliberately chosen over a Zero 2 W: native USB ports
  (no hub needed) and officially supported by the screen driverboard.
- Screen: Waveshare HDMI touchscreen, driverboard **HDMI-RGB21-V03**.
  Video over HDMI (Pi→board); power+touch over a single USB-C cable
  (board→Pi USB port) — that one cable both powers the board and carries
  touch-HID data, no separate touch connector on this board.
  The panel is **480×480** (square, ≈4"): 480×480 at 18.9 MHz pixel clock
  is the only mode in its EDID (read on the Pi, 2026-12-24). Earlier notes
  said 720×720; that is only the grid the UI is designed on.
- USB budget: 3 of the Pi 3B+'s 4 ports used (touch/screen, GPS adapter,
  FLL adapter) — no hub required.
- GPS and FLL controller both connect via USB-TTL adapters rather than
  direct GPIO/UART wiring, specifically because the FLL controller's TTL
  voltage level isn't stated in its manual (possibly 5V) — routing
  through a USB adapter keeps that risk at the adapter, not at the Pi's
  GPIO.
- GPIO header deliberately kept fully free at the time (later partly
  used, see GPIO/bus assignments below) — reserved for possible
  buttons/encoder/status LEDs/GPS-1PPS.
- **GPS module changed after this brief:** originally specified as a
  u-blox **LEA-M8T** (9600 baud, NMEA+UBX, 3.3V TTL). The implemented
  `GpsLink` and the real field hardware use a u-blox **LEA-5T** instead —
  treat any LEA-M8T-specific detail as historical/superseded.

**GPIO/bus assignments (BCM numbering):**
- TSic 506F ZACwire signal → GPIO17 (decided 2026-08-16)
- BITE lock-detect signal → GPIO27, physical header pin 13 (decided 2026-08-17)
- MCP3426 ADC → standard I2C1 (GPIO2=SDA, GPIO3=SCL, `/dev/i2c-1`), default
  address 0x68 ("A0" part suffix — verify against the actually-purchased part)

**LPRO-101 connector J1 wiring:**
- J1 pin 5 (lamp) and pin 9 (xtal) → MCP3426, each through a 33kΩ/5.6kΩ
  voltage divider.
- J1 pin 6 ("BITE OUTPUT") → GPIO27 through a 3.0kΩ/5.6kΩ divider (Pi
  GPIO absolute max ≈3.8V; raw BITE signal is 4.2–4.8V). LOW (<50mV,
  post-divider also low) = LOCKED → UI text "Atomic lock"; HIGH
  (4.2–4.8V pre-divider, ~3.1–3.3V post) = warming up → UI text
  "Warm-up" (confirmed with Wilfred 2026-08-17).
  LOW alone also occurs with **no LPRO connected** (the divider pulls the
  pin low), so since 2026-12-25 "Atomic lock" also needs a lamp voltage of
  at least 3 V; otherwise the tile reads "No LPRO / lamp". Not yet checked
  with an LPRO connected.

**TSic 506F sensor:** IST AG digital temp sensor, TO92 (pin1=GND,
pin2=Signal/ZACwire, pin3=VDD). Purpose: measure temperature near the Rb
physics package to correlate Δf/f drift with ambient temperature.

**TSic wiring — evolved through live debugging on 2026-09-03 with a
scope/multimeter on the real unit:**
- Originally no pull-up → TSic output is tri-state between telegrams, so
  the idle line floats to a noise-dependent DC offset (normal for this
  protocol, not a fault).
- 4.7kΩ pull-up to 3.3V tried first — reduced but didn't fix things
  (later understood to be an incomplete test, done before the 5V rework).
- Final config: TSic re-powered at 5V, with a voltage divider placed
  **near the Pi GPIO end** (not near the sensor) bringing the data line
  to a clean 0V/3.0V logic swing — divider must sit at the Pi end so the
  noisy cable run gets the full 0–5V swing for noise margin, and must be
  low-ish resistance (hundreds of Ω to a few kΩ) so RC stays well under
  the ~30–95µs bit timing.
- 1kΩ pull-up from 5V to the data line, physically placed ~15cm away
  from the sensor body (not touching it) to avoid self-heating: at
  1k/5V the resistor dissipates ~25mW during the low phase (the TSic
  itself only ~1–2mW) — meaningful next to a ±0.1K-accuracy sensor.
  A/B-tested live: removing the pull-up reintroduced ~1013 decode
  errors/90s; with it, the link ran clean. 4.7k/10k were discussed as
  lower-heat alternatives (5.3mW/2.5mW) but not adopted.
- Suspected EMI source: the unshielded single-wire ZACwire run passes
  close to the LPRO-101's 24V/1.7A physics-package (lamp/oven) wiring —
  flagged as plausible EMI source for a nearby unshielded digital line.

**Enclosure/mounting:** Screen is physically mounted rotated 180°; QML
compensates by rotating a wrapper `Item` (not the `Window`, which can't
rotate) so touch hit-testing stays correct. Three "WhatsApp
Image 2026-08-15..." JPEGs in the repo root are likely hardware/wiring
photos, undescribed in the source transcripts.

**Live Pi identity (as of 2026-09-03 session):** hostname `gpsdo`, LAN IP
192.168.0.241 (DHCP, not necessarily static), SSH user `wilfred`, Debian
aarch64, kernel `6.18.39+rpt-rpi-v8`. Note: this kernel string doesn't
obviously match the "Bookworm 6.6.x" cited in the Tsic506Driver bugfix
comments — worth reconciling which OS build the field unit is actually
running.

**Not yet field-verified:** MCP3426 ADC and BiteLockDriver are
wired/coded but explicitly not empirically tested against real hardware
as of the last session (verify with `gpsdo_test_cli --adc /dev/i2c-1` /
`--bite 27` before trusting the UI).

## Protocols

### VE2ZAZ FLL controller (`FllLink`)
- Reference: VE2ZAZ "GPS-Derived 10MHz Frequency Standard — USER MANUAL
  v1.1" (`GPS_Std_UserMan_v1.1.pdf`), sections 4.3, 4.4.2–4.4.5, 5, 6.
- Serial: 4800 baud, 8N1, no flow control (fixed by hardware).
- Status line (10 pipe-delimited fields), e.g.
  `L | U | 01FF6 | + | F | 67FC | 0120 | FFFD | 007D | 03`:
  `state`(L/U/H/D=Locked/Unlocked/Holdover/Disabled),
  `alarmLatch`(U/B/T/H/.), `dacValue`(0x0000–0x3FFF, VCXO tuning),
  `freqAdjSign`(+/-/=/.), `freqAdjSize`(C=coarse step16/F=fine step1),
  `freqReadout`(nominal 0x6800 = 160,000,000 pulses/16s),
  `sampleCounter`, `accumFreqDiff`(two's complement, meaning depends on
  mode), `timestamp`(free-running 16-bit, +1/16s), `holdoverCounter`.
- Emits a status line ~once per 16 seconds (confirmed by hardware
  observation — used by the TSic scheduler's quiet-window logic).
- `"A"` command clears only the alarm-latch *display* flag — no effect
  on DAC/control loop (confirmed against the manual).
- Acquisition strategy: on connect, wait for the first status line. If
  not locked → force M02 (Sample Summing) + S=0x000A (10 samples,
  ~160s/cycle) for fast first lock. Once 5 consecutive "L" cycles seen
  (~80s) → switch to M01 (Sample Voting) + S=0x0200 (512 samples) for
  best long-term accuracy (both are the manual's own recommended
  values). N/L/H/W/F parameters (negate/lock-limit/holdover-limit/holdover-wait/
  coarse-fine threshold) deliberately left untouched — manual says
  these need empirical per-GPS/VCXO bench tuning (section 4.4.4).
- Δf/f accuracy resolution: 6.25e-9 per `accumFreqDiff` step.
- Parameter string (on request via `P`), 9 pipe-delimited fields:
  `S 0128 | F 08 | L 04 | H 08 | WC8 | N 03 | O 02 | X 01 | M 01`.
- Full command set (confirmed verbatim 2026-09-07 by sending `?\r\n` over
  the live GPIO5/6 link, see Future plans → HAT migration → FLL): `?`
  help menu, `A` clear alarm, `C` clear sample counter, `D`/`E`
  disable/enable FLL, `Fxx` fine-coarse threshold, `Hxx` holdover
  threshold, `Lxx` lock-limit threshold, `Mxx` averaging mode, `Nxx`
  freq-change-negate threshold, `Oxx` **set 10MHz output mode**, `P`
  request parameter string, `R` reset CPU, `Syyzz` set averaging sample
  size, `Tyyzz` manual DAC tune, `V` firmware version, `Wxx` holdover
  wait, `Xxx` VCXO slope sign. Only `A`/status-polling and the
  M02→M01 mode switch (see acquisition strategy above) are currently used
  by `FllLink` — the rest are documented but unused.
- **What the controller does NOT report** (relevant to why other drivers
  exist): oscillator temperature, PPS jitter, phase-lock (only
  frequency-lock), holdover duration in wall-clock time, GPS signal
  quality. The latter two must come from the GPS side; oscillator
  temperature is why `Tsic506Driver` exists at all.

### u-blox LEA-5T GPS (`GpsLink`)
- UBX-only parsing (scans for `0xB5 0x62` sync bytes); NMEA output is
  left enabled but harmless since its 7-bit ASCII framing never collides
  with UBX sync bytes.
- Deliberately skips UBX-CFG-PRT and CFG-CFG (save-to-flash) — all
  CFG-MSG rate changes are RAM-only, resent every `open()`.
- NAV-SVINFO used for the skyplot because it gives Alt/Az directly (vs.
  deriving it from NAV-SOL's ECEF X/Y/Z).
- Real module identity (via MON-VER): software 6.02 (36023), hardware
  00040005, extension 5.00 (28483).
- Time Mode via legacy UBX-CFG-TMODE (0x06 0x1D), 28-byte payload
  (u-blox 5 Protocol Spec GPS.G5-X-07036-D): `timeMode`(0=disabled/
  1=survey-in/2=fixed), `fixedPosX/Y/Z`(ECEF cm), `fixedPosVar`(mm²),
  `svinMinDur`(s), `svinVarLimit`(mm²). UBX-TIM-SVIN (0x0D 0x04),
  28-byte payload, gives live progress (`dur`, `meanX/Y/Z`, `meanV`,
  `obs`, `valid`, `active`).
- **Open quirk (diagnosed 2026-08-16, still unresolved):** this specific
  LEA-5T module NAKs both the legacy CFG-TMODE poll/Set *and*
  diagnostic CFG-TMODE2/TMODE3 polls from this codebase (5s timeout, no
  ACK/NAK) — yet the same physical module reached Survey-In using
  u-center 8.17. Leading theory: the "5T" firmware implements the newer
  CFG-TMODE2 (0x06 0x3D) under a variant u-center auto-detects but this
  code hasn't matched yet. GPS Time Mode is not confirmed working
  end-to-end from this codebase.
- Survey-In CLI defaults: `--survey-in-min-duration-s` 86400 (24h),
  `--survey-in-accuracy-m` 2.0, `--verify-position-threshold-m` 5.0.
- `TimeModeSupervisor` runs unconditionally at every app start once
  `--gps` is set (explicit requirement — no CLI flag): Disabled→starts
  Survey-In; Survey-In running→leave alone; already Fixed→brief 3D-fix
  re-verify against stored reference, restore Fixed if no deviation,
  else auto-restart Survey-In. Costs a short (tens-of-seconds) Time Mode
  interruption on every restart while Fixed — an accepted trade-off.

### TSic 506F ZACwire protocol (`Tsic506Driver`)
- Proprietary IST AG single-wire, self-clocking protocol (not I2C/SPI).
  One measurement = 2 packets (startbit + 8 data bits + 1 even-parity
  bit, MSB first); 1-bit-window high "stop" between/after packets.
  11-bit sensors: packet1 = top 3 bits (padded), packet2 = bottom 8
  bits; `raw = packet1*256 + packet2`.
- Self-clocking: the LOW phase of the START bit sets the reference
  "Tstrobe" for that byte; subsequent bit durations relative to Tstrobe
  decode the value. Nominal bit rate ~8kHz (~125µs/bit) — requires
  pigpio's DMA-based edge timestamping (`gpioSetAlertFuncEx`), not
  sysfs/polling.
- Empirically corrected threshold (2026-08-18): with Tstrobe≈64µs, "1"
  bits cluster at ~32µs and "0" bits at ~96µs (i.e. 0.5×/1.5×Tstrobe,
  not 1×/2× as first assumed). Threshold moved from 1.5×Tstrobe to
  1.0×Tstrobe (exact midpoint), fixing most intermittent errors.
- Formula (506F-specific, 11-bit, -10°C..+60°C):
  `T[°C] = (raw / 2047.0) × 70.0 − 10.0`.
- Verified byte-for-byte against the official IST AG ZACwire appnote
  plus two independent references: `grillbaer/python-tsic` (RPi+pigpio)
  and `lebuni/ZACwire-Library` (Arduino) — decode logic matches both
  exactly.
- **Root-caused corruption mechanism (2026-09-03 live isolation
  testing):** even-parity only catches an *odd* number of flipped bits
  per byte; an even number (plausible given the unshielded run next to
  24V/1.7A wiring) produces a corrupted-but-parity-valid value. Deeper
  cause found: pigpio's DMA sampling thread genuinely misses GPIO edges
  when FLL/GPS serial UART I/O is simultaneously active (confirmed by a
  corrupt bit duration of exactly ~64µs = 2×32µs, the signature of one
  missed rising edge). Proven via isolation: TSic alone=clean; TSic+
  BiteLockDriver alone (75s)=0 errors; TSic+FLL+GPS serial (75s) = 631
  parity errors + 378 out-of-range errors (reproduces the storm); full
  production load = same storm. This is a **Pi scheduling/interrupt-
  contention issue, not EMI/wiring** — none of the hardware fixes
  (pull-up, 5V+divider) touched it. Proposed but not implemented:
  `SCHED_FIFO`/`chrt` priority boost for pigpio's callback thread, or
  reducing FLL/GPS serial CPU peak load.

### MCP3426 ADC
Standard I2C1, default address 0x68, reads LPRO-101 J1 pins 5/9
(lamp/xtal) via 33k/5.6k dividers — wiring done but not yet empirically
validated against real hardware.

## History/decisions

- **2026-08-13 (original project brief, `docs/gpsdo-monitor-project-brief.md`):**
  status at the time was "hardware design finished, ready to order/build;
  software not yet started" — i.e. this predates all driver work below.
  Software stack decided: Qt Quick/QML, chosen for GPU acceleration (the
  Pi's vc4-kms-v3d driver) and because QML suited the intended UI
  (skyplot, animating clock, smooth data tiles). OS: Raspberry Pi OS Lite
  (64-bit), no desktop environment, app runs directly via KMS/DRM.
  Planned architecture: two background serial connections (QSerialPort
  or own thread) parsing UBX and FLL status into a data model pushed to
  QML — this became `GpsLink`/`FllLink`/`GpsdoModel`. GPS module was
  specified as a LEA-M8T at this point (see Hardware section — changed
  to LEA-5T later, exact date not captured in the extracted sessions).
- **2026-08-15..18:** TSic GPIO17 chosen; ZACwire driver built against
  `gpioSetISRFuncEx()`, found broken on Raspberry Pi OS Bookworm kernel
  6.6.x (sysfs GPIO export mechanism returns "Invalid argument" — a
  known, still-unresolved upstream RPi kernel bug affecting pigpio *and*
  wiringPi). Switched to `gpioSetAlertFuncEx()` (DMA-based).
  `PigpioGuard` added same day as a ref-counted init/terminate wrapper
  once BiteLockDriver became a second pigpio user in the same process.
- **2026-08-17:** BiteLockDriver GPIO27 + 3.0k/5.6k divider decided; UI
  text "Atomic lock"/"Warm-up" confirmed.
- **2026-08-24:** First hardware-reported implausible reading (-3.5°C at
  room temp) traced to the even-parity blind spot, not a decode bug
  (verified against two independent references). Added a max-3.0°C/s
  plausibility filter (pattern borrowed from `lebuni/ZACwire-Library`'s
  `maxChangeRate`).
- **2026-09-03 (live SSH debugging on the real Pi):**
  1. Diagnosed continuous parity/out-of-range storms and stuck
     "-9/-10°C" readings.
  2. Root-caused to pigpio missing edges under FLL/GPS serial UART load
     (see Protocols above), via systematic isolation testing (test_cli
     vs. full app, adding drivers one at a time).
  3. Found and fixed a second, independent bug: `onTsicTemperature()`
     computed `dt` from wall-clock dequeue time of a cross-thread queued
     Qt signal; when the GUI thread stalled (QML rendering), bunched-
     delivery signals produced an artificially tiny `dt`, making normal
     readings look like implausible spikes. Fixed with a
     `kMinTempSampleIntervalS=0.05` floor (commit cdfe536).
  4. Added stuck-baseline recovery: previously, once a corrupt-but-
     parity-valid value became the accepted baseline, every real
     reading after it was rejected forever (required a manual service
     restart). Fixed with `kMaxTsicRejectStreak=5` — force-accept after
     5 consecutive rejections.
  5. Implemented an opportunistic sample scheduler (Wilfred's own
     proposal — poll temperature only when GPS/FLL are quiet):
     `Tsic506Driver` gained `pause()`/`resume()`; `GpsdoModel` keeps it
     paused by default, waking it only when quiet on FLL/GPS for
     ≥150ms and it's been ≥2.0s (tuned down from an initial 4.0s
     proposal) since the last accepted reading (commit 7387a88, bundled
     with item 4). Result on real hardware: the exact FLL+GPS load that
     produced 631+378 errors in 75s now produces 0 errors in 75s.
  6. Hardware side in parallel: TSic moved to 5V + GPIO-side divider +
     1k pull-up 15cm from the sensor (see Hardware). A/B-confirmed
     necessary.
  7. A temporary `--screenshot-dir` CLI flag was added to `main.cpp`
     purely to capture all 9 UI pages from the real hardware for a
     PowerPoint/documentation request — not meant to be permanent.
  8. README.md separately brought up to date (commit 653854b) with all
     9 QML screens and the newer driver files.
- **Process preference:** discuss/refine proposals (even the user's own)
  before jumping into multi-file implementation.
- **2026-09-07 (HAT bring-up session, via SSH from the laptop):**
  1. Found and fixed the GPS mini-UART/PL011 issue (see Future plans →
     HAT migration → GPS); applied the previously-unapplied
     `neo-m8p.patch` (commit b2ed910) converting `GpsLink` from the
     LEA-5T to the NEO-M8P-2; confirmed with `gpsdo_test_cli`.
  2. Along the way, found and resolved the Pi's git state had drifted:
     3 commits behind origin plus local uncommitted duplicates of
     already-merged work, stashed/pulled/popped cleanly; recovered one
     genuinely unique uncommitted piece (the `--screenshot-dir` code)
     that had never been committed anywhere.
  3. Confirmed 1PPS present on GPIO13 (pin 33) after Wilfred wired it
     from the GPS to the PIC's RC2/CCP1 pin — see Future plans → HAT
     migration → 1PPS.
  4. Built and validated the FLL GPIO5/6 bit-bang serial link with a
     new throwaway tool, `gpsdo_fll_gpio_test` (commits 0e1df3d,
     b968e66) — see Future plans → HAT migration → FLL for the pigpio
     output-mode gotcha found along the way.
  5. The PIC18F2220 on the HAT runs a ported VE2ZAZ GPS_Std firmware
     (confirmed via its "V" version-query response) — written/flashed
     in a separate Claude Code session, not in this repo; original PIC
     assembly source for reference: `code/GPS_Std_v4/GPSstd_main.asm`
     in the GPSDO NAS folder (VE2ZAZ's own code, not Wilfred's port).
- **2026-12-10:** Diagnosed the stalled Survey-In (stuck ~21m accuracy
  across 23 satellites, all capped well below the ~35dBHz a healthy
  high-elevation signal should reach regardless of elevation — a uniform
  ceiling, not a few bad satellites, pointing at systematic attenuation
  rather than multipath) — root cause was the antenna itself. After
  Wilfred swapped it, CN0 jumped to 48–53dBHz and a fresh Survey-In
  (`--reset-survey-in`-equivalent, via `gpsdo_test_cli --disable-time-mode`
  then restarting the service) converged to ±0.68m within the hour.
  Along the way: added `GpsdoModel::surveyInAccHistory` (new trend page),
  switched `GpsFixPage`'s per-satellite view from top-8 horizontal bars
  to all-satellites vertical columns, added a green position-deviation
  track to `SkyplotPage` (re-centers on the latest fix every update,
  auto-scaling rings), and finished the NTP-server setup (see Hardware
  → "NTP server" above) now that 1PPS was confirmed. One process
  near-miss: a cleanup `git checkout -- app/main.cpp` on the Pi briefly
  discarded the (intentionally uncommitted) `--screenshot-dir` feature —
  recovered from this session's own earlier diff output, since no stash
  survived. Lesson: prefer surgical reverts (restore a specific backup)
  over blanket `git checkout --` when an uncommitted change is known to
  be worth keeping.
- **2026-12-12:** Added on-screen tuning for the VE2ZAZ's N/L/H/F
  bench-tuning parameters (`FllSettingsPage.qml`, page 10) — considered and
  rejected porting VE2ZAZ's own Windows MonTrol tool to Linux, since
  `FllLink` already implements the protocol from scratch (`sendCommand()`)
  and a from-scratch port of a whole separate GUI app would mostly
  duplicate that work. `FllLink` gained `requestParameters()`/
  `set{Negate,LockLimit,Holdover,FineCoarse}Threshold()` plus parsing for
  the "P" parameter-string response (section 5.2, a 9-field shape distinct
  from the 10-field status line) — deliberately NOT exposing setters for O
  (10MHz output mode) or X (VCXO slope sign), since getting either wrong
  risks disabling the output entirely or inverting the control-loop
  direction. Input is four ±0x01/±0x10 stepper buttons per parameter
  (`ParameterStepper.qml`) rather than a numeric keypad, consistent with
  this project's avoidance of QtQuick.Controls (no ready-made virtual
  keyboard). Also fixed the Pi build running fully unoptimized (`-O0`,
  CMake's own default when `CMAKE_BUILD_TYPE` is never set) — switched the
  default to `Release`, which Wilfred confirmed made the QML/Canvas UI
  noticeably faster on the Pi 3B+.
- **2026-12-18:** Added W (holdover wait, manual section 5.2.5) as a fifth
  stepper on the FLL settings page (`FllLink::setHoldoverWait()`,
  `GpsdoModel::fllHoldoverWait`/`setFllHoldoverWait()`). W counts 16s
  samples spent in Holdover; once it reaches W the FLL leaves holdover for
  Unlocked, so it sets how long the oscillator rides on the last DAC value
  after GPS is lost. Same rules as N/L/H/F: only ever changed by an explicit
  tap. The page's stepper rows shrank from 110 to 100 px (and margins/
  spacing slightly) so five rows fit between header and footer.

## Future plans

**HAT migration (started 2026-09-07):** Wilfred's own Raspberry Pi HAT
(`electronics/GPSDO-RTK-RASPI-hat`, carries the PIC18F2220 running a
ported VE2ZAZ GPS_Std firmware) is replacing the USB-TTL adapters for
GPS and FLL with direct GPIO wiring. Status per sub-link:
- **GPS** → real hardware UART, GPIO14/15 (BCM), `/dev/serial0`. **Done
  and confirmed working 2026-09-07**: `enable_uart=1` + `dtoverlay=disable-bt`
  in `/boot/firmware/config.txt` (serial0 was defaulting to the
  mini-UART `ttyS0` without the disable-bt overlay, not the PL011
  `ttyAMA0` — mini-UART's VPU-derived clock caused the garbled NMEA).
  `gpsdo_test_cli --gps /dev/serial0` shows a clean 3D fix, 13/22 sats
  used. Off pigpio/libgpiod entirely, handled by the kernel's own PL011
  driver — likely *reduces* overall interrupt load vs. the old USB-TTL
  adapter (hardware UART FIFO needs far fewer interrupts per byte than
  a USB-serial chip's per-USB-frame overhead).
- **FLL** → software/bit-banged serial at **4800** baud (not 9600 — matches
  the FLL's own fixed rate) on GPIO5 (Pi TX → PIC RX) / GPIO6 (Pi RX ←
  PIC TX). **Validated 2026-09-07** with a dedicated throwaway tool,
  `gpsdo_fll_gpio_test` (`src/main_fll_gpio_test.cpp`, pigpio
  `gpioWaveAddSerial`+`gpioSerialReadOpen`, no Qt) — sending `V\r\n`
  returned the real VE2ZAZ firmware banner ("GPS_Std - v4 - 03/2009 -
  by VE2ZAZ / -> Type '?' for Menu <-"), and the regular H|H|01FF0|...
  status line decodes cleanly in between. **pigpio gotcha**:
  `gpioWaveAddSerial`/`gpioWaveTxSend` do NOT put the GPIO into output
  mode themselves — without an explicit `gpioSetMode(gpio, PI_OUTPUT)`
  first, pigpio reports success at every step but no electrical signal
  actually appears on the pin (confirmed with a scope: nothing, then a
  clean burst after adding the mode call). The VE2ZAZ controller only
  emits its unsolicited status line roughly every **16 seconds** (see
  Protocols → VE2ZAZ) — a low duty-cycle burst, so it adds minimal load
  to whichever GPIO-edge mechanism handles it. Not yet turned into a
  real `FllLink`-equivalent driver — `gpsdo_fll_gpio_test` is explicitly
  a throwaway verification tool (same convention as the old
  `--screenshot-dir` flag).
- **1PPS** → GPIO13 (physical pin 33), from the GPS, now wired into the
  PIC18F2220's pin 13 (**RC2/CCP1/P1A** — the Capture/Compare/PWM pin,
  confirmed in the HAT schematic; CCP1 Capture mode is the standard way
  to hardware-timestamp an external pulse like 1PPS, and is exactly how
  a VE2ZAZ-style FLL loop measures oscillator cycles between pulses).
  **Confirmed present and working 2026-09-07**: clean 1.000000s-spaced
  rising edges with a 100ms pulse width measured directly on GPIO13 via
  `gpiomon`, and the FLL's own lock LED now blinks in sync at 1Hz after
  wiring it to the PIC. 3.3V signal level, no conversion needed (unlike
  the GPIO5/6 link, which needed a 5V/3.3V level shifter between the Pi
  and the 5V PIC — already solved by Wilfred separately). Deliberately
  NOT routed through pigpio/libgpiod, so it won't contend with
  TSic/BiteLock/FLL GPIO sampling.

**NTP server — done and confirmed working 2026-12-10.** Full route:
GPS 1PPS output → GPIO13 (physical pin 33) → kernel PPS driver
(`dtoverlay=pps-gpio,gpiopin=13` in `/boot/firmware/config.txt`, needs a
reboot to take effect) → `/dev/pps0` → chrony, combined with the normal
pool servers for coarse UTC.
- No gpsd/NMEA refclock: `/dev/serial0` is already exclusively held open
  by `gpsdo_app` (`GpsLink`), so chrony only gets the PPS edge (sub-second
  discipline), not absolute time-of-day from the GPS itself — coarse time
  comes from the network pool servers instead. Fully sufficient in
  practice: once locked, PPS became chrony's selected best source
  (`#*`) with an offset of **-956ns, estimated error ±365ns** — far
  tighter than the ms-level network sources, which dropped to reserve
  (`-`).
- Installed: `chrony` + `pps-tools` (`ppstest` for verification).
  `systemd-timesyncd` disabled (`systemctl disable --now`) so it doesn't
  fight chrony over the system clock.
- Config: `/etc/chrony/conf.d/gpsdo-pps.conf` —
  `refclock PPS /dev/pps0 refid PPS precision 1e-7 poll 4` plus
  `allow 192.168.0.0/24` so the whole LAN can query this Pi as an NTP
  server (verified listening on UDP/123 on all interfaces, no firewall).
- Network context (also 2026-12-10): Wilfred added a wired Ethernet
  connection alongside the existing wifi. `eth0` was set to a **static
  IP, 192.168.0.159** (via `nmcli con modify 'Wired connection 1'
  ipv4.method manual ...`), gateway/DNS copied from the prior DHCP lease
  (192.168.0.1 / 192.168.0.155). `wlan0` (192.168.0.241, DHCP) is still
  up in parallel — both on the same /24, so chrony's `allow` rule and the
  NTP service cover either interface without extra config. The laptop's
  own `ssh gpsdo` alias now points at the static 192.168.0.159.
- Net effect on the pigpio-edge-miss issue (see History/decisions,
  2026-09-03): with GPS off pigpio/libgpiod and PPS never touching it,
  the only two remaining GPIO-edge consumers are TSic (continuous
  ~8kHz when active) and the low-duty-cycle FLL software-serial — a
  meaningfully lower-contention picture than the old USB-adapter setup,
  which was implicated in the original corruption storm.

**pigpio → libgpiod v2 migration (discussed 2026-09-05/07, not started):**
motivated by pigpio's edge-miss failure mode (polling/DMA-sampling can
silently skip a transition if descheduled) vs. libgpiod v2's
interrupt-driven chardev API (kernel timestamps each edge at IRQ time,
so a "missed sample" isn't really possible the same way). Scope
assessed as moderate: the ZACwire bit-decode logic itself
(`handleLowPulse()`/`onByteComplete()`/`kBitThresholdFactor` in
`Tsic506Driver.cpp`) is timestamp-source-agnostic and would not change;
only the GPIO plumbing (`start()`/`stop()`/`pause()`/`resume()` in
`Tsic506Driver`/`BiteLockDriver`, plus deleting `PigpioGuard` — libgpiod
doesn't need a process-wide init/terminate singleton) and
`CMakeLists.txt`'s link target change. Main costs are non-code: possibly
building libgpiod v2 from source (apt on Bookworm may only have v1), and
mandatory re-verification against real hardware (this codebase's
timing-sensitive GPIO work has needed empirical correction every time
so far — no reason to assume this port is different).

**Current status:** USB-TTL adapters for GPS/FLL remain in use for now;
none of the above is implemented yet.

## Open items/TODOs

1. ~~GPS Time Mode support on real hardware is unconfirmed~~ **Resolved
   2026-09-07**: switching to CFG-TMODE3 (commit b2ed910) fixed this —
   confirmed Survey-In starts/stops/reports correctly on the NEO-M8P-2,
   used repeatedly throughout the 2026-12-10 antenna/accuracy work.
2. TSic ZACwire corruption under serial load is mitigated, not
   eliminated — a rare burst can still slip through even with the
   scheduler. Structural fix (pigpio thread priority via `SCHED_FIFO`/
   `chrt`, or reducing FLL/GPS serial CPU peaks) proposed but not
   implemented.
3. Tighter per-bit plausibility check for TSic (verify each low-phase
   duration clusters near 0.5×/1.5×Tstrobe, not just "shorter/longer
   than 1.0×") — discussed, not implemented.
4. Physical mitigation not done: reroute/twist/shield the ZACwire cable
   away from the LPRO-101's 24V/1.7A wiring.
5. ~~BiteLockDriver~~ **validated 2026-09-07**: "Atomic lock"/"Warm-up"
   confirmed live on Overview. `Mcp3426Adc` still not empirically
   validated against real hardware (lamp/xtal tiles still read 0.00V) —
   verify via `gpsdo_test_cli --adc /dev/i2c-1` before trusting those
   tiles.
6. TSic parity-bit polarity assumption not explicitly edge-case tested
   (implicitly supported by the threshold fix, not proven).
7. FLL's N/L/H/W/F tuning parameters (negate/lock-limit/holdover-limit/holdover-wait/
   coarse-fine threshold) left at factory defaults — manual requires
   empirical per-GPS/VCXO bench tuning; not yet done.
8. LCARS fonts (Antonio/Oswald/Ubuntu Mono) not yet bundled locally on
   the Pi; currently falls back to system fonts.
9. The `--screenshot-dir` debug harness in `main.cpp` may need
   cleanup/removal (added as temporary).
10. Discrepancy between README's "Raspberry Pi 3B+" and the live unit's
    `uname -a` output (`6.18.39+rpt-rpi-v8` aarch64) — worth
    double-checking which OS build/Pi model is actually deployed.

## Specs/reference values

| Item | Value |
|---|---|
| LPRO-101 output | 10MHz, rubidium, GPS-disciplined |
| FLL serial | 4800 baud, 8N1, no flow control |
| FLL status cadence | ~once per 16s |
| FLL DAC range | 0x0000–0x3FFF |
| FLL freqReadout nominal | 0x6800 = 160,000,000 (10MHz×16s) |
| FLL accuracy resolution | 6.25e-9 per step |
| FLL acquisition mode | M02/S000A (10 samples) → M01/S0200 (512 samples) after 5 consecutive Locked cycles |
| BITE signal levels | LOW <50mV = locked; HIGH 4.2–4.8V pre-divider / ~3.1–3.3V post = warm-up |
| BITE divider | R1=3.0kΩ, R2=5.6kΩ → GPIO27 (physical pin 13) |
| Pi GPIO absolute max | ≈3.8V |
| MCP3426 address | 0x68 default ("A0" suffix) |
| ADC dividers (lamp/xtal) | 33kΩ/5.6kΩ, J1 pins 5/9 |
| TSic GPIO | 17 |
| TSic range/formula | -10..+60°C; T=(raw/2047)×70−10 |
| TSic accuracy | ±0.1K (5–45°C), ±0.2K full range; resolution 0.034K |
| TSic sample rate | 10Hz (~100ms cycle); telegram ≈2.25ms |
| TSic supply | 3.0–5.5V, ~30µA @ 3.3V/25°C |
| TSic bit timing | Tstrobe≈63–64µs; "1"≈31–32µs; "0"≈95–96µs |
| TSic pull-up | 1kΩ to 5V, ~15cm from sensor (~25mW dissipation) |
| kMaxTempChangeRateCPerSec | 3.0 °C/s |
| kMinTempSampleIntervalS | 0.05 s |
| kMaxTsicRejectStreak | 5 |
| kTsicSampleIntervalS | 2.0 s (tuned down from 4.0s) |
| kTsicQuietMarginS | 150 ms |
| kTsicListenTimeoutMs | 400 ms |
| GPS Survey-In defaults | min duration 86400s (24h), accuracy 2.0m, displacement threshold 5.0m |
| GPS module (real HW) | NEO-M8P-2, SW EXT CORE 3.01 (db0c89), HW 00080000, FW HPG 1.40REF, PROTVER 20.30 |
| Screen | 480×480px (UI designed at 720×720, scaled), physically rotated 180° |
| Live Pi | hostname `gpsdo`, IP 192.168.0.159 (wired, static) and 192.168.0.241 (Wi-Fi, DHCP), kernel `6.18.39+rpt-rpi-v8` aarch64 |

## External doc pointers

- **"Claude Project GPSDRBO"** — referenced repeatedly (README.md +
  dozens of source comments) as the authoritative external doc for
  background/rationale, protocol details, hardware choices, and UI
  design. Comments imply it contains at minimum: full Tsic506Driver
  bugfix history, a "Spanningsdelers" (voltage dividers) design section,
  QML architecture rationale (ListView vs SwipeView, Window vs
  ApplicationWindow, per-corner-radius API avoidance), the full
  uiScale/rotation bug history, the 1µs pigpio DMA sample-interval
  experiment rationale, and reference-implementation comparisons for the
  TSic protocol. Not yet pulled into this repo.
- VE2ZAZ "GPS-Derived 10MHz Frequency Standard — USER MANUAL v1.1"
  (`GPS_Std_UserMan_v1.1.pdf`) — sections 4.3, 4.4.2–4.4.5, 5, 6 cited
  directly in `FllLink.h/.cpp`.
- u-blox 5 Protocol Specification (GPS.G5-X-07036-D) — cited for
  CFG-TMODE and TIM-SVIN message layouts.
- IST AG ZACwire® appnote — cited for protocol timing/framing and the
  even-parity noisy-environment caveat.
- Reference implementations (external, consulted not vendored):
  `grillbaer/python-tsic` (RPi+pigpio), `lebuni/ZACwire-Library`
  (Arduino, source of the max-change-rate plausibility filter pattern).
- `gpsdo_lcars_720.html` — the HTML mockup that `qml/main.qml` and page
  files were built to match pixel-for-pixel (colors/fonts/layout); not
  present in this repo.
