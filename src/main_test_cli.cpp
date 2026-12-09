// main_test_cli.cpp
//
// Klein smoke-test-programma zonder UI: opent FllLink, GpsLink, Mcp3426Adc
// en/of Tsic506Driver en print alles wat binnenkomt naar stdout. Bedoeld om
// de seriële links, de I2C-ADC en de ZACwire-temperatuursensor te
// verifiëren zodra de hardware fysiek aangesloten is — ruim vóór de echte
// QML-app er staat.
//
// Gebruik:
//   gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6
//   gpsdo_test_cli --gps /dev/ttyUSB1
//   gpsdo_test_cli --adc /dev/i2c-1 [--adc-addr 0x68]
//   gpsdo_test_cli --tsic 17       (BCM-GPIO-nummer, niet de pinheader-positie —
//                                    17 is Wilfreds gekozen pin voor de TSic 506F,
//                                    zie Tsic506Driver.h)
//   gpsdo_test_cli --bite 27      (BCM-GPIO-nummer van het BITE-lock-detect-
//                                    signaal, Wilfreds besloten pin: 27, zie
//                                    BiteLockDriver.h — NOG NIET hardware-getest)
//   gpsdo_test_cli --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/ttyUSB1
//
// --tsic/--bite vereisen root (pigpio praat rechtstreeks met /dev/gpiomem), dus:
//   sudo ./build/gpsdo_test_cli --tsic 17 --bite 27
//
// De MCP3426 (--adc) hangt aan de standaard I2C1-bus van de Pi (GPIO2=SDA/
// GPIO3=SCL, /dev/i2c-1) — geen apart GPIO-nummer nodig, dat ligt al vast
// aan het device-pad.

#include <QCoreApplication>
#include <QCommandLineParser>
#include <QCommandLineOption>
#include <QTextStream>
#include <QDebug>
#include <QStringList>
#include <QTimer>
#include <cmath>

