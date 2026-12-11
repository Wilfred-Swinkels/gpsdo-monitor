# GPSDO monitor on Raspberry Pi 3B+ — hardware setup

This is step 1: getting the hardware physically working (screen, GPS,
oscillator controller). Only after that do we build the C++/Qt app.

## Final setup

- Raspberry Pi 3B+
- Waveshare HDMI screen **with touch**, driver board type
  **HDMI-RGB21-V03** — video via HDMI, touch via the USB-C port on the
  board. That single USB-C port does double duty: it powers the board and
  sends the touch data as HID to the host. There is no separate touch
  connector on this board.
- u-blox LEA-M8T GPS module, serial connection via USB-TTL adapter
- VE2ZAZ GPS Std FLL controller (rubidium disciplining), serial connection
  via USB-TTL adapter
- GPIO header stays completely free — no serial on it, reserved for later
  (see below)

Because the screen goes via HDMI instead of DPI, there's no overlay
hassle needed for the video anymore, and the GPIO header stays entirely
free. Touch + both serial adapters together use 3 of the 3B+'s 4 USB
ports — no hub needed.

## Parts list

**Already decided:**
- Raspberry Pi 3B+
- Waveshare HDMI screen with touch (HDMI-RGB21-V03 driver board: HDMI
  cable for video + one USB-C cable for power + touch together)
- u-blox LEA-M8T GPS module
- VE2ZAZ GPS Std FLL controller

**Still needed:**
- microSD card, 16-32GB, class 10/A1
- 5V power supply for the 3B+ (micro-USB, at least 2.5A)
- HDMI cable (the 3B+ has a full-size HDMI port, so a regular cable is
  fine)
- USB-C-to-USB-A cable, from the driver board to a USB port on the Pi
  (power + touch in one)
- 2× USB-to-TTL-serial adapter (e.g. FTDI FT232RL or CP2102-based) — one
  for the GPS, one for the FLL controller
- Ethernet cable (optional but recommended for a permanently installed
  instrument — more stable than wifi for something that runs 24/7)

## Step 1 — Flash the OS

1. Download Raspberry Pi Imager (raspberrypi.com/software) and choose
   **Raspberry Pi OS Lite (64-bit)** — you don't need a desktop
   environment, the Qt app will run directly on the screen via KMS/DRM.
2. Use the advanced options (gear icon) to set the hostname, SSH (enable
   it), and wifi credentials up front, so the Pi boots up headless (or
   just plug in the Ethernet cable later instead).
3. Flash to the microSD card.

## Step 2 — First boot and basic updates

```bash
ssh <username>@<hostname>.local
sudo apt update && sudo apt full-upgrade -y
sudo apt install -y build-essential cmake git
sudo reboot
```

## Step 3 — HDMI screen

Mostly plug-and-play: connect the screen, the Pi should automatically
detect the right resolution via EDID. If the picture isn't right (wrong
resolution, black borders), that can be fixed with `hdmi_force_hotplug=1`
and an explicit `hdmi_mode`/`hdmi_group` in `/boot/firmware/config.txt` —
but just start without it, nine times out of ten it works right away.

Once you have the exact model number of the screen, I can add the precise
resolution settings here in case automatic detection doesn't work.

## Step 4 — Verify touch

Connect the driver board's USB-C cable to a free USB port on the Pi (this
powers the board at the same time).

```bash
lsusb
```
First check whether a new USB device appears as soon as you plug in this
cable — that confirms the touch bridge on this board works.

```bash
sudo apt install -y evtest
sudo evtest
```
Pick the screen's touch device from the list and tap it — you should see
event lines appear. If no new device shows up in `lsusb`, this board
revision is missing the touch bridge and touch won't work this way.

## Step 5 — Connect and identify the serial devices

1. Connect both USB-TTL adapters directly to two of the 3B+'s four USB
   ports.
2. Wiring:
   - **GPS (LEA-M8T):** adapter TX → module RX, adapter RX → module TX,
     common GND. The module is 3.3V TTL.
   - **FLL controller (VE2ZAZ):** same principle, TTL levels so directly
     on the adapter, no inverter needed.
3. Find out which adapter gets which device node:

```bash
ls /dev/ttyUSB*
udevadm info -a -n /dev/ttyUSB0 | grep -i serial
udevadm info -a -n /dev/ttyUSB1 | grep -i serial
```

   Adapters with an FTDI/CP2102 chip often have a unique serial number —
   that lets you later create a fixed udev rule (`/dev/gps-uart`,
   `/dev/fll-uart`) so the assignment doesn't change after a reboot,
   regardless of which port you use.

4. Test the GPS (standard 9600 baud, NMEA):

```bash
sudo apt install -y minicom
minicom -D /dev/ttyUSB0 -b 9600
```
   You should see `$GPGGA`/`$GPRMC`-like lines.

5. Test the FLL controller (4800 baud, 8N1):

```bash
minicom -D /dev/ttyUSB1 -b 4800
```
   Type `V` + Enter for the firmware version, or `P` for the parameter
   string, to confirm the link works. Every 16 seconds you should
   automatically see a status line (`L | U | ...`) come in.

## The free GPIO header — for later

Because the screen doesn't use GPIO now, you keep the full 40-pin header
free. Not needed for the basic version of this project — you have touch,
so normal navigation can just go through the screen — but handy as a
reserve. Options that stay open with the free GPIO pins:
- Physical buttons or a rotary encoder to navigate the UI.
- Status LEDs (e.g. a separate blinking lock signal, independent of the
  screen).
- The GPS's 1PPS output on a GPIO pin, for kernel-PPS precision if you
  want to run an NTP server on this Pi later.

This doesn't need to be filled in now — purely so you know the room is
still there.

## Ready for the next step

Once the screen shows video + touch and both serial links are confirmed
working, we move on to the actual C++/Qt Quick application: serial
parsers for UBX (GPS) and the FLL status string, and the touch UI with
skyplot, clock and status tiles.
