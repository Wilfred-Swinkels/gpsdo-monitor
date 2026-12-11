# GPSDO Monitor

GPS-disciplined rubidium (Efratom LPRO-101) 10MHz frequentiestandaard —
monitoring/logging-dashboard op een Raspberry Pi 3B+ met 720×720 touchscreen.
Puur uitlezen/visualiseren, geen sturing van de FLL-loop zelf.

Achtergrond, protocol-details, hardwarekeuzes en het UI-ontwerp staan in het
uitgebreide projectoverzicht (Claude Project "GPSDRBO") en in
[`PROJECT_NOTES.md`](PROJECT_NOTES.md).

## Schermafbeeldingen

<table>
<tr>
<td><img src="docs/screenshots/overview.png" width="360" alt="Overview-scherm"><br><sub>Overview — lock-status, Δf/f, GPS-grid</sub></td>
<td><img src="docs/screenshots/skyplot.png" width="360" alt="Skyplot-scherm"><br><sub>Skyplot — satellieten + positie-deviatie-track</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/fll-state.png" width="360" alt="FLL-state-scherm"><br><sub>FLL-state — VE2ZAZ-statusvelden</sub></td>
<td><img src="docs/screenshots/gps-fix.png" width="360" alt="GPS-fix-scherm"><br><sub>GPS-fix — alle satellieten als kolommen</sub></td>
</tr>
</table>

<img src="docs/screenshots/survey-accuracy-trend.png" width="360" alt="Survey-In-nauwkeurigheid-trendscherm"><br><sub>Survey-In-nauwkeurigheid — trend</sub>

## Status

De seriële link naar de VE2ZAZ FLL-controller is tegen echte hardware
geverifieerd. De UBX-link is omgezet van de LEA-5T naar de u-blox NEO-M8P-2
en nog niet op de echte module getest.
De volledige UI staat er nu: **10 QML-schermen** (LCARS-stijl, 720×720,
swipebaar) — Overview, Skyplot, FLL-state, GPS-fix, analoge klok, digitale
klok, nauwkeurigheid-trend (Δf/f), lampveroudering-trend,
temperatuur-trend en Survey-In-nauwkeurigheid-trend.

De TSic 506F-temperatuursensor (GPIO17) is tegen echte hardware
geverifieerd, inclusief recente fixes voor valse temperatuur-sprong-
afwijzingen bij geburste signalen en automatisch herstel bij een
vastgelopen baseline. De BITE-lock-detect-driver (GPIO27, Efratom LPRO-101
J1-pin 6, "Atomic lock"/"Warm-up") is klaar maar **nog niet empirisch tegen
echte hardware getest**. De I2C-ADC-driver (MCP3426) staat er klaar maar is
nog niet bekabeld — Wilfred maakt nog de PCB — dus de lamp-/xtal-spanning
op het scherm is voorlopig een placeholder ("—").

Recent toegevoegd: 180°-schermrotatie en een handmatige alarm-latch-reset
(tik-functie op de FLL-statuspagina).

## Bouwen (op de Raspberry Pi)

Vereist: Qt6 (Core + SerialPort + Quick), CMake ≥ 3.16, een C++17-compiler,
en libpigpio (voor de TSic 506F-temperatuursensor, ZACwire via GPIO).

```sh
sudo apt install qt6-base-dev qt6-serialport-dev qt6-declarative-dev cmake build-essential
git clone https://github.com/Wilfred-Swinkels/gpsdo-monitor.git
cd gpsdo-monitor
cmake -B build
cmake --build build
```

Als `qt6-declarative-dev` niet bestaat onder die naam op jouw Raspberry Pi OS-
versie: zoek met `apt search qt6 | grep -i quick` naar het juiste pakket
(vaak iets als `qt6-quick-dev` of `qt6-declarative`).

**pigpio — GEEN apt-pakket meer op Bookworm, éénmalig zelf bouwen vóór de
eerste `cmake --build`.** Fout hierboven overgeslagen? Op oudere Raspberry
Pi OS-versies (t/m Bullseye) leverde Raspberry Pi's eigen apt-repo een
kant-en-klaar `pigpio`-pakket met `pigpio.h` erbij — dat pakket bestaat niet
meer op Bookworm (er is geen `libpigpio-dev` op Raspberry Pi OS; dat is een
package-naam die op sommige andere Debian/Ubuntu-varianten iets heel anders
levert — de socket-client-headers voor de `pigpiod`-daemon, niet
`pigpio.h`). Eén keer zelf bouwen vanaf de officiële broncode volstaat:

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

