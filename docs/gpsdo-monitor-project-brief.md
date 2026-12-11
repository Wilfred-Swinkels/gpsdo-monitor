# GPSDO Monitor — project overview

Status: hardware design finished, ready to order/build. Software not yet started.

## Goal

Build a monitoring/logging dashboard for a GPS-disciplined rubidium 10MHz
frequency standard, running on a Raspberry Pi with touchscreen: satellite
skyplot, clock, and a clean display of lock status/frequency data. No
control of the FLL loop itself — purely readout and visualization.

## Final hardware

| Component | Choice |
|---|---|
| Computer | Raspberry Pi 3B+ (deliberately chosen over Zero 2 W: native USB ports instead of a hub, and officially supported by the screen board) |
| Screen | Waveshare HDMI touchscreen, driver board **HDMI-RGB21-V03** |
| Video | HDMI cable, Pi → board |
| Power + touchscreen | One USB-C cable, board → Pi USB port (powers the board and carries touch-HID data — no separate touch connector on this board) |
| GPS | u-blox LEA-M8T, via USB-TTL adapter |
| Oscillator controller | VE2ZAZ GPS Std FLL controller (rubidium disciplining), via USB-TTL adapter |
| GPIO header | Kept completely free — reserved for possible buttons/encoder/status LEDs/GPS 1PPS later |

**USB port usage: 3 of the 3B+'s 4 ports** — touch/screen, GPS adapter, FLL
adapter. No hub needed.

## Communication protocols

### GPS — u-blox LEA-M8T
- UART, standard 9600 baud, NMEA + binary UBX protocol
- For the skyplot: UBX **NAV-SAT** (or NAV-SVINFO) messages — give
  satellite ID, elevation, azimuth, CN0/signal strength per satellite.
  More complete than NMEA GSV.
- Module is 3.3V TTL.

### Oscillator controller — VE2ZAZ GPS Std FLL
- UART, 4800 baud, 8 bits, 1 stop bit, no parity, no flow control
- TTL levels (voltage not explicitly specified in the manual — possibly
  5V, so **don't just connect it to Pi GPIO** without verifying this;
  hence the choice of a USB-TTL adapter, which keeps the risk at the
  adapter instead of at the Pi)
- Source: [VE2ZAZ GPS_Std_UserMan_v1.1.pdf](https://ve2zaz.net/GPS_Std/Downloads/GPS_Std_UserMan_v1.1.pdf)

**Status string (every 16 sec, unsolicited):**
```
L | U | 01FF6 | + | F | 67FC | 0120 | FFFD | 007D | 03
```
1. FLL state: L=Locked, U=Unlocked, H=Holdover, D=Disabled
2. Alarm latch status (U/B/T/H/.)
3. DAC value (0x00000–0x03FFF, VCXO tuning voltage)
4. Frequency-adjustment sign (+/−/=)
5. Adjustment size (C=coarse, F=fine)
6. Frequency readout (nominal 0x6800 = 160M pulses over 16s)
7. Sample counter
8. Accumulated frequency difference (two's complement hex)
9. 16-bit timestamp counter
10. Holdover counter

**Parameter string (on request with `P`):**
```
S 0128 | F 08 | L 04 | H 08 | WC8 | N 03 | O 02 | X 01 | M 01
```

**Commands:** `?` menu, `A` clear alarm, `C` clear sample counter, `D`/`E`
disable/enable FLL, `Fxx`/`Hxx`/`Lxx`/`Nxx`/`Oxx`/`Wxx`/`Xxx` set
parameters, `Mxx` averaging mode, `P` request parameter string, `R` reset,
`Syyzz` averaging cycle size, `Tyyzz` manual DAC tune, `V` firmware
version.

**What the controller does NOT report:** oscillator temperature, PPS
jitter, phase-lock (frequency-lock only), holdover duration in time, GPS
signal quality. The latter two (jitter, signal quality) therefore have to
come from the GPS side.

## Software choice

- **Qt Quick / QML** — chosen for GPU acceleration (vc4-kms-v3d driver)
  and because QML fits the intended goal well: skyplot, animating clock,
  smooth data tiles.
- Architecture (still to be built): two serial background connections
  (QSerialPort or own thread) parsing UBX and FLL status into a data
  model, which pushes to QML.
- OS: Raspberry Pi OS Lite (64-bit), no desktop environment — the app
  runs directly via KMS/DRM.

## Setup guide

See the separate file `gpsdo_rpi_setup.md` (already shared) for the
step-by-step hardware bring-up: flashing the OS, verifying screen/touch,
identifying serial devices and testing with minicom.

## Next step

Get the hardware physically working and verify it (screen, touch, both
serial links). Then: set up the C++/Qt Quick project skeleton — serial
parsers + QML UI with skyplot, clock and status tiles.
