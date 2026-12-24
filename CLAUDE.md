# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

GPS-disciplined rubidium (Efratom LPRO-101) 10MHz frequency standard —
monitoring/logging dashboard for a Raspberry Pi 3B+ with a 480×480
touchscreen (the UI is drawn on a 720×720 grid and scaled by `uiScale`,
see `qml/main.qml`). This app only reads/visualizes; it does **not** control the
FLL loop itself. See `PROJECT_NOTES.md` for hardware wiring/rationale,
protocol reference details (FLL, UBX, ZACwire), decision history, and
open TODOs not captured in this file or README.md. Further UI design
background lives in the full project brief (Claude Project "GPSDRBO") —
not yet pulled into this repo.

## Build

Requires Qt6 (Core + SerialPort + Quick), CMake ≥ 3.16, a C++17 compiler,
and libpigpio (for the TSic 506F sensor, ZACwire via GPIO). pigpio has no
apt package on Raspberry Pi OS Bookworm — build it once from source
(https://github.com/joan2937/pigpio, tag v79) before the first
`cmake --build`; see README.md for the exact commands. Does not work on a
Pi 5 (different GPIO hardware), only Pi 3B+ (BCM2837) has been used.

```sh
cmake -B build
cmake --build build
```

QML files (`qml/*.qml`) load directly from disk (not Qt Resource System —
see `app/main.cpp` for why), so a QML-only change on the Pi just needs a
`git pull` + restart of `gpsdo_app`, no rebuild.

## Running

Real UI, on the Pi's physical console (KMS/DRM via eglfs — will fail over
SSH, see README.md "Permission denied" section):

```sh
./run.sh          # wraps QT_QPA_PLATFORM=eglfs + the full flag set below
```

or directly:

```sh
QT_QPA_PLATFORM=eglfs QT_QPA_EGLFS_HIDECURSOR=1 ./build/gpsdo_app \
    --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0 --tsic 17 --adc /dev/i2c-1 --bite 27
```

All device flags (`--fll-gpio-tx`/`--fll-gpio-rx`, `--gps`, `--tsic`,
`--adc`, `--bite`) are optional — omitting one just leaves that part of the
UI at `"—"` instead of crashing. `--fll-gpio-tx`/`--tsic`/`--bite` require
root (pigpio talks to `/dev/gpiomem` directly).

No automated test suite exists. Hardware verification is done via a
headless CLI smoke-test binary instead:

```sh
sudo ./build/gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6
./build/gpsdo_test_cli --gps /dev/serial0
./build/gpsdo_test_cli --adc /dev/i2c-1
sudo ./build/gpsdo_test_cli --tsic 17
sudo ./build/gpsdo_test_cli --bite 27
```

The production deployment runs as a systemd service
(`systemd/gpsdo-monitor.service`) as root, which sidesteps both the
serial-port and DRM/seat permission issues that plague manual SSH runs.
Stop it before manual testing/debugging (`sudo systemctl stop
gpsdo-monitor`) since it holds the same DRM display.

## Architecture

Three build targets share one static core library (`gpsdo_core`,
`CMakeLists.txt`):

- **`gpsdo_core`** (`src/`) — hardware/protocol layer, no UI dependency:
  `FllLink` (bit-bang serial link on GPIO5/6 + fast-lock strategy for the
  VE2ZAZ FLL controller), `GpsLink` (UBX protocol to the u-blox NEO-M8P-2:
  skyplot, fix/DOP, GPS Time Mode), `Mcp3426Adc` (I2C ADC for lamp/xtal
  voltage), `Tsic506Driver` and `BiteLockDriver` (pigpio GPIO drivers for
  temperature and lock-detect). `PigpioGuard` ref-counts pigpio's global
  `gpioInitialise()`/`gpioTerminate()` so the pigpio-based drivers
  (FllLink, Tsic506Driver, BiteLockDriver) don't tear down pigpio out from
  under each other when they run in the same process.
- **`gpsdo_test_cli`** (`src/main_test_cli.cpp`) — headless smoke test
  linking only `gpsdo_core`, used to verify wiring/drivers against real
  hardware independent of the UI.
- **`gpsdo_app`** (`app/` + `qml/`) — the real UI. `app/GpsdoModel`
  translates the core layer's links/drivers into QML-facing properties
  (`lockLabel`, `accuracyText`, `satsUsed`, `accHistory`, ...) and exposes
  actions like the manual FLL alarm-latch reset (`clearFllAlarm()`).
  `app/TimeModeSupervisor` sits above `GpsLink`'s GPS Time Mode functions
  and automatically checks on every app start (when `--gps` is given)
  whether the antenna has moved, without a dedicated CLI flag.
  `app/main.cpp` parses CLI args, wires up the links/drivers, and loads
  `qml/main.qml`. The QML side is a swipeable 10-page LCARS-style UI
  (Overview, Skyplot, FLL-state, GPS-fix, analog clock, digital clock,
  accuracy trend, lamp-aging trend, temperature trend, FLL settings)
  sharing a few reusable components (`TrendChart.qml`, `DataTile.qml`,
  `StatTile.qml`, `ZoomToggle.qml`, `ParameterStepper.qml`).

Hardware status (see README.md "Status" for the current, most detailed
picture): FllLink, GpsLink, Tsic506Driver, and BiteLockDriver are all
hardware-verified (Tsic506Driver including baseline-stuck recovery and
false temperature-jump rejection from bursted signals). Mcp3426Adc is
implemented and on the HAT but **not yet validated against real hardware** —
the lamp/xtal voltage tiles are placeholders until then.

## Notes

- `TimeModeSupervisor`'s saved Time-Mode position is stored under the
  invoking user's `$HOME`; the systemd unit sets `Environment=HOME=...`
  explicitly so this stays under Wilfred's home directory even though the
  service itself runs as root.
- `--tsic`/`--bite` need root because pigpio talks to `/dev/gpiomem`
  directly, not through the `pigpiod` daemon — if `pigpiod` is also
  installed/running, disable it (`sudo systemctl disable --now pigpiod`),
  it will otherwise fight `Tsic506Driver` for the same GPIO hardware.