Dit zet `pigpio.h` in `/usr/local/include` en `libpigpio.so`/`.a` in
`/usr/local/lib` — standaard zoekpaden, dus `cmake --build build` vindt ze
daarna gewoon. Werkt ongewijzigd op de Pi 3B+ (BCM2837) — dit is puur een
Bookworm-pakketverdwijning, geen functionele breuk; **let op: pigpio werkt
sowieso NIET op een Pi 5** (andere GPIO-hardware/RP1-chip), maar dat is hier
niet van toepassing.

**Let op — pigpiod-daemon uitzetten indien geïnstalleerd.** `Tsic506Driver`
linkt rechtstreeks tegen libpigpio (geen `pigpiod`) en praat zelf met
`/dev/gpiomem`. Als de `pigpiod`-systemd-service ook draait, botsen de twee
op dezelfde GPIO-hardware: `sudo systemctl disable --now pigpiod` als die
per ongeluk actief staat.

## De echte UI draaien

Op de eigenlijke Pi-console (KMS/DRM, geen X/Wayland) draait `gpsdo_app` via
het `eglfs`-platform-plugin, met de cursor uitgezet:

```sh
QT_QPA_PLATFORM=eglfs QT_QPA_EGLFS_HIDECURSOR=1 ./build/gpsdo_app \
    --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0 --tsic 17 --adc /dev/i2c-1 --bite 27
```

Opent een 720×720 venster met de swipebare 10-pagina-UI: Overview
(lock-status LOCKED/UNLOCKED/HOLDOVER/DISABLED met LCARS-kleurcodering,
Δf/f-nauwkeurigheid, DAC-waarde, 2×3 GPS-grid), Skyplot, FLL-state,
GPS-fix, analoge klok, digitale klok, nauwkeurigheid-trend (Δf/f),
lampveroudering-trend, temperatuur-trend en Survey-In-nauwkeurigheid-
trend. `--fll-gpio-tx`/`--fll-gpio-rx`, `--gps`, `--tsic`, `--adc` en
`--bite` zijn allemaal optioneel — laat je er een weg, dan
blijft het bijbehorende deel van het scherm op "—" staan i.p.v. dat het
programma crasht. `--tsic`/`--bite` vereisen root (pigpio praat
rechtstreeks met `/dev/gpiomem`).

**Kortere starter — `run.sh`** regelt bovenstaande `cd`+env-vars+commando in
één keer (net als een DOS-batchbestand):

```sh
./run.sh
```

Eenmalig instellen als los systeemcommando, zodat je overal gewoon
`gpsdo-monitor` kunt typen (ook buiten deze map):

```sh
chmod +x run.sh
sudo ln -s "$(pwd)/run.sh" /usr/local/bin/gpsdo-monitor
```

Daarna start `gpsdo-monitor` de app vanaf elke directory — het script zoekt
zelf zijn locatie op en `cd`'t daarnaartoe, dus dit hoeft maar één keer.
Extra argumenten worden doorgegeven, bv. `gpsdo-monitor --reset-survey-in`.

De QML-bestanden (`qml/*.qml`) worden rechtstreeks van schijf geladen, dus
een QML-only wijziging testen op de Pi is gewoon `git pull` — geen
herbouwen nodig, alleen `gpsdo_app` (of `gpsdo-monitor`) opnieuw starten.

**Let op — handmatig starten via een SSH-sessie geeft `Permission denied`.**
`./run.sh`/`gpsdo-monitor` rechtstreeks over SSH draaien loopt tegen twee
permissieproblemen aan die er bij een fysieke, lokale console-sessie niet
zijn: de seriële poorten (`Permission error while locking the device`,
normaal group `dialout`) en het HDMI-scherm zelf (`Could not set/queue DRM
mode/page flip ... Permission denied` — `systemd-logind` geeft eglfs/KMS-
toegang tot `/dev/dri/card0` dynamisch alleen aan de actieve lokale
("seat0") sessie, niet automatisch aan SSH). Zie "Automatisch starten bij
boot" hieronder voor de structurele oplossing — die omzeilt dit door de UI
als systemd-service te draaien i.p.v. handmatig vanuit een shell.

## Automatisch starten bij boot

Voor het toestel dat gewoon standalone moet draaien (touchscreen aan, geen
laptop/SSH nodig): `systemd/gpsdo-monitor.service` start `run.sh`
automatisch bij het opstarten, herstart 'm zelf bij een crash, en draait
als `root` — dat omzeilt in één keer zowel het seriële-poort- als het
DRM/seat-permissieprobleem hierboven (root heeft altijd toegang tot elk
device-node). `Environment=HOME=/home/wilfred` in de unit zorgt dat de
opgeslagen-Time-Mode-positie (`TimeModeSupervisor`, zie de projectbrief)
toch onder wilfreds eigen homedir blijft staan, ook al draait het proces
technisch als root.

