# GPSDO Monitor — projectoverzicht

Status: hardware-ontwerp afgerond, klaar om te bestellen/bouwen. Software nog te beginnen.

## Doel

Een monitoring/logging-dashboard bouwen voor een GPS-disciplined rubidium 10MHz frequentiestandaard, draaiend op een Raspberry Pi met touchscreen: satelliet-skyplot, klok, en nette weergave van lock-status/frequentiedata. Geen sturing van de FLL-loop zelf — puur uitlezen en visualiseren.

## Definitieve hardware

| Onderdeel | Keuze |
|---|---|
| Computer | Raspberry Pi 3B+ (bewust gekozen boven Zero 2 W: native USB-poorten i.p.v. hub, en officieel ondersteund door het schermboard) |
| Scherm | Waveshare HDMI-scherm met touch, driverboard **HDMI-RGB21-V03** |
| Video | HDMI-kabel, Pi → board |
| Stroom + touch scherm | Eén USB-C-kabel, board → Pi USB-poort (voedt het board én stuurt touch-HID-data — geen apart touch-connectortje op dit board) |
| GPS | u-blox LEA-M8T, via USB-TTL adapter |
| Oscillator-controller | VE2ZAZ GPS Std FLL-controller (rubidium disciplining), via USB-TTL adapter |
| GPIO-header | Volledig vrij gehouden — gereserveerd voor eventuele knoppen/encoder/status-LED's/GPS-1PPS later |

**USB-poortgebruik: 3 van de 4 poorten van de 3B+** — touch/scherm, GPS-adapter, FLL-adapter. Geen hub nodig.

## Communicatieprotocollen

### GPS — u-blox LEA-M8T
- UART, standaard 9600 baud, NMEA + binair UBX-protocol
- Voor de skyplot: UBX **NAV-SAT** (of NAV-SVINFO) berichten — geven satelliet-ID, elevatie, azimuth, CN0/signaalsterkte per satelliet. Completer dan NMEA GSV.
- Module is 3.3V TTL.

### Oscillator-controller — VE2ZAZ GPS Std FLL
- UART, 4800 baud, 8 bits, 1 stopbit, geen pariteit, geen flow control
- TTL-niveaus (spanning niet expliciet gespecificeerd in de handleiding — mogelijk 5V, dus **niet zomaar op Pi-GPIO aansluiten** zonder dit te verifiëren; vandaar de keuze voor een USB-TTL adapter, die het risico bij de adapter houdt i.p.v. bij de Pi)
- Bron: [VE2ZAZ GPS_Std_UserMan_v1.1.pdf](https://ve2zaz.net/GPS_Std/Downloads/GPS_Std_UserMan_v1.1.pdf)

**Statusstring (elke 16 sec, ongevraagd):**
```
L | U | 01FF6 | + | F | 67FC | 0120 | FFFD | 007D | 03
```
1. FLL-state: L=Locked, U=Unlocked, H=Holdover, D=Disabled
2. Alarm latch status (U/B/T/H/.)
3. DAC-waarde (0x00000–0x03FFF, VCXO-afstemspanning)
4. Frequentie-aanpassing teken (+/−/=)
5. Aanpassingsgrootte (C=grof, F=fijn)
6. Frequentie-uitlezing (nominaal 0x6800 = 160M pulsen over 16s)
7. Sample-teller
8. Geaccumuleerd frequentieverschil (two's complement hex)
9. 16-bit timestamp-teller
10. Holdover-teller

**Parameterstring (op aanvraag met `P`):**
```
S 0128 | F 08 | L 04 | H 08 | WC8 | N 03 | O 02 | X 01 | M 01
```

**Commando's:** `?` menu, `A` alarm wissen, `C` sample-teller wissen, `D`/`E` FLL disable/enable, `Fxx`/`Hxx`/`Lxx`/`Nxx`/`Oxx`/`Wxx`/`Xxx` parameters zetten, `Mxx` averaging mode, `P` parameterstring opvragen, `R` reset, `Syyzz` averaging cycle size, `Tyyzz` handmatige DAC-tune, `V` firmwareversie.

**Wat de controller NIET rapporteert:** oscillator-temperatuur, PPS-jitter, phase-lock (alleen freq-lock), holdover-duur in tijd, GPS-signaalkwaliteit. Die laatste twee (jitter, signaalkwaliteit) moeten dus uit de GPS-kant komen.

## Softwarekeuze

- **Qt Quick / QML** — gekozen vanwege GPU-versnelling (vc4-kms-v3d driver) en omdat QML goed past bij het gewenste doel: skyplot, animerende klok, vloeiende datategels.
- Architectuur (nog te bouwen): twee seriële achtergrond-verbindingen (QSerialPort of eigen thread) die UBX- en FLL-status parsen naar een datamodel, dat naar QML pusht.
- OS: Raspberry Pi OS Lite (64-bit), geen desktopomgeving — de app draait direct via KMS/DRM.

## Setup-gids

Zie het losse bestand `gpsdo_rpi_setup.md` (al eerder gedeeld) voor de stap-voor-stap hardware-bring-up: OS flashen, scherm/touch verifiëren, seriële apparaten identificeren en testen met minicom.

## Volgende stap

Hardware fysiek werkend krijgen en verifiëren (scherm, touch, beide seriële links). Daarna: C++/Qt Quick projectskelet opzetten — seriële parsers + QML-UI met skyplot, klok en statustegels.
