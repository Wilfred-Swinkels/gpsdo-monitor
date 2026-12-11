#!/bin/bash
# run.sh — "batch file"-style launcher for gpsdo_app on the Pi: sets up the
# right directory + EGLFS environment variables in one go, so you don't have
# to manually type `cd` + `QT_QPA_PLATFORM=eglfs ...` every time.
#
# Works from ANY directory (even via a symlink, see below) -- the script
# finds its OWN location and cd's there, so the relative ./build/gpsdo_app
# call is always correct, regardless of where you invoke it from.
#
# Install once as a standalone "command" (at Wilfred's request, instead of
# having to type the full line every time):
#   chmod +x run.sh
#   sudo ln -s "$(pwd)/run.sh" /usr/local/bin/gpsdo-monitor
# After that, just: gpsdo-monitor
#
# Extra arguments are passed through to gpsdo_app, e.g.:
#   gpsdo-monitor --reset-survey-in

set -e

SCRIPT_DIR="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
cd "$SCRIPT_DIR"

export QT_QPA_PLATFORM=eglfs
export QT_QPA_EGLFS_HIDECURSOR=1

# --tsic 17: TSic 506F "Base plate" temperature sensor on BCM GPIO17, added
# 18-08-2026 after it turned out the tile/trend page stayed empty ("—")
# because this flag was missing here — the driver was already empirically
# validated and wired up to GpsdoModel/QML, but gpsdo_app simply never got
# the flag passed through. Requires root, which this service already runs
# as anyway (see systemd/gpsdo-monitor.service).
#
# --adc /dev/i2c-1 --bite 27: MCP3426 (lamp/xtal voltage) + BITE lock
# detect, added 18-08-2026 once the PCB/wiring was ready. Same lesson as
# with --tsic above: without explicitly adding these flags here, those
# tiles/pages stay empty even though the drivers themselves are ready. NOTE:
# unlike --tsic, Mcp3426Adc and BiteLockDriver have NOT YET been empirically
# tested against real hardware — if the lamp/xtal/RB LOCK tiles show
# something odd after a restart (e.g. a voltage that's clearly wrong),
# first verify standalone with `sudo systemctl stop gpsdo-monitor &&
# sudo ./build/gpsdo_test_cli --adc /dev/i2c-1 --bite 27` before digging
# further into the UI layer.
#
# --lamp-history: NOT explicitly set here, the default in main.cpp
# ("lamp_history.csv", relative to the working directory — thanks to the
# cd above, that's the repo root) is enough. Added 18-08-2026 following
# Wilfred's valid point that 1 sample/hour is pointless unless the history
# survives a restart — listed in .gitignore, so it grows independently of
# git pull/push.
#
# --fll-gpio-tx 5 --fll-gpio-rx 6: since 2026-09-07, replaces the old
# --fll /dev/ttyUSB0 (USB-TTL adapter) — the FLL (PIC18F2220 with VE2ZAZ
# firmware on Wilfred's HAT) now hangs directly off GPIO5/6, bit-bang serial
# via pigpio. See FllLink.h/PROJECT_NOTES.md for the full explanation and
# the empirical validation that preceded this.
exec ./build/gpsdo_app --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0 --tsic 17 \
    --adc /dev/i2c-1 --bite 27 "$@"