```sh
sudo cp systemd/gpsdo-monitor.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now gpsdo-monitor.service
```

Status/logs bekijken:

```sh
systemctl status gpsdo-monitor
journalctl -u gpsdo-monitor -f
```

**Voor handmatig testen/debuggen** (bv. na een `git pull`+rebuild) moet de
service eerst gestopt worden — anders probeert een handmatige `./run.sh`
hetzelfde DRM-scherm te pakken dat de service al vasthoudt, en faalt:

```sh
sudo systemctl stop gpsdo-monitor
./run.sh                          # handmatig testen
sudo systemctl start gpsdo-monitor # weer aanzetten als je klaar bent
```

## Smoke-test zonder UI

```sh
sudo ./build/gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6   # PIC18F2220 (VE2ZAZ-firmware) op Wilfreds HAT
./build/gpsdo_test_cli --gps /dev/serial0
./build/gpsdo_test_cli --adc /dev/i2c-1
sudo ./build/gpsdo_test_cli --tsic 17   # 17 = Wilfreds gekozen GPIO voor de TSic 506F
sudo ./build/gpsdo_test_cli --bite 27   # 27 = BITE-lock-detect (Efratom LPRO-101 J1-pin 6)
sudo ./build/gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0
```

Print live de FLL-statusregels, GPS-fix/satellietdata, ADC-spanningen,
TSic506-temperatuur en/of BITE-lock-status naar stdout — handig om de
bekabeling en drivers te verifiëren los van de UI. De VE2ZAZ (PIC18F2220
op Wilfreds HAT) hangt bit-bang-seriëel aan GPIO5 (Pi-TX)/GPIO6 (Pi-RX,
vereist root voor pigpio), de u-blox NEO-M8P zit op de UART van de Pi
(GPIO14 = TX,
GPIO15 = RX, 9600 baud) en is `/dev/serial0`. Zet daarvoor de seriële poort
aan en de login-console uit: `sudo raspi-config nonint do_serial_hw 0` en
`sudo raspi-config nonint do_serial_cons 1`, daarna herstarten. De 1PPS komt
binnen op GPIO13 (pin 33); de app gebruikt die nog niet. `--tsic`/`--bite` hebben root nodig (pigpio praat rechtstreeks
met `/dev/gpiomem`).

## Snel itereren

```sh
git pull && cmake --build build && ./run.sh
```

## Bestanden

- `src/FllLink.h` / `src/FllLink.cpp` — bit-bang-seriële link (GPIO5/6 via
  pigpio, PIC18F2220 met VE2ZAZ-firmware op Wilfreds HAT) + snel-lock-
  strategie (M02/S000A → M01/S0200) voor de VE2ZAZ GPS Std FLL-controller.
- `src/GpsLink.h` / `src/GpsLink.cpp` — UBX-link naar de u-blox NEO-M8P-2:
  NAV-SVINFO (skyplot, per-satelliet CN0), NAV-SOL + NAV-DOP (fix-type,
  aantal satellieten, HDOP/PDOP), plus GPS Time Mode (Survey-In/Fixed
  Mode) voor `TimeModeSupervisor`.
- `src/Mcp3426Adc.h` / `src/Mcp3426Adc.cpp` — I2C-driver voor de MCP3426
  ADC (lamp-/xtal-spanning van de LPRO-101), met stale-data-detectie. Nog
  niet bekabeld.
- `src/Tsic506Driver.h` / `src/Tsic506Driver.cpp` — ZACwire-driver (via
  pigpio, GPIO-edge-interrupts) voor de IST AG TSic 506F-temperatuursensor
  (GPIO17), bedoeld om Δf/f-drift te correleren met omgevingstemperatuur
  bij de Rb-bron. Tegen echte hardware geverifieerd, inclusief herstel bij
  een vastgelopen baseline en filtering van valse sprong-afwijzingen door
  geburste signalen.
- `src/BiteLockDriver.h` / `src/BiteLockDriver.cpp` — pigpio-edge-driver
  voor het BITE-lock-detect-signaal van de Efratom LPRO-101 (J1-pin 6,
  GPIO27 via spanningsdeler): LOW = "Atomic lock", HIGH = "Warm-up". Nog
  niet empirisch tegen echte hardware getest.
