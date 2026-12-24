// main.cpp — the real QML app (LCARS-style Overview screen, 480x480).
//
// Loads QML directly from disk (QUrl::fromLocalFile), not via the Qt
// Resource System — deliberate, for two reasons: (1) no dependency on
// qt_add_qml_module()/QML cachegen, whose exact CMake API differs per
// Qt6 minor version and which I can't verify here against the real Pi
// Qt version; (2) this lets QML-only changes be tested on the Pi just by
// 'git pull'-ing, without needing a rebuild — fits the "iterate fast"
// workflow of this whole project.
//
// Usage:
//   gpsdo_app --fll-gpio-tx 5 --fll-gpio-rx 6 --gps /dev/serial0 --tsic 17 \
//             --adc /dev/i2c-1 --bite 27
//
// --fll-gpio-tx/--fll-gpio-rx: BCM GPIOs to/from the PIC18F2220
// (VE2ZAZ firmware) on Wilfred's HAT, bit-bang serial via pigpio (4800 8N1
// — see FllLink.h). Fully replaces the old --fll <device>/USB-TTL route
// now that the definitive HAT version is under construction. Give both
// together, otherwise the FLL tile stays empty. Requires root.
//
// --skip-time-mode: skip TimeModeSupervisor (no Survey-In/Fixed handling)
// — useful for testing GPS fix/satellite data without starting a 24h
// Survey-In or disrupting an existing one.
//
// --tsic <gpio>: BCM GPIO of the TSic 506F ZACwire temperature sensor
// ("Base plate" tile on Overview + the temperature trend page) — requires
// root (pigpio talks directly to /dev/gpiomem), so then the whole app runs
// as root (`sudo ./gpsdo_app ... --tsic 17`). Optional, just like --fll/
// --gps: omitting it leaves that tile/page empty instead of crashing the
// app. See Tsic506Driver.h for the full (empirically validated,
// 18-08-2026) protocol/bugfix history.
//
// --adc <i2c-device> [--adc-addr <hex>]: I2C bus of the MCP3426 (LPRO-101
// lamp/xtal voltage, J1 pin 5/9 via a 33k/5.6k voltage divider — see
// Mcp3426Adc.h/the project brief section "Voltage dividers"). The standard
// I2C1 on the Pi header is `/dev/i2c-1`; --adc-addr default 0x68 ("A0"
// suffix). Also optional, just like --tsic. **Not yet empirically tested
// against real hardware** — adjust the I2C address if the actually
// purchased part number has a different suffix.
//
// --bite <gpio>: BCM GPIO of the BITE lock-detect signal (LPRO-101 J1
// pin 6, via a 3.0k/5.6k level divider — see BiteLockDriver.h). Wilfred's
// decided pin: 27. Replaces the fix-type tile on Overview with "Atomic
// lock"/"Warm-up". Also optional; **not yet empirically tested against
// real hardware** — use `gpsdo_test_cli --bite 27` to verify this on its
// own before fully relying on it here (same order as was followed for the
// TSic 506F at the time).
//
// GPS Time Mode (Survey-In / Fixed Mode, see GpsLink.h/TimeModeSupervisor.h):
// fully AUTOMATIC, no CLI flag needed — at Wilfred's explicit request ("I
// don't want to do extra CLI handling, this has to happen automatically
// when the program starts"). As soon as --gps is given and the port opens,
// TimeModeSupervisor handles this itself on EVERY app start:
//   - Module Disabled (lost power)?    -> if a position from a full
//     Survey-In is saved: checks it against a fresh fix (2 minutes, up to
//     30 if in doubt) and restores Fixed Mode; otherwise starts a Survey-In.
//   - Survey-In already running?       -> leaves it alone.
//   - Module already Fixed?            -> briefly goes back to a plain 3D
//     fix, verifies position against the previously saved reference; no
//     (relevant) deviation -> Fixed Mode restored immediately; deviation
//     found -> automatically starts a fresh Survey-In.
// So on EVERY restart while the module is already Fixed, this costs a
// brief Time Mode interruption (typically 2 minutes) — a
// deliberate trade-off, accepted by Wilfred, against staying completely
// idle. --survey-in-min-duration-s/--survey-in-accuracy-m/--verify-position-
// threshold-m remain optional tuning flags with sensible defaults (24h/
// 2.0m/5.0m) — never required. --reset-survey-in remains available as a
// deliberate, manual "I'm sure the antenna has moved" action that skips
// the automatic distance-threshold check.

