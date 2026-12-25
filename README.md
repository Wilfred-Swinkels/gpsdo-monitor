# GPSDO Monitor

GPS-disciplined rubidium (Efratom LPRO-101) 10MHz frequency standard —
monitoring/logging dashboard on a Raspberry Pi 3B+ with a 480×480
touchscreen. Pure readout/visualization, no control of the FLL loop itself.

Background, protocol details, hardware choices and the UI design live in the
full project overview (Claude Project "GPSDRBO") and in
[`PROJECT_NOTES.md`](PROJECT_NOTES.md).

<img src="docs/screenshots/hat-pcb.png" width="640" alt="GPSDO-RTK-RASPI-hat PCB render"><br><sub>GPSDO-RTK-RASPI-hat — the custom Raspberry Pi HAT (VE2ZAZ-based FLL, Drotek LEA-M8P-2-11 GNSS, TSic/BITE headers) — KiCad project in <a href="electronics/GPSDO-RTK-RASPI-hat">electronics/GPSDO-RTK-RASPI-hat</a></sub>

## Screenshots

<table>
<tr>
<td><img src="docs/screenshots/overview.png" width="360" alt="Overview screen"><br><sub>Overview — lock status, Δf/f, GPS grid, base-plate temperature and position (example coordinate)</sub></td>
<td><img src="docs/screenshots/skyplot.png" width="360" alt="Skyplot screen"><br><sub>Skyplot — satellites + position-deviation track</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/fll-state.png" width="360" alt="FLL-state screen"><br><sub>FLL state — VE2ZAZ status fields</sub></td>
<td><img src="docs/screenshots/gps-fix.png" width="360" alt="GPS-fix screen"><br><sub>GPS fix — all satellites as columns</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/fll-settings.png" width="360" alt="FLL settings screen"><br><sub>FLL settings — bench-tuning steppers for N/L/H/W/F</sub></td>
</tr>
</table>

## Status

The serial link to the VE2ZAZ FLL controller has been verified against real
hardware. The UBX link has been converted from the LEA-5T to the u-blox
NEO-M8P-2 and confirmed working against the real module (Survey-In,
satellite tracking, and GPS Time Mode all verified on real hardware).
The full UI is in place now: **10 QML screens** (LCARS-style, 480×480,
swipeable) — Overview, Skyplot, FLL state, GPS fix, analog clock, digital
clock, accuracy trend (Δf/f), lamp-aging trend, temperature trend, and FLL
settings (on-screen N/L/H/W/F bench tuning).