- `src/PigpioGuard.h` / `src/PigpioGuard.cpp` — proces-breed, ref-geteld
  beheer van pigpio's `gpioInitialise()`/`gpioTerminate()`, zodat
  Tsic506Driver en BiteLockDriver (beide pigpio-gebruikers in hetzelfde
  proces) elkaar niet per ongeluk afsluiten.
- `src/main_test_cli.cpp` — CLI-smoke-test-programma (`--fll`, `--gps`,
  `--adc`, `--tsic`, `--bite`), geen UI.
- `app/GpsdoModel.h` / `app/GpsdoModel.cpp` — vertaallaag tussen
  FllLink/GpsLink/Mcp3426Adc/Tsic506Driver/BiteLockDriver en de QML-UI
  (properties als `lockLabel`, `accuracyText`, `satsUsed`, `alarmText`,
  `accHistory`, ...), incl. de handmatige alarm-latch-reset
  (`clearFllAlarm()`).
- `app/TimeModeSupervisor.h` / `app/TimeModeSupervisor.cpp` — automatische
  orkestratie boven op GpsLink's GPS Time Mode-functies: verifieert bij
  elke app-start (zodra `--gps` is opgegeven) of de antenne is verplaatst,
  zonder aparte CLI-vlag.
- `app/main.cpp` — QGuiApplication + QQmlApplicationEngine, parst de
  CLI-argumenten (`--fll`/`--gps`/`--tsic`/`--adc`/`--bite`/
  `--reset-survey-in`/...), opent de links/drivers en laadt `qml/main.qml`.
- `qml/main.qml` — LCARS-kaderwerk (header met klok, linkerrail, footer)
  rond de 9 pagina's, met swipe-navigatie en 180°-schermrotatie.
- `qml/OverviewPage.qml` — pagina 1: lock-hero, accuracy-strip,
  lamp-/xtal-placeholder, 2×3 stat-grid.
- `qml/SkyplotPage.qml` — pagina 2: polair diagram van alle zichtbare
  satellieten (NAV-SVINFO), gekleurd naar CN0, met sterrenbeelden-overlay.
- `qml/FllStatePage.qml` — pagina 3: vier status-tiles
  (Locked/Unlocked/Holdover/Disabled), 2×3-detailgrid, ruwe VE2ZAZ-regel.
- `qml/GpsFixPage.qml` — pagina 4: fix type/HDOP/sats-tiles plus een
  balkendiagram van de top-8 satellieten op CN0.
- `qml/ChronoAnalogPage.qml` — pagina 5: analoge klok (Canvas), UTC/LOKAAL
  aan weerszijden, stardate-regel.
- `qml/ChronoDigitalPage.qml` — pagina 6: digitale klok, lokale tijd en UTC
  boven elkaar, H/M/S-blokken met knipperende scheidingstekens.
- `qml/AccuracyTrendPage.qml` — pagina 7: Δf/f-nauwkeurigheid-trend
  (logaritmisch), zoombaar venster in minuten, plot van het lopend
  gemiddelde uit `gpsdoModel.accHistory`.
- `qml/LampAgingPage.qml` — pagina 8: lampspanning-veroudering (lineair,
  zoom in dagen), los van de live Overview-waarde — wacht op de MCP3426.
- `qml/TemperatureTrendPage.qml` — pagina 9: "Base plate"-temperatuur-trend
  (TSic 506F), zelfde readout+zoom+chart-patroon als AccuracyTrendPage.
- `qml/SurveyAccuracyTrendPage.qml` — pagina 10: GPS Survey-In-3D-
  nauwkeurigheid-trend (lineair, zoom in uren), uit
  `gpsdoModel.surveyInAccHistory` — leegt zichzelf bij elke verse
  Survey-In-start (zie `GpsdoModel::onSurveyIn()`).
- `qml/TrendChart.qml` — herbruikbare Canvas-trendgrafiek (log-Y en
  lineair-Y) met raster, asaanduidingen en tooltip-op-tik/sleep.
- `qml/DataTile.qml` — herbruikbare waarde-boven/label-onder-tegel voor
  FLL-state/GPS-fix/nauwkeurigheid, incl. tappable-variant (alarm-reset).
- `qml/StatTile.qml` — herbruikbare label+waarde-tegel (Overview-stijl).
- `qml/ZoomToggle.qml` — herbruikbare tijdvenster-schakelaar voor de
  trend-pagina's.
- `qml/BackgroundGlow.qml` / `qml/StarField.qml` — decoratieve LCARS-
  achtergrondelementen.
- `qml/PageTitle.qml` — herbruikbare paginatitel-header.