#include "FllLink.h"
#include "Mcp3426Adc.h"
#include "GpsLink.h"
#include "Tsic506Driver.h"
#include "BiteLockDriver.h"

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription("GPSDO monitor - smoke test CLI (geen UI)");
    parser.addHelpOption();

    QCommandLineOption fllTxOpt("fll-gpio-tx", "BCM-GPIO Pi-TX naar de PIC18F2220 (VE2ZAZ-firmware), bit-bang via pigpio (huidige bedrading: 5)", "gpio");
    QCommandLineOption fllRxOpt("fll-gpio-rx", "BCM-GPIO Pi-RX vanaf de PIC18F2220 (huidige bedrading: 6)", "gpio");
    QCommandLineOption gpsOpt("gps", "Seriele poort naar de u-blox NEO-M8P (bv. /dev/serial0)", "device");
    QCommandLineOption disableTimeModeOpt("disable-time-mode",
        "Stuur eenmalig CFG-TMODE3 timeMode=Disabled naar de module (stopt een lopende Survey-In "
        "op de module zelf, i.t.t. alleen de app afsluiten) en sluit daarna af.");
    QCommandLineOption adcOpt("adc", "I2C-device voor de MCP3426 (bv. /dev/i2c-1)", "device");
    QCommandLineOption adcAddrOpt("adc-addr", "I2C-adres van de MCP3426 in hex (default 0x68 = suffix A0)", "addr", "0x68");
    QCommandLineOption tsicOpt("tsic", "BCM-GPIO-nummer van de TSic 506F ZACwire-signaalpin (Wilfreds gekozen pin: 17)", "gpio", "17");
    QCommandLineOption biteOpt("bite", "BCM-GPIO-nummer van het BITE-lock-detect-signaal (Wilfreds besloten pin: 27)", "gpio", "27");
    parser.addOption(fllTxOpt);
    parser.addOption(fllRxOpt);
    parser.addOption(gpsOpt);
    parser.addOption(disableTimeModeOpt);
    parser.addOption(adcOpt);
    parser.addOption(adcAddrOpt);
    parser.addOption(tsicOpt);
    parser.addOption(biteOpt);
    parser.process(app);

    const bool fllRequested = parser.isSet(fllTxOpt) || parser.isSet(fllRxOpt);
    if (!fllRequested && !parser.isSet(gpsOpt) && !parser.isSet(adcOpt) && !parser.isSet(tsicOpt) && !parser.isSet(biteOpt)) {
        QTextStream(stderr) << "Geef minstens --fll-gpio-tx+--fll-gpio-rx, --gps, --adc, --tsic of --bite op. Zie --help.\n";
        return 1;
    }

    FllLink fllLink;
    if (fllRequested) {
        bool txOk = false, rxOk = false;
        const int fllTxGpio = parser.value(fllTxOpt).toInt(&txOk);
        const int fllRxGpio = parser.value(fllRxOpt).toInt(&rxOk);
        if (!txOk || !rxOk) {
            QTextStream(stderr) << "Geef zowel --fll-gpio-tx als --fll-gpio-rx op (geldige GPIO-nummers).\n";
            return 1;
        }
        QObject::connect(&fllLink, &FllLink::statusUpdated, [](const FllStatus &s) {
            qInfo().noquote() << QStringLiteral("FLL state=%1 dac=0x%2 freq=0x%3 accum=%4 sampleCnt=%5")
                                      .arg(s.state)
                                      .arg(s.dacValue, 4, 16, QLatin1Char('0'))
                                      .arg(s.freqReadout, 4, 16, QLatin1Char('0'))
                                      .arg(s.accumFreqDiff)
                                      .arg(s.sampleCounter);
        });
        QObject::connect(&fllLink, &FllLink::lockAcquired, []() { qInfo() << "*** LOCK ACQUIRED ***"; });
        QObject::connect(&fllLink, &FllLink::lockLost, []() { qInfo() << "*** LOCK LOST ***"; });
        QObject::connect(&fllLink, &FllLink::rawLineReceived, [](const QByteArray &line) {
            qInfo().noquote() << "FLL raw:" << line;
        });
        QObject::connect(&fllLink, &FllLink::parseError, [](const QByteArray &line, const QString &reason) {
            qWarning().noquote() << QStringLiteral("FLL parse-fout (%1): %2").arg(reason, QString::fromLatin1(line));
        });

        if (!fllLink.open(fllTxGpio, fllRxGpio)) {
            QTextStream(stderr) << "Kon FLL GPIO-link niet openen.\n";
            return 1;
        }
    }

    GpsLink gpsLink;
    if (parser.isSet(gpsOpt)) {
        QObject::connect(&gpsLink, &GpsLink::fixUpdated, [](const GpsFix &f) {
            qInfo().noquote() << QStringLiteral("GPS fix=%1 ok=%2 sats=%3 hdop=%4 pdop=%5")
                                      .arg(f.fixType)
                                      .arg(f.fixOk)
                                      .arg(f.numSatellites)
                                      .arg(f.hdop, 0, 'f', 2)
                                      .arg(f.pdop, 0, 'f', 2);
        });
        QObject::connect(&gpsLink, &GpsLink::satellitesUpdated, [](const QList<GpsSatellite> &sats) {
            int used = 0;
            for (const auto &s : sats)
                if (s.usedInFix)
                    ++used;
            qInfo().noquote() << QStringLiteral("GPS sats: %1 zichtbaar, %2 gebruikt in fix")
                                      .arg(sats.size())
                                      .arg(used);
            for (const auto &s : sats) {
                qInfo().noquote() << QStringLiteral("  sv%1: elev=%2 azim=%3 cno=%4dBHz used=%5%6")
                                          .arg(s.svid)
                                          .arg(s.elevationDeg)
                                          .arg(s.azimuthDeg)
                                          .arg(s.cno)
                                          .arg(s.usedInFix)
                                          .arg(s.unhealthy ? " UNHEALTHY" : "");
            }
        });
        QObject::connect(&gpsLink, &GpsLink::versionInfoReceived,
                         [](const QString &sw, const QString &hw, const QStringList &ext) {
            qInfo().noquote() << "GPS MON-VER:" << sw << hw << ext.join(QStringLiteral(" | "));
        });
        QObject::connect(&gpsLink, &GpsLink::surveyInUpdated, [](const SurveyInStatus &s) {
            const double accM = std::sqrt(static_cast<double>(s.meanVarMm2)) / 1000.0;
            qInfo().noquote() << QStringLiteral("GPS survey-in: duur=%1s metingen=%2 geldig=%3 actief=%4 nauwkeurigheid=%5m")
                                      .arg(s.durationSec).arg(s.observations).arg(s.valid).arg(s.active)
                                      .arg(accM, 0, 'f', 3);
        });
        QObject::connect(&gpsLink, &GpsLink::errorOccurred, [](const QString &msg) {
            qWarning().noquote() << "GPS-fout:" << msg;
        });

        if (!gpsLink.open(parser.value(gpsOpt))) {
            QTextStream(stderr) << "Kon GPS-seriele poort niet openen.\n";
            return 1;
        }

        if (parser.isSet(disableTimeModeOpt)) {
            gpsLink.disableTimeMode();
            QTextStream(stderr) << "CFG-TMODE3 timeMode=Disabled verstuurd.\n";
            QTimer::singleShot(1000, &app, &QCoreApplication::quit);
        }
    }

    Mcp3426Adc adc;
    if (parser.isSet(adcOpt)) {
        bool ok = false;
        quint8 addr = static_cast<quint8>(parser.value(adcAddrOpt).toUShort(&ok, 16));
        if (!ok)
            addr = 0x68;

        QObject::connect(&adc, &Mcp3426Adc::voltageRead, [](const QString &name, double v, qint16 raw) {
            qInfo().noquote() << QStringLiteral("ADC %1: %2 V (raw=%3)")
                                      .arg(name)
                                      .arg(v, 0, 'f', 4)
                                      .arg(raw);
        });
        QObject::connect(&adc, &Mcp3426Adc::errorOccurred, [](const QString &msg) {
            qWarning().noquote() << "ADC-fout:" << msg;
        });

        // R1=33kΩ/R2=5,6kΩ-deler, besloten 17-08-2026 (zie de projectbrief-
        // sectie "Spanningsdelers — dimensionering"), PCB + bekabeling
        // klaar 18-08-2026. dividerRatio = (R1+R2)/R2 — nog de THEORETISCHE
        // waarde, NOG NIET empirisch gekalibreerd tegen de echte gebouwde
        // PCB met een multimeter op de echte J1-pinnen 5 (lamp) en 9 (xtal)
        // — zie Mcp3426Adc.h ("empirisch bepalen, niet gokken"). Pas aan
        // zodra dat gebeurd is.
        const double dividerRatio = (33.0 + 5.6) / 5.6;

        Mcp3426Adc::ChannelConfig ch1;
        ch1.channel = 1;
        ch1.name = QStringLiteral("lamp");
        ch1.dividerRatio = dividerRatio;

        Mcp3426Adc::ChannelConfig ch2;
        ch2.channel = 2;
        ch2.name = QStringLiteral("xtal");
        ch2.dividerRatio = dividerRatio;

        adc.start(parser.value(adcOpt), addr, ch1, ch2);
    }

    Tsic506Driver tsic;
    if (parser.isSet(tsicOpt)) {
        bool ok = false;
        const int gpio = parser.value(tsicOpt).toInt(&ok);
        if (!ok) {
            QTextStream(stderr) << "Ongeldig --tsic GPIO-nummer.\n";
            return 1;
        }

        QObject::connect(&tsic, &Tsic506Driver::temperatureRead, [](double celsius, quint16 raw) {
            qInfo().noquote() << QStringLiteral("TSic506: %1 °C (raw=%2)")
                                      .arg(celsius, 0, 'f', 3)
                                      .arg(raw);
        });
        QObject::connect(&tsic, &Tsic506Driver::errorOccurred, [](const QString &msg) {
            qWarning().noquote() << "TSic506-fout:" << msg;
        });
        // Diagnose (18-08-2026): rauwe Tstrobe + per-bit lage-fase-duren
        // voor ELK gedecodeerd byte (geslaagd én mislukt), om de resterende
        // ZACwire-decodeerfouten te kunnen onderzoeken — zie Tsic506Driver.h.
        QObject::connect(&tsic, &Tsic506Driver::byteDecoded,
                          [](quint32 strobeUs, QVector<quint32> bitDurationsUs, quint8 byteValue, bool parityOk) {
            QStringList durs;
            for (quint32 d : bitDurationsUs)
                durs << QString::number(d);
            qDebug().noquote() << QStringLiteral("TSic506-debug: Tstrobe=%1us byte=0b%2 pariteitOK=%3 duren=[%4]")
                                       .arg(strobeUs)
                                       .arg(static_cast<int>(byteValue), 8, 2, QChar('0'))
                                       .arg(parityOk ? "ja" : "NEE")
                                       .arg(durs.join(","));
        });

        tsic.start(gpio);
    }

    BiteLockDriver bite;
    if (parser.isSet(biteOpt)) {
        bool ok = false;
        const int gpio = parser.value(biteOpt).toInt(&ok);
        if (!ok) {
            QTextStream(stderr) << "Ongeldig --bite GPIO-nummer.\n";
            return 1;
        }

        QObject::connect(&bite, &BiteLockDriver::lockChanged, [](bool locked) {
            qInfo().noquote() << QStringLiteral("BITE: %1 (%2)")
                                      .arg(locked ? "LOCKED" : "UNLOCKED/opwarmen")
                                      .arg(locked ? "Atomic lock" : "Warm-up");
        });
        QObject::connect(&bite, &BiteLockDriver::errorOccurred, [](const QString &msg) {
            qWarning().noquote() << "BiteLockDriver-fout:" << msg;
        });

        bite.start(gpio);
    }

    return app.exec();
}