The TSic 506F temperature sensor (GPIO17) has been verified against real
hardware, including recent fixes for false temperature-jump rejections from
bursted signals and automatic recovery from a stuck baseline. The BITE
lock-detect driver (GPIO27, Efratom LPRO-101 J1 pin 6, "Atomic
lock"/"Warm-up") is done but **not yet empirically tested against real
hardware**. The I2C ADC driver (MCP3426) is ready and its hardware is on the HAT, but it
has **not yet been validated against real hardware**, so the lamp/xtal
voltage on screen is a placeholder ("—") for now.

Recently added: 180° screen rotation and a manual alarm-latch reset (tap
function on the FLL-state page).

## Installation, step by step (fresh Debian on the Pi)

This is the complete path from a freshly installed OS to the running
dashboard. It is what the reference Pi runs: Raspberry Pi 3B+, 64-bit
Debian 13 "trixie" (Raspberry Pi OS Lite works the same), **no desktop**
(boots to `multi-user.target`), a user with `sudo`, and network access.
Installing the OS itself is not covered. The steps are also valid on
Debian 12 "bookworm". A Pi 5 will **not** work (pigpio, see below).

Pins used on the Pi header (BCM numbering):

| Function | Pin |
|---|---|
| FLL serial link to the PIC18F2220 (bit-bang, 4800 8N1) | GPIO5 = Pi TX, GPIO6 = Pi RX |
| u-blox GNSS module (UART, `/dev/serial0`) | GPIO14 = TX, GPIO15 = RX |
| 1PPS from the GNSS module | GPIO13 |
| TSic 506F temperature sensor (ZACwire) | GPIO17 |
| BITE lock detect | GPIO27 |
| MCP3426 ADC (I²C, `/dev/i2c-1`) | GPIO2 = SDA, GPIO3 = SCL |

**1. Update the system and install the packages**

```sh
sudo apt update && sudo apt full-upgrade -y
sudo apt install -y git build-essential cmake \
    qt6-base-dev qt6-declarative-dev qt6-serialport-dev \
    qml6-module-qtquick qml6-module-qtquick-window \
    libgl1-mesa-dri libgbm1 libegl1 libinput10 fonts-dejavu-core
```

The Qt `-dev` packages, CMake and the compiler are for building; the rest is
what the UI needs at run time: the `eglfs` screen driver comes with Qt itself
(`libqt6opengl6`), Mesa/GBM/EGL draw on the screen without a desktop,
`libinput` handles the touchscreen and DejaVu provides the monospace font.
Most of these are already present on Raspberry Pi OS; installing them again
does no harm.

**2. Switch on the hardware interfaces**

Add these lines at the bottom of `/boot/firmware/config.txt` (under `[all]`),
keeping the existing `dtoverlay=vc4-kms-v3d` that is there by default —
the display needs KMS:

```
enable_uart=1
dtoverlay=disable-bt
dtparam=i2c_arm=on
dtoverlay=pps-gpio,gpiopin=13
```

`disable-bt` turns Bluetooth off so the GNSS module gets the full hardware
UART (`/dev/serial0` then points at `ttyAMA0`). The `pps-gpio` line creates
`/dev/pps0` from the 1PPS signal; it is only needed if you use the optional
chrony step 9.

Then make sure the login console is not on the serial port: in
`/boot/firmware/cmdline.txt` remove any `console=serial0,115200` or
`console=ttyAMA0,115200` (keep `console=tty1`), and load the I²C driver:

```sh
echo i2c-dev | sudo tee -a /etc/modules
sudo systemctl disable --now serial-getty@ttyAMA0.service
sudo reboot
```

On Raspberry Pi OS the same can be done with `sudo raspi-config nonint
do_serial_hw 0`, `do_serial_cons 1` and `do_i2c 0` (plus the
`disable-bt` and `pps-gpio` lines above, which `raspi-config` does not add).

After the reboot check the devices:

```sh
ls -l /dev/serial0 /dev/i2c-1 /dev/pps0     # pps0 only with the pps-gpio line
```

**3. (Optional) group membership for running without root**

The service runs as root and needs none of this. To run `gpsdo_test_cli`
or the app by hand as a normal user (the GPIO-based parts, `--tsic`,
`--bite` and `--fll-gpio-*`, always need `sudo`), add yourself to the device
groups and log in again:

```sh
sudo usermod -aG dialout,i2c,gpio,video,render,input "$USER"
```

**4. Build pigpio (once)**

pigpio is built from source on the reference Pi (there is no usable apt
package there) — the commands and the reason are under "Building" below.
Then
make sure the `pigpiod` daemon is not running (the app talks to the GPIO
hardware itself and the two clash):

```sh
sudo systemctl disable --now pigpiod 2>/dev/null || true
```

**5. Get and build the project**

```sh
git clone https://github.com/Wilfred-Swinkels/gpsdo-monitor.git
cd gpsdo-monitor
cmake -B build
cmake --build build
```

The first build on a Pi 3B+ takes a few minutes. The QML files are loaded
from the source folder at run time, so keep the clone where it is.

**6. Check the hardware with the smoke test (service not yet running)**

```sh
sudo ./build/gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6
./build/gpsdo_test_cli --gps /dev/serial0
./build/gpsdo_test_cli --adc /dev/i2c-1          # only once the ADC is wired
sudo ./build/gpsdo_test_cli --tsic 17
sudo ./build/gpsdo_test_cli --bite 27
```

**7. Install the service so the dashboard starts at boot**

`systemd/gpsdo-monitor.service` assumes the user `wilfred` and the clone in
`/home/wilfred/gpsdo-monitor`. If yours differs, adjust it while copying
(the user's home directory is also where the saved GNSS Time-Mode position
ends up):

```sh
sudo cp systemd/gpsdo-monitor.service /etc/systemd/system/
sudo sed -i "s#/home/wilfred#$HOME#g" /etc/systemd/system/gpsdo-monitor.service
sudo systemctl daemon-reload
sudo systemctl enable --now gpsdo-monitor.service
systemctl status gpsdo-monitor
```

Run the `sed` line as the normal user who owns the clone (not in a root
shell), so that `$HOME` is the right directory; skip it if you use `wilfred`.

**8. The Pi must boot to the text console**

No desktop: `systemctl get-default` should say `multi-user.target`
(`sudo systemctl set-default multi-user.target` if not). The service draws
straight onto the display via KMS/DRM (`eglfs`), and a running desktop
session would hold the same display.

**9. (Optional) discipline the Pi's own clock with the 1PPS signal**

This is independent of the dashboard. The reference Pi also uses the 1PPS
line as a chrony reference clock and serves time to the local network:

```sh
sudo apt install -y chrony pps-tools
sudo tee /etc/chrony/conf.d/gpsdo-pps.conf <<'EOF'
refclock PPS /dev/pps0 refid PPS precision 1e-7 poll 4
allow 192.168.0.0/24
EOF
sudo systemctl restart chrony
chronyc sources -v        # the PPS line should become "#*" after a few minutes
```

Change or drop the `allow` line to match your own network. chrony still
needs a normal NTP source (the default Debian pool) to number the seconds;
the PPS only makes the second boundaries exact.

**Keeping it healthy**

* Update the software with `git pull`, `cmake --build build` and
  `sudo systemctl restart gpsdo-monitor` (QML-only changes need no rebuild).
* Treat the SD card as fragile: after any power incident run
  `sudo dpkg -V` — it lists system files whose checksum no longer matches
  (a corrupted library makes every program crash at start-up).
* A small weekly file backup (boot/system config, chrony config, service
  unit, saved GNSS position, `lamp_history.csv`, package list and a
  `dpkg -V` check — no passwords) is made from the PC by
  `scripts/backup-pi-files.ps1`; it pulls the files over SSH and stores a
  checked `.tar.gz` on the NAS, keeping the last 12. The header of the
  script has the one-time command to schedule it weekly in Windows.
* Make a full image of the SD card after every major system change, with the
  service stopped: `sudo dd if=/dev/mmcblk0 bs=4M status=none | gzip` over SSH
  to another machine, and keep the checksum next to it.

## Building (on the Raspberry Pi)

Requires: Qt6 (Core + SerialPort + Quick), CMake ≥ 3.16, a C++17 compiler,
and libpigpio (for the TSic 506F temperature sensor, ZACwire via GPIO).

```sh
sudo apt install qt6-base-dev qt6-serialport-dev qt6-declarative-dev cmake build-essential
git clone https://github.com/Wilfred-Swinkels/gpsdo-monitor.git
cd gpsdo-monitor
cmake -B build
cmake --build build
```

Builds `Release` (`-O2`) by default — needed for smooth QML/Canvas rendering
(skyplot, trend charts) on the Pi 3B+'s modest CPU. Pass
`-DCMAKE_BUILD_TYPE=Debug` to `cmake -B build` instead if you're actually
debugging and want unoptimized builds/full symbols.

If `qt6-declarative-dev` doesn't exist under that name on your Raspberry Pi
OS version: search with `apt search qt6 | grep -i quick` for the right
package (often something like `qt6-quick-dev` or `qt6-declarative`).

**pigpio — NO LONGER an apt package on Bookworm, build it yourself once
before the first `cmake --build`.** Got the error above? On older Raspberry
Pi OS versions (up to and including Bullseye), Raspberry Pi's own apt repo
shipped a ready-made `pigpio` package including `pigpio.h` — that package no
longer exists on Bookworm (there is no `libpigpio-dev` on Raspberry Pi OS;
that's a package name that on some other Debian/Ubuntu variants provides
something completely different — the socket-client headers for the
`pigpiod` daemon, not `pigpio.h`). Building it once yourself from the
official source is enough:

```sh
sudo apt install -y git build-essential
git clone https://github.com/joan2937/pigpio.git
cd pigpio
git checkout v79
make
sudo make install
sudo ldconfig
cd ..
```

This puts `pigpio.h` in `/usr/local/include` and `libpigpio.so`/`.a` in
`/usr/local/lib` — standard search paths, so `cmake --build build` just
finds them afterwards. Works unchanged on the Pi 3B+ (BCM2837) — this is
purely a Bookworm package disappearance, not a functional break; **note:
pigpio does NOT work on a Pi 5 at all** (different GPIO hardware/RP1 chip),
but that doesn't apply here.

**Note — disable the pigpiod daemon if installed.** `Tsic506Driver` links
directly against libpigpio (not `pigpiod`) and talks to `/dev/gpiomem`
itself. If the `pigpiod` systemd service is also running, the two clash
over the same GPIO hardware: `sudo systemctl disable --now pigpiod` if that
happens to be active.

## Running the real UI

On the actual Pi console (KMS/DRM, no X/Wayland), `gpsdo_app` runs via the
`eglfs` platform plugin, with the cursor hidden:

```sh
QT_QPA_PLATFORM=eglfs QT_QPA_EGLFS_HIDECURSOR=1 ./build/gpsdo_app \
    --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0 --tsic 17 --adc /dev/i2c-1 --bite 27
```

Fills the 480×480 screen with the swipeable 10-page UI: Overview (lock status
LOCKED/UNLOCKED/HOLDOVER/DISABLED with LCARS color coding, Δf/f accuracy,
DAC value, 2×3 GPS grid), Skyplot, FLL state, GPS fix, analog clock, digital
clock, accuracy trend (Δf/f), lamp-aging trend, temperature trend, and FLL
settings. `--fll-gpio-tx`/`--fll-gpio-rx`, `--gps`,
`--tsic`, `--adc` and `--bite` are all optional — leave one out and the
corresponding part of the screen just stays at "—" instead of the program
crashing. `--tsic`/`--bite` require root (pigpio talks directly to
`/dev/gpiomem`).

**Shorter starter — `run.sh`** handles the `cd` + env vars + command above
in one go (like a DOS batch file):

```sh
./run.sh
```

Set up once as a standalone system command, so you can just type
`gpsdo-monitor` anywhere (even outside this directory):

```sh
chmod +x run.sh
sudo ln -s "$(pwd)/run.sh" /usr/local/bin/gpsdo-monitor
```

After that, `gpsdo-monitor` starts the app from any directory — the script
looks up its own location and `cd`'s there, so this only needs to be done
once. Extra arguments are passed through, e.g.
`gpsdo-monitor --reset-survey-in`.

The QML files (`qml/*.qml`) are loaded directly from disk, so testing a
QML-only change on the Pi is just `git pull` — no rebuild needed, just
restart `gpsdo_app` (or `gpsdo-monitor`).

**Note — starting manually via an SSH session gives `Permission denied`.**
Running `./run.sh`/`gpsdo-monitor` directly over SSH runs into two
permission problems that don't exist in a physical, local console session:
the serial ports (`Permission error while locking the device`, normally
group `dialout`) and the HDMI screen itself (`Could not set/queue DRM
mode/page flip ... Permission denied` — `systemd-logind` only dynamically
grants eglfs/KMS access to `/dev/dri/card0` to the active local ("seat0")
session, not automatically to SSH). See "Starting automatically at boot"
below for the structural solution — that works around this by running the
UI as a systemd service instead of manually from a shell.

## Starting automatically at boot

For the unit that should just run standalone (touchscreen on, no
laptop/SSH needed): `systemd/gpsdo-monitor.service` starts `run.sh`
automatically at boot, restarts it itself on a crash, and runs as `root` —
that works around both the serial-port and the DRM/seat permission problem
above in one go (root always has access to every device node).
`Environment=HOME=/home/wilfred` in the unit ensures that the saved Time
Mode position (`TimeModeSupervisor`, see the project brief) still ends up
under wilfred's own home directory, even though the process technically
runs as root.

```sh
sudo cp systemd/gpsdo-monitor.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now gpsdo-monitor.service
```

Viewing status/logs:

```sh
systemctl status gpsdo-monitor
journalctl -u gpsdo-monitor -f
```

**For manual testing/debugging** (e.g. after a `git pull` + rebuild) the
service must be stopped first — otherwise a manual `./run.sh` tries to grab
the same DRM screen the service is already holding, and fails:

```sh
sudo systemctl stop gpsdo-monitor
./run.sh                          # manual testing
sudo systemctl start gpsdo-monitor # turn it back on when done
```

## Smoke test without UI

```sh
sudo ./build/gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6   # PIC18F2220 (VE2ZAZ firmware) on Wilfred's HAT
./build/gpsdo_test_cli --gps /dev/serial0
./build/gpsdo_test_cli --adc /dev/i2c-1
sudo ./build/gpsdo_test_cli --tsic 17   # 17 = Wilfred's chosen GPIO for the TSic 506F
sudo ./build/gpsdo_test_cli --bite 27   # 27 = BITE lock-detect (Efratom LPRO-101 J1 pin 6)
sudo ./build/gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0
```

Prints live FLL status lines, GPS fix/satellite data, ADC voltages,
TSic506 temperature and/or BITE lock status to stdout — handy for verifying
the wiring and drivers independent of the UI. The VE2ZAZ (PIC18F2220 on
Wilfred's HAT) hangs off bit-bang serial on GPIO5 (Pi TX)/GPIO6 (Pi RX,
requires root for pigpio), the u-blox NEO-M8P sits on the Pi's UART
(GPIO14 = TX, GPIO15 = RX, 9600 baud) and is `/dev/serial0`. For that,
enable the serial port and disable the login console:
`sudo raspi-config nonint do_serial_hw 0` and
`sudo raspi-config nonint do_serial_cons 1`, then reboot. 1PPS comes in on
GPIO13 (pin 33); the app doesn't use it yet. `--tsic`/`--bite` need root
(pigpio talks directly to `/dev/gpiomem`).

## Fast iteration

```sh
git pull && cmake --build build && ./run.sh
```

## Files

- `src/FllLink.h` / `src/FllLink.cpp` — bit-bang serial link (GPIO5/6 via
  pigpio, PIC18F2220 with VE2ZAZ firmware on Wilfred's HAT) + fast-lock
  strategy (M02/S000A → M01/S0200) for the VE2ZAZ GPS Std FLL controller.
- `src/GpsLink.h` / `src/GpsLink.cpp` — UBX link to the u-blox NEO-M8P-2:
  NAV-SVINFO (skyplot, per-satellite CN0), NAV-SOL + NAV-DOP (fix type,
  number of satellites, HDOP/PDOP), plus GPS Time Mode (Survey-In/Fixed
  Mode) for `TimeModeSupervisor`.
- `src/Mcp3426Adc.h` / `src/Mcp3426Adc.cpp` — I2C driver for the MCP3426
  ADC (lamp/xtal voltage of the LPRO-101), with stale-data detection. Not
  yet validated against real hardware.
- `src/Tsic506Driver.h` / `src/Tsic506Driver.cpp` — ZACwire driver (via
  pigpio, GPIO edge interrupts) for the IST AG TSic 506F temperature sensor
  (GPIO17), meant to correlate Δf/f drift with ambient temperature near the
  Rb source. Verified against real hardware, including recovery from a
  stuck baseline and filtering of false jump rejections caused by bursted
  signals.
- `src/BiteLockDriver.h` / `src/BiteLockDriver.cpp` — pigpio edge driver
  for the BITE lock-detect signal of the Efratom LPRO-101 (J1 pin 6,
  GPIO27 via voltage divider): LOW = "Atomic lock", HIGH = "Warm-up". LOW
  also happens with no LPRO connected, so the app only shows "Atomic lock"
  with at least 3 V lamp voltage, else "No LPRO / lamp".
- `src/PigpioGuard.h` / `src/PigpioGuard.cpp` — process-wide, ref-counted
  management of pigpio's `gpioInitialise()`/`gpioTerminate()`, so that
  Tsic506Driver and BiteLockDriver (both pigpio users in the same process)
  don't accidentally shut each other down.
- `src/main_test_cli.cpp` — CLI smoke-test program (`--fll-gpio-tx`,
  `--fll-gpio-rx`, `--gps`, `--adc`, `--tsic`, `--bite`), no UI.
- `src/main_fll_gpio_test.cpp` — standalone hardware test tool for the
  FLL software-serial link on GPIO5/6, directly against pigpio, no Qt.
  Throwaway verification tool, not meant to stay permanently.
- `app/GpsdoModel.h` / `app/GpsdoModel.cpp` — translation layer between
  FllLink/GpsLink/Mcp3426Adc/Tsic506Driver/BiteLockDriver and the QML UI
  (properties like `lockLabel`, `accuracyText`, `satsUsed`, `alarmText`,
  `accHistory`, ...), including the manual alarm-latch reset
  (`clearFllAlarm()`).
- `app/TimeModeSupervisor.h` / `app/TimeModeSupervisor.cpp` — automatic
  orchestration on top of GpsLink's GPS Time Mode functions: verifies at
  every app start (once `--gps` is given) whether the antenna has moved,
  without a separate CLI flag. After a power cycle it restores the saved
  position of the last full Survey-In (after 2 minutes of checking, up to 30
  if in doubt) instead of surveying for 24 hours again.
- `app/main.cpp` — QGuiApplication + QQmlApplicationEngine, parses the CLI
  arguments (`--fll-gpio-tx`/`--fll-gpio-rx`/`--gps`/`--tsic`/`--adc`/
  `--bite`/`--reset-survey-in`/...), opens the links/drivers and loads
  `qml/main.qml`.
- `qml/main.qml` — LCARS frame (header with clock, left rail, footer)
  around the 10 pages, with swipe navigation and 180° screen rotation.
- `qml/OverviewPage.qml` — page 1: lock hero, accuracy strip, lamp/xtal
  placeholder, 2×3 stat grid.
- `qml/SkyplotPage.qml` — page 2: polar diagram of all visible satellites
  (NAV-SVINFO), colored by CN0, with a constellation overlay and a green
  position-deviation track.
- `qml/FllStatePage.qml` — page 3: four status tiles
  (Locked/Unlocked/Holdover/Disabled), 2×3 detail grid, raw VE2ZAZ line.
- `qml/GpsFixPage.qml` — page 4: fix type/accuracy/sats tiles plus a
  vertical bar chart of all visible satellites by CN0.
- `qml/ChronoAnalogPage.qml` — page 5: analog clock (Canvas), UTC/LOCAL on
  either side, stardate line.
- `qml/ChronoDigitalPage.qml` — page 6: digital clock, local time and UTC
  stacked, H/M/S blocks with blinking separators.
- `qml/AccuracyTrendPage.qml` — page 7: Δf/f accuracy trend (logarithmic),
  zoomable window in minutes, plot of the running average from
  `gpsdoModel.accHistory`.
- `qml/LampAgingPage.qml` — page 8: lamp-voltage aging (linear, zoom in
  days), separate from the live Overview value — waiting on the MCP3426.
  Readings below 0.5 V (no LPRO connected) are not recorded.
- `qml/TemperatureTrendPage.qml` — page 9: "Base plate" temperature trend
  (TSic 506F), same readout+zoom+chart pattern as AccuracyTrendPage.
- `qml/FllSettingsPage.qml` — page 10: on-screen stepper tuning for the
  VE2ZAZ's N/L/H/W/F bench-tuning parameters (manual section 4.4.4), via
  `GpsdoModel::requestFllParameters()`/`setFllXxx()`.
- `qml/TrendChart.qml` — reusable Canvas trend chart (log-Y and linear-Y)
  with grid, axis labels and tap/drag tooltip.
- `qml/DataTile.qml` — reusable value-on-top/label-below tile for FLL
  state/GPS fix/accuracy, including a tappable variant (alarm reset).
- `qml/StatTile.qml` — reusable label+value tile (Overview style).
- `qml/ZoomToggle.qml` — reusable time-window switch for the trend pages.
- `qml/ParameterStepper.qml` — reusable ±0x01/±0x10 stepper row for
  FllSettingsPage.qml.
- `qml/BackgroundGlow.qml` / `qml/StarField.qml` — decorative LCARS
  background elements.
- `qml/PageTitle.qml` — reusable page-title header.
- `electronics/GPSDO-RTK-RASPI-hat/` — KiCad project for the custom
  Raspberry Pi HAT (VE2ZAZ-based FLL circuitry, Drotek LEA-M8P-2-11 GNSS
  module, TSic/BITE headers), including the gerbers, BOM, schematic/board
  PDFs and STEP model under `production/`. Third-party datasheets
  referenced from the project are not included — see
  `docs/EXTERNAL_REFERENCES.md`.
