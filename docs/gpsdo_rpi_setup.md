# GPSDO monitor op Raspberry Pi 3B+ — hardware setup

Dit is stap 1: de hardware fysiek werkend krijgen (scherm, GPS, oscillator-controller). Pas daarna bouwen we de C++/Qt app.

## Definitieve opzet

- Raspberry Pi 3B+
- Waveshare HDMI-scherm **met touch**, driverboard type **HDMI-RGB21-V03** — beeld via HDMI, touch via de USB-C-poort op het board. Dat ene USB-C-poortje doet dubbel werk: het voedt het board én stuurt de touch-data als HID naar de host. Er is geen apart touch-connectortje op dit board.
- u-blox LEA-M8T GPS-module, seriële verbinding via USB-TTL adapter
- VE2ZAZ GPS Std FLL-controller (rubidium disciplining), seriële verbinding via USB-TTL adapter
- GPIO-header blijft volledig vrij — geen serial erop, gereserveerd voor later (zie onderaan)

Omdat het scherm via HDMI gaat i.p.v. DPI, is er geen overlay-gedoe meer nodig voor het beeld, en blijft de GPIO-header helemaal vrij. Touch + beide seriële adapters gebruiken samen 3 van de 4 USB-poorten van de 3B+ — geen hub nodig.

## Onderdelenlijst

**Al bepaald:**
- Raspberry Pi 3B+
- Waveshare HDMI-scherm met touch (HDMI-RGB21-V03 driverboard: HDMI-kabel voor beeld + één USB-C-kabel voor stroom + touch samen)
- u-blox LEA-M8T GPS-module
- VE2ZAZ GPS Std FLL-controller

**Nog nodig:**
- microSD-kaart, 16-32GB, class 10/A1
- 5V voeding voor de 3B+ (micro-USB, minimaal 2.5A)
- HDMI-kabel (de 3B+ heeft een volledige HDMI-poort, dus een gewone kabel volstaat)
- USB-C-naar-USB-A kabel, van het driverboard naar een USB-poort van de Pi (stroom + touch in één)
- 2× USB-naar-TTL-serial adapter (bv. FTDI FT232RL of CP2102-gebaseerd) — één voor de GPS, één voor de FLL-controller
- Ethernet-kabel (optioneel maar aan te raden voor een vast opgesteld instrument — stabieler dan wifi voor iets dat 24/7 blijft draaien)

## Stap 1 — OS flashen

1. Download Raspberry Pi Imager (raspberrypi.com/software) en kies **Raspberry Pi OS Lite (64-bit)** — je hebt geen desktopomgeving nodig, de Qt-app draait straks direct op het scherm via KMS/DRM.
2. Gebruik de geavanceerde opties (tandwiel-icoon) om alvast hostname, SSH (aanzetten), en wifi-gegevens in te stellen, zodat de Pi headless opstart (of sluit straks gewoon de Ethernet-kabel aan).
3. Flash naar de microSD-kaart.

## Stap 2 — Eerste boot en basis-updates

```bash
ssh <gebruikersnaam>@<hostname>.local
sudo apt update && sudo apt full-upgrade -y
sudo apt install -y build-essential cmake git
sudo reboot
```

## Stap 3 — HDMI-scherm

Grotendeels plug-and-play: sluit het scherm aan, de Pi zou automatisch de juiste resolutie moeten detecteren via EDID. Mocht het beeld niet kloppen (verkeerde resolutie, zwarte randen), dan is dat op te lossen met `hdmi_force_hotplug=1` en een expliciete `hdmi_mode`/`hdmi_group` in `/boot/firmware/config.txt` — maar begin gewoon zonder, negen van de tien keer werkt het meteen goed.

Zodra je het exacte modelnummer van het scherm hebt, kan ik hier de precieze resolutie-instellingen aan toevoegen als het automatisch detecteren niet lukt.

## Stap 4 — Touch verifiëren

Sluit de USB-C-kabel van het driverboard aan op een vrije USB-poort van de Pi (dit voedt tegelijk het board).

```bash
lsusb
```
Controleer eerst of er een nieuw USB-device verschijnt zodra je deze kabel aansluit — dat bevestigt dat de touch-bridge op dit board werkt.

```bash
sudo apt install -y evtest
sudo evtest
```
Kies het touch-device van het scherm uit de lijst en tik erop — je zou event-regels moeten zien verschijnen. Zie je in `lsusb` geen nieuw device verschijnen, dan mist deze boardrevisie de touch-bridge en werkt touch niet via deze weg.

## Stap 5 — Seriële apparaten aansluiten en identificeren

1. Sluit beide USB-TTL adapters rechtstreeks aan op twee van de vier USB-poorten van de 3B+.
2. Bekabel:
   - **GPS (LEA-M8T):** adapter TX → module RX, adapter RX → module TX, GND gemeenschappelijk. De module is 3.3V TTL.
   - **FLL-controller (VE2ZAZ):** zelfde principe, TTL-niveaus dus rechtstreeks op de adapter, geen inverter nodig.
3. Zoek uit welke adapter welk device-node krijgt:

```bash
ls /dev/ttyUSB*
udevadm info -a -n /dev/ttyUSB0 | grep -i serial
udevadm info -a -n /dev/ttyUSB1 | grep -i serial
```

   Adapters met een FTDI/CP2102-chip hebben vaak een uniek serienummer — daarmee kun je straks een vaste udev-rule maken (`/dev/gps-uart`, `/dev/fll-uart`) zodat de toewijzing niet wisselt na reboot, ongeacht welke poort je gebruikt.

4. Test de GPS (standaard 9600 baud, NMEA):

```bash
sudo apt install -y minicom
minicom -D /dev/ttyUSB0 -b 9600
```
   Je zou `$GPGGA`/`$GPRMC`-achtige regels moeten zien.

5. Test de FLL-controller (4800 baud, 8N1):

```bash
minicom -D /dev/ttyUSB1 -b 4800
```
   Typ `V` + Enter voor de firmwareversie, of `P` voor de parameterstring, om te bevestigen dat de link werkt. Elke 16 seconden zou je vanzelf een status-regel (`L | U | ...`) moeten zien binnenkomen.

## De vrije GPIO-header — voor later

Omdat het scherm nu geen GPIO gebruikt, houd je de volledige 40-pins header vrij. Niet nodig voor de basisversie van dit project — je hebt touch, dus normale navigatie kan gewoon via het scherm — maar handig als reserve. Opties die met de vrije GPIO-pinnen open blijven staan:
- Fysieke knoppen of een rotary encoder om door de UI te navigeren.
- Status-LED's (bv. los knipperend lock-signaal, onafhankelijk van het scherm).
- De 1PPS-uitgang van de GPS op een GPIO-pin, voor kernel-PPS-precisie als je later een NTP-server op deze Pi wilt draaien.

Dit hoeft nu nog niet ingevuld te worden — puur zodat je weet dat de ruimte er nog is.

## Klaar voor de volgende stap

Zodra het scherm beeld + touch geeft en beide seriële links bevestigd werken, gaan we over op de eigenlijke C++/Qt Quick applicatie: seriële parsers voor UBX (GPS) en de FLL-status-string, en de touch-UI met skyplot, klok en statustegels.