#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QCommandLineParser>
#include <QCommandLineOption>
#include <QUrl>
#include <QTextStream>
#include <QDebug>
#include <QTimer>
#include <QQuickWindow>
#include <QDir>
#include <QImage>
#include <functional>
#include <memory>

#include "FllLink.h"
#include "GpsLink.h"
#include "Tsic506Driver.h"
#include "Mcp3426Adc.h"
#include "BiteLockDriver.h"
#include "GpsdoModel.h"
#include "TimeModeSupervisor.h"

#ifndef QML_DIR
#error "QML_DIR must be defined by CMakeLists.txt (path to the qml/ directory in the source tree)"
#endif

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("gpsdo_app"));

    QCommandLineParser parser;
    parser.setApplicationDescription("GPSDO monitor - LCARS-style UI");
    parser.addHelpOption();

    QCommandLineOption fllTxOpt("fll-gpio-tx",
        "BCM GPIO number of the Pi TX pin to the PIC18F2220 (VE2ZAZ firmware) on Wilfred's HAT, "
        "bit-bang serial via pigpio (no hardware UART) — current wiring: 5. Requires root. "
        "Must be given together with --fll-gpio-rx.", "gpio");
    QCommandLineOption fllRxOpt("fll-gpio-rx",
        "BCM GPIO number of the Pi RX pin from the PIC18F2220 — current wiring: 6.", "gpio");
    QCommandLineOption gpsOpt("gps", "Serial port to the u-blox NEO-M8P (e.g. /dev/serial0)", "device");
    QCommandLineOption skipTimeModeOpt("skip-time-mode",
        "Skip the automatic Survey-In/Fixed handling (TimeModeSupervisor is not invoked) — handy "
        "for testing GPS fix/satellite data without starting/disrupting a 24h Survey-In.");
    QCommandLineOption surveyInMinDurOpt("survey-in-min-duration-s",
        "Minimum Survey-In duration in seconds, regardless of how quickly the requested accuracy "
        "is already reached (default: 86400 = 24 hours)", "seconds", "86400");
    QCommandLineOption surveyInAccOpt("survey-in-accuracy-m",
        "Required 3D position accuracy in meters for Survey-In to stop (default: 2.0)",
        "meters", "2.0");
    QCommandLineOption resetSurveyInOpt("reset-survey-in",
        "Force a FRESH Survey-In, even if a valid result/Fixed Mode is already active - use this "
        "deliberately after the antenna has been physically moved (skips the automatic "
        "distance-threshold check).");
    QCommandLineOption verifyThresholdOpt("verify-position-threshold-m",
        "From how many meters of deviation the automatic startup verification considers the "
        "antenna to have moved (default: 5.0)", "meters", "5.0");
    QCommandLineOption tsicOpt("tsic",
        "BCM GPIO number of the TSic 506F ZACwire signal pin for the \"Base plate\" temperature "
        "(Wilfred's chosen pin: 17) — requires root (pigpio talks directly to /dev/gpiomem). "
        "Omitting it leaves the temperature tile/trend page empty.", "gpio");
    QCommandLineOption adcOpt("adc",
        "I2C device for the MCP3426 (lamp/xtal voltage, e.g. /dev/i2c-1). Omitting it leaves the "
        "lamp/xtal tiles and the aging trend page empty.", "device");
    QCommandLineOption adcAddrOpt("adc-addr",
        "I2C address of the MCP3426 in hex (default 0x68 = suffix A0)", "addr", "0x68");
    QCommandLineOption biteOpt("bite",
        "BCM GPIO number of the BITE lock-detect signal (LPRO-101 J1 pin 6, via a level divider — "
        "Wilfred's decided pin: 27). Replaces the fix-type tile on Overview with "
        "\"Atomic lock\"/\"Warm-up\". Omitting it leaves that tile empty.", "gpio");
    QCommandLineOption lampHistoryOpt("lamp-history",
        "Path to the CSV file where the once-per-hour lamp-voltage aging history is persisted "
        "(18-08-2026, otherwise the trend fragments on every restart). Relative path = relative "
        "to the working directory (run.sh cd's to its own script directory, so in practice the "
        "repo root). File is created if it doesn't exist yet.", "path", "lamp_history.csv");
    QCommandLineOption screenshotDirOpt("screenshot-dir",
        "TEMPORARY (03-09-2026, for documentation): take a PNG screenshot of each of the 10 "
        "pages and save them to this directory, then automatically quit the app.", "dir");
    parser.addOption(fllTxOpt);
    parser.addOption(fllRxOpt);
    parser.addOption(gpsOpt);
    parser.addOption(skipTimeModeOpt);
    parser.addOption(surveyInMinDurOpt);
    parser.addOption(surveyInAccOpt);
    parser.addOption(resetSurveyInOpt);
    parser.addOption(verifyThresholdOpt);
    parser.addOption(tsicOpt);
    parser.addOption(adcOpt);
    parser.addOption(adcAddrOpt);
    parser.addOption(biteOpt);
    parser.addOption(lampHistoryOpt);
    parser.addOption(screenshotDirOpt);
    parser.process(app);

    FllLink fllLink;
    GpsLink gpsLink;
    Tsic506Driver tsicDriver;
    Mcp3426Adc adc;
    BiteLockDriver biteLockDriver;
    GpsdoModel gpsdoModel;
    gpsdoModel.attachFllLink(&fllLink);
    gpsdoModel.attachGpsLink(&gpsLink);
    gpsdoModel.attachTsic506(&tsicDriver);
    gpsdoModel.attachAdc(&adc);
    gpsdoModel.attachBiteLock(&biteLockDriver);

    // Before adc.start() below: load existing lampHistory (if present) so
    // the aging trend survives a restart, and the once-per-hour throttle
    // continues from the last saved point instead of immediately pushing
    // a new point right after every restart. Independent of --adc:
    // harmless if the ADC isn't used (nothing is ever written to it then).
    gpsdoModel.loadLampHistory(parser.value(lampHistoryOpt));

    // Created unconditionally (no CLI flag needed anymore, see the
    // explanation at the top of this file) — just a stack object like
    // fllLink/gpsLink/gpsdoModel above, no QObject parent needed (lifetime
    // simply follows main()'s scope, like the rest). Harmless if --gps
    // isn't used: begin() is then simply never called below, so nothing
    // happens.
    TimeModeSupervisor timeModeSupervisor(&gpsLink);

    if (parser.isSet(fllTxOpt) && parser.isSet(fllRxOpt)) {
        bool txOk = false, rxOk = false;
        const int fllTxGpio = parser.value(fllTxOpt).toInt(&txOk);
        const int fllRxGpio = parser.value(fllRxOpt).toInt(&rxOk);
        if (!txOk || !rxOk) {
            QTextStream(stderr) << "Warning: invalid --fll-gpio-tx/--fll-gpio-rx GPIO number, FLL tile stays empty.\n";
        } else if (!fllLink.open(fllTxGpio, fllRxGpio)) {
            QTextStream(stderr) << "Warning: could not open FLL GPIO link (tx=" << fllTxGpio
                                 << ", rx=" << fllRxGpio << ").\n";
        }
    } else if (parser.isSet(fllTxOpt) || parser.isSet(fllRxOpt)) {
        QTextStream(stderr) << "Warning: --fll-gpio-tx and --fll-gpio-rx must be given together, FLL tile stays empty.\n";
    } else {
        QTextStream(stderr) << "Warning: no --fll-gpio-tx/--fll-gpio-rx given, FLL tile stays empty.\n";
    }

    if (parser.isSet(tsicOpt)) {
        bool tsicOk = false;
        const int tsicGpio = parser.value(tsicOpt).toInt(&tsicOk);
        if (!tsicOk) {
            QTextStream(stderr) << "Warning: invalid --tsic GPIO number, \"Base plate\" tile stays empty.\n";
        } else {
            QObject::connect(&tsicDriver, &Tsic506Driver::errorOccurred, &app, [](const QString &msg) {
                QTextStream(stderr) << "TSic506 error: " << msg << "\n";
            });
            tsicDriver.start(tsicGpio);
        }
    } else {
        QTextStream(stderr) << "Warning: no --tsic given, \"Base plate\" tile stays empty.\n";
    }

    if (parser.isSet(adcOpt)) {
        bool addrOk = false;
        const quint8 adcAddr = static_cast<quint8>(parser.value(adcAddrOpt).toUShort(&addrOk, 16));
        if (!addrOk) {
            QTextStream(stderr) << "Warning: invalid --adc-addr, lamp/xtal tiles stay empty.\n";
        } else {
            QObject::connect(&adc, &Mcp3426Adc::errorOccurred, &app, [](const QString &msg) {
                QTextStream(stderr) << "MCP3426 error: " << msg << "\n";
            });

            // Channel assignment + voltage-divider sizing decided
            // 17-08-2026 (see the project brief section "Voltage dividers
            // — sizing"): CH1 = LAMP VOLTS (J1 pin 5), CH2 = CRYSTAL VOLTS
            // MONITOR (J1 pin 9), both via the same R1=33kΩ/R2=5.6kΩ
            // divider. dividerRatio = (R1+R2)/R2 — theoretical value, NOT
            // YET empirically calibrated against the actually built PCB
            // (see Mcp3426Adc.h: "determine empirically, don't guess").
            // Adjust here once Wilfred has verified the actual voltages
            // against the ADC reading with a multimeter.
            constexpr double kDividerRatio = (33.0 + 5.6) / 5.6;

            Mcp3426Adc::ChannelConfig lampCh;
            lampCh.channel = 1;
            lampCh.name = QStringLiteral("lamp");
            lampCh.dividerRatio = kDividerRatio;

            Mcp3426Adc::ChannelConfig xtalCh;
            xtalCh.channel = 2;
            xtalCh.name = QStringLiteral("xtal");
            xtalCh.dividerRatio = kDividerRatio;

            adc.start(parser.value(adcOpt), adcAddr, lampCh, xtalCh);
        }
    } else {
        QTextStream(stderr) << "Warning: no --adc given, lamp/xtal tiles stay empty.\n";
    }

    if (parser.isSet(biteOpt)) {
        bool biteOk = false;
        const int biteGpio = parser.value(biteOpt).toInt(&biteOk);
        if (!biteOk) {
            QTextStream(stderr) << "Warning: invalid --bite GPIO number, lock-status tile stays empty.\n";
        } else {
            QObject::connect(&biteLockDriver, &BiteLockDriver::errorOccurred, &app, [](const QString &msg) {
                QTextStream(stderr) << "BiteLockDriver error: " << msg << "\n";
            });
            biteLockDriver.start(biteGpio);
        }
    } else {
        QTextStream(stderr) << "Warning: no --bite given, lock-status tile stays empty.\n";
    }

    // Purely diagnostic: show in stderr which Time Mode status the module
    // actually reports back (0=Disabled/1=Survey-In/2=Fixed), regardless
    // of whether that leads to an action. gotTimeModeResponse below is
    // used by the timeout check further down: if this line NEVER appears,
    // it means the module isn't responding to our CFG-TMODE status
    // request (see that check for the possible causes).
    bool gotTimeModeResponse = false;
    QObject::connect(&gpsLink, &GpsLink::timeModeReported, &app, [&gotTimeModeResponse](quint8 mode) {
        gotTimeModeResponse = true;
        static const char *names[] = {"Disabled", "Survey-In", "Fixed"};
        const QString name = mode < 3 ? QString::fromLatin1(names[mode]) : QStringLiteral("unknown (%1)").arg(mode);
        QTextStream(stderr) << "GPS Time Mode (current state): " << name << "\n";
    });

    // Also purely diagnostic: the module confirms (ACK) or rejects (NAK)
    // every CFG message WE send — including our CFG-TMODE commands. Added
    // after discovering that the "current state" line above sometimes
    // didn't appear at all: this shows whether the module is actively
    // saying NO to Time Mode, instead of just staying silent.
    QObject::connect(&gpsLink, &GpsLink::ackReceived, &app, [](quint8 msgClass, quint8 msgId, bool acked) {
        if (msgClass == 0x06 && msgId == 0x71)
            QTextStream(stderr) << "GPS CFG-TMODE3 " << (acked ? "accepted (ACK)" : "REJECTED by module (NAK)") << "\n";
    });

    // Purely diagnostic: show what the module itself claims to be/support
    // (MON-VER, automatically polled by GpsLink::open()) — added to be
    // able to verify whether this physical module identifies itself as
    // "timing" capable, after CFG-TMODE turned out in practice to return
    // a NAK.
    QObject::connect(&gpsLink, &GpsLink::versionInfoReceived, &app,
                      [](const QString &sw, const QString &hw, const QStringList &extensions) {
        QTextStream(stderr) << "GPS MON-VER — software: " << sw << ", hardware: " << hw << "\n";
        for (const QString &ext : extensions)
            QTextStream(stderr) << "GPS MON-VER — extension: " << ext << "\n";
    });

    if (parser.isSet(gpsOpt)) {
        if (gpsLink.open(parser.value(gpsOpt))) {
            if (parser.isSet(skipTimeModeOpt)) {
                QTextStream(stderr) << "GPS Time Mode: skipped (--skip-time-mode) — "
                                        "fix/satellite data only, no Survey-In/Fixed handling.\n";
            } else {
                const quint32 minDurationS = parser.value(surveyInMinDurOpt).toUInt();
                const double accuracyM = parser.value(surveyInAccOpt).toDouble();
                // Required 3D variance in mm² = (desired stddev in mm)^2.
                const double accuracyMm = accuracyM * 1000.0;
                const quint32 varLimitMm2 = static_cast<quint32>(accuracyMm * accuracyMm);
                const double thresholdM = parser.value(verifyThresholdOpt).toDouble();

                if (parser.isSet(resetSurveyInOpt)) {
                    // Deliberate "antenna moved" action: first go back to
                    // Disabled, so that TimeModeSupervisor::begin() below
                    // (which always starts a Survey-In when Disabled) is
                    // guaranteed to start a fresh measurement instead of
                    // leaving the old result in place or first doing the
                    // automatic threshold check.
                    gpsLink.disableTimeMode();
                    QTextStream(stderr) << "Time Mode reset to Disabled (--reset-survey-in) — "
                                            "starting a fresh Survey-In.\n";
                }

                // Always active, no CLI flag needed — see the explanation
                // at the top of this file.
                timeModeSupervisor.begin(minDurationS, varLimitMm2, thresholdM,
                                          !parser.isSet(resetSurveyInOpt));
                QTextStream(stderr) << "GPS Time Mode: automatic Survey-In/Fixed verification REQUESTED "
                                        "(min " << minDurationS << "s, target accuracy " << accuracyM
                                     << "m, move threshold " << thresholdM << "m) — waiting for the "
                                        "module's response...\n";

                // Diagnostic timeout: if after 5s still no CFG-TMODE status
                // line has appeared at all (see gotTimeModeResponse above),
                // the module isn't responding to our status request at
                // all — so that's not a "not active" result but a failing
                // request, and that difference wasn't visible in the logs
                // without this line.
                QTimer::singleShot(5000, &app, [&gotTimeModeResponse]() {
                    if (!gotTimeModeResponse) {
                        QTextStream(stderr) << "Warning: no CFG-TMODE3 response received within 5s -- "
                                                "the module isn't responding to the Time Mode status "
                                                "request. Possible causes: this module doesn't actually "
                                                "support Time Mode, or there's a protocol problem. Also "
                                                "check whether an ACK/NAK line appeared.\n";
                    }
                });
            }
        } else {
            QTextStream(stderr) << "Warning: could not open GPS serial port: " << parser.value(gpsOpt) << "\n";
        }
    } else {
        QTextStream(stderr) << "Warning: no --gps given, GPS tile stays empty.\n";
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("gpsdoModel"), &gpsdoModel);

    const QString qmlDir = QStringLiteral(QML_DIR);
    const QUrl mainQmlUrl = QUrl::fromLocalFile(qmlDir + QStringLiteral("/main.qml"));

    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                      &app, []() { QCoreApplication::exit(-1); }, Qt::QueuedConnection);

    engine.load(mainQmlUrl);
    if (engine.rootObjects().isEmpty()) {
        QTextStream(stderr) << "Could not load QML from " << mainQmlUrl.toString() << "\n";
        return -1;
    }

    // TEMPORARY (03-09-2026, for documentation): --screenshot-dir
    // programmatically cycles through all 10 pages (via
    // pagesList.currentIndex, see objectName in main.qml) and
    // grabWindow()'s each page to a PNG. grabWindow() returns the RAW
    // window buffer, so AFTER the 180° content rotation (physical-mounting
    // compensation, see above in this file) — that's the mirror image of
    // what a human sees on the actual (physically mounted upside-down)
    // screen, so mirrored(true,true) (=rotate back 180°) below to get a
    // normally-readable PNG again. Remove once the screenshots have been
    // taken — not a permanent feature.
    if (parser.isSet(screenshotDirOpt)) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        QObject *pagesList = window ? window->findChild<QObject *>(QStringLiteral("pagesList")) : nullptr;
        if (!window || !pagesList) {
            QTextStream(stderr) << "screenshot-dir: could not find the QQuickWindow or pagesList.\n";
        } else {
            const QString dir = parser.value(screenshotDirOpt);
            QDir().mkpath(dir);
            static const QStringList names = {
                QStringLiteral("1_overview"), QStringLiteral("2_skyplot"),
                QStringLiteral("3_fllstate"), QStringLiteral("4_gpsfix"),
                QStringLiteral("5_chronoanalog"), QStringLiteral("6_chronodigital"),
                QStringLiteral("7_acctrend"), QStringLiteral("8_lampaging"),
                QStringLiteral("9_temptrend"), QStringLiteral("10_fllsettings")
            };
            auto index = std::make_shared<int>(0);
            auto stepFn = std::make_shared<std::function<void()>>();
            *stepFn = [=, &app]() {
                if (*index >= names.size()) {
                    QTextStream(stderr) << "screenshot-dir: done, " << names.size() << " pages saved.\n";
                    QCoreApplication::quit();
                    return;
                }
                pagesList->setProperty("currentIndex", *index);
                QTimer::singleShot(900, &app, [=]() {
                    QImage img = window->grabWindow();
                    img = img.mirrored(true, true); // see explanation above
                    const QString path = dir + QStringLiteral("/") + names[*index] + QStringLiteral(".png");
                    if (!img.save(path))
                        QTextStream(stderr) << "screenshot-dir: save failed: " << path << "\n";
                    else
                        QTextStream(stderr) << "screenshot-dir: saved " << path << "\n";
                    ++(*index);
                    (*stepFn)();
                });
            };
            QTimer::singleShot(20000, &app, [=]() { (*stepFn)(); }); // wait for the initial render/data first (the FLL connection sometimes took >9s)
        }
    }

    return app.exec();
}
