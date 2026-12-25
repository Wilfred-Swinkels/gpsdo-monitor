#pragma once
//
// GpsdoModel.h — central data model that brings FllLink and GpsLink
// together into QML-friendly properties for all pages of the UI. Does no
// I/O itself — purely a "translation layer" between the two serial links
// and the UI.
//
// Extended relative to the first version (which only fed Overview) with:
//  - the full satellite list (skyplot + GPS fix bar chart)
//  - detailed FLL fields + the raw status line (FLL state page)
//  - a growing Δf/f history (accuracy trend page)
//  - lamp/xtal voltage + a once-per-hour lamp-voltage aging history
//    (MCP3426, PCB + wiring ready 18-08-2026, see attachAdc())
//  - a "Base plate" temperature (TSic 506F, see attachTsic506())
//  - BITE lock detect ("Atomic lock"/"Warm-up", see attachBiteLock())

#include <QObject>
#include <QString>
#include <QList>
#include <QVariantList>
#include <QVariantMap>
#include <QTimer>

#include "FllLink.h"
#include "GpsLink.h"
#include "Tsic506Driver.h"
#include "Mcp3426Adc.h"
#include "BiteLockDriver.h"

class GpsdoModel : public QObject {
    Q_OBJECT

    // --- VE2ZAZ / FllLink ----------------------------------------------
    Q_PROPERTY(bool hasFllData READ hasFllData NOTIFY fllChanged)
    Q_PROPERTY(QString lockState READ lockState NOTIFY fllChanged)     // "L"/"U"/"H"/"D"/"—"
    Q_PROPERTY(QString lockLabel READ lockLabel NOTIFY fllChanged)     // "Locked"/.../"No data"
    Q_PROPERTY(QString lockSubText READ lockSubText NOTIFY fllChanged)
    Q_PROPERTY(QString dacHex READ dacHex NOTIFY fllChanged)
    Q_PROPERTY(QString accuracyText READ accuracyText NOTIFY fllChanged)
    // Slowly refining average of accuracyText's underlying Δf/f value,
    // built up since the start of the CURRENT uninterrupted L period
    // (reset on every Unlocked/Holdover) — gradually averages out the
    // 6.25e-9 quantization of a single 16s sample. See the explanation at
    // computeAccuracyAvgValue() in the .cpp.
    Q_PROPERTY(QString accuracyAvgText READ accuracyAvgText NOTIFY fllChanged)

    // Detailed FLL fields, for the FLL state page (osc grid + status tiles).
    Q_PROPERTY(QString freqReadoutHex READ freqReadoutHex NOTIFY fllChanged)
    Q_PROPERTY(QString sampleCounterHex READ sampleCounterHex NOTIFY fllChanged)
    Q_PROPERTY(QString accumDiffHex READ accumDiffHex NOTIFY fllChanged)
    Q_PROPERTY(QString holdoverHex READ holdoverHex NOTIFY fllChanged)
    Q_PROPERTY(QString alarmText READ alarmText NOTIFY fllChanged)
    Q_PROPERTY(QString rawFllLine READ rawFllLine NOTIFY rawFllLineChanged)

    // --- FLL settings (N/L/H/W/F bench tuning, 12-12-2026) --------------------
    // Exposes exactly the 5 parameters the manual calls out as needing
    // empirical per-GPS/VCXO tuning (section 4.4.4, see FllLink.h) via a
    // dedicated touchscreen settings page — deliberately NOT exposing S/M
    // (already managed automatically by FllLink's acquisition logic) or O/X
    // (10MHz output mode / VCXO slope sign: getting either wrong risks
    // disabling the output or inverting the control-loop direction, a
    // different risk category than the other five). Unlike the FllStatus-
    // backed properties above, the VE2ZAZ does NOT report these on its own
    // 16s cadence — only in direct response to a "P" request — so
    // hasFllParameters() stays false until requestFllParameters() has been
    // called at least once (see FllSettingsPage.qml's Component.onCompleted).
    Q_PROPERTY(bool hasFllParameters READ hasFllParameters NOTIFY fllParametersChanged)
    Q_PROPERTY(int fllNegateThreshold READ fllNegateThreshold NOTIFY fllParametersChanged)
    Q_PROPERTY(int fllLockLimitThreshold READ fllLockLimitThreshold NOTIFY fllParametersChanged)
    Q_PROPERTY(int fllHoldoverThreshold READ fllHoldoverThreshold NOTIFY fllParametersChanged)
    Q_PROPERTY(int fllHoldoverWait READ fllHoldoverWait NOTIFY fllParametersChanged)
    Q_PROPERTY(int fllFineCoarseThreshold READ fllFineCoarseThreshold NOTIFY fllParametersChanged)

    // --- NEO-M8P / GpsLink -------------------------------------------------
    Q_PROPERTY(bool hasGpsData READ hasGpsData NOTIFY gpsChanged)
    Q_PROPERTY(int satsUsed READ satsUsed NOTIFY gpsChanged)
    Q_PROPERTY(int satsVisible READ satsVisible NOTIFY gpsChanged)
    Q_PROPERTY(QString snrAvgText READ snrAvgText NOTIFY gpsChanged)
    Q_PROPERTY(QString fixTypeText READ fixTypeText NOTIFY gpsChanged)
    Q_PROPERTY(QString hdopText READ hdopText NOTIFY gpsChanged)
    // Full satellite list as a QVariantList of QVariantMap
    // {svid,elevationDeg,azimuthDeg,cno,usedInFix,unhealthy} — for the
    // skyplot (page 2) and the bar chart on the GPS fix page (4).
    Q_PROPERTY(QVariantList satellites READ satellites NOTIFY gpsChanged)
    // Observer position (NAV-POSLLH), for the constellation overlay on the
    // skyplot page — RA/Dec -> Alt/Az requires the actual latitude/longitude.
    Q_PROPERTY(bool hasGpsPosition READ hasGpsPosition NOTIFY gpsChanged)
    Q_PROPERTY(double gpsLatitude READ gpsLatitude NOTIFY gpsChanged)
    Q_PROPERTY(double gpsLongitude READ gpsLongitude NOTIFY gpsChanged)

    // Position-deviation track (Skyplot page, requested 10-12-2026): the
    // last kPositionDeviationHistoryCap ECEF positions, expressed as a
    // local East/North offset in METERS relative to the MOST RECENT
    // position — so not a fixed reference point (like the Survey-In
    // average); the track "shifts" with every new fix relative to that
    // newest point. List of {e, n} (both double, meters), oldest first.
    // QML determines the auto-scale itself (largest distance in the list,
    // with a practical lower bound) — see updatePositionDeviationTrack()
    // in the .cpp and SkyplotPage.qml for the rendering.
    Q_PROPERTY(QVariantList positionDeviationTrack READ positionDeviationTrack NOTIFY positionDeviationTrackChanged)

    // Time Mode Survey-In progress (UBX-NAV-SVIN) — starts automatically
    // as soon as --gps is given (see main.cpp/TimeModeSupervisor.h). Stays
    // in the "no data" state as long as there hasn't been a Survey-In yet.
    Q_PROPERTY(bool surveyInActive READ surveyInActive NOTIFY surveyInChanged)
    Q_PROPERTY(bool surveyInValid READ surveyInValid NOTIFY surveyInChanged)
    Q_PROPERTY(QString surveyInDurationText READ surveyInDurationText NOTIFY surveyInChanged)
    Q_PROPERTY(QString surveyInAccuracyText READ surveyInAccuracyText NOTIFY surveyInChanged)
    Q_PROPERTY(int surveyInObservations READ surveyInObservations NOTIFY surveyInChanged)
    // History of the Survey-In accuracy (meters) for the trend page — {t, v},
    // same shape as accHistory/tempHistory. Pushed with a throttle (see
    // pushSurveyInAccHistoryPoint() in the .cpp) because NAV-SVIN arrives
    // at ~1Hz and a Survey-In takes hours to days. Cleared as soon as the
    // module's own duration counter drops back (a new Survey-In started,
    // e.g. after --reset-survey-in or a manual restart) — otherwise the
    // chart would show a misleading jump between two separate attempts.
    Q_PROPERTY(QVariantList surveyInAccHistory READ surveyInAccHistory NOTIFY surveyInAccHistoryChanged)

    // --- MCP3426 / lamp/xtal voltage — wired and connected 18-08-2026 ---
    // CH1 = LAMP VOLTS (J1 pin 5), CH2 = CRYSTAL VOLTS MONITOR (J1 pin 9),
    // decided 17-08-2026, see the "Voltage dividers" section in the
    // project brief. lampVoltageText()/xtalVoltageText() return "—" until
    // the first voltageRead() comes in (see onAdcVoltage()).
    Q_PROPERTY(bool hasAdcData READ hasAdcData NOTIFY adcChanged)
    Q_PROPERTY(QString lampVoltageText READ lampVoltageText NOTIFY adcChanged)
    Q_PROPERTY(QString xtalVoltageText READ xtalVoltageText NOTIFY adcChanged)
    // Long-term aging history of the lamp voltage, {t, v} just like
    // accHistory/tempHistory — but deliberately only 1 point/hour (see
    // pushLampHistoryPoint()), since this serves the slow lamp-aging trend
    // (LampAgingPage.qml, zoomable up to 30 days/"All"), not the live
    // voltage. Hence also NO 24h time cutoff like accHistory/tempHistory
    // (that would make the 30d/All zoom options pointless) — just a
    // generous hard point cap.
    Q_PROPERTY(QVariantList lampHistory READ lampHistory NOTIFY adcChanged)

    // --- TSic 506F / "Base plate" temperature -------------------------------
    // Empirically validated on GPIO17 (18-08-2026, see Tsic506Driver.h for
    // the full bugfix history). tempText() returns the ready-to-display
    // text (e.g. "22.0°C", including the degree symbol+C, as agreed)
    // instead of a plain double property + QML formatting, by analogy
    // with lampVoltageText()/xtalVoltageText() above.
    Q_PROPERTY(bool hasTsicData READ hasTsicData NOTIFY tsicChanged)
    Q_PROPERTY(QString tempText READ tempText NOTIFY tsicChanged)
    // History for the temperature trend page — same {t, v} shape as
    // accHistory/lampHistory, but deliberately NOT pushed on every 10Hz
    // sample from the sensor (that would fill the 24h/8000-point cap
    // within minutes) — see pushTempHistoryPoint() in the .cpp for the
    // throttle.
    Q_PROPERTY(QVariantList tempHistory READ tempHistory NOTIFY tempHistoryChanged)

    // --- BITE lock detect (LPRO-101 J1 pin 6) on GPIO27 ---------------------
    // Decided 17-08-2026, wired and connected 18-08-2026 (see
    // BiteLockDriver.h). Replaces the fix-type tile on the Overview screen
    // (fix type still remains on the GPS fix page). biteLockText() returns
    // the already-translated UI text — "Atomic lock" (LOW/locked) or
    // "Warm-up" (HIGH/unlocked), both confirmed by Wilfred 17-08-2026 —
    // so QML doesn't have to translate it itself. LOW with less than 3 V
    // lamp voltage reads "No LPRO / lamp", see the .cpp.
    Q_PROPERTY(bool hasBiteLockData READ hasBiteLockData NOTIFY biteLockChanged)
    Q_PROPERTY(QString biteLockText READ biteLockText NOTIFY biteLockChanged)

    // --- Accuracy history (trend page 7) ------------------------
    // List of {t: seconds-since-epoch (double), v: instantaneous Δf/f
    // (double), avg: running average Δf/f since the start of the current
    // uninterrupted "L" period (double, only present if there's already an
    // average at that moment — see computeAccuracyAvgValue())}, filled as
    // FLL status lines come in. Grows from the moment the app starts (no
    // persistent storage — so the history starts over on restart), capped
    // at the last 24 hours. AccuracyTrendPage.qml plots the "avg" series
    // (not "v") — that one isn't quantized in steps of 6.25e-9 like the
    // raw instantaneous value, see computeAccuracyAvgValue() below for why.
    Q_PROPERTY(QVariantList accHistory READ accHistory NOTIFY accHistoryChanged)
    Q_PROPERTY(double lockStartEpoch READ lockStartEpoch NOTIFY accHistoryChanged)

public:
    explicit GpsdoModel(QObject *parent = nullptr);

    void attachFllLink(FllLink *link);
    void attachGpsLink(GpsLink *link);
    void attachTsic506(Tsic506Driver *driver);
    void attachAdc(Mcp3426Adc *adc);
    void attachBiteLock(BiteLockDriver *driver);

    // Manually clear the alarm latch from the UI (18-08-2026, at
    // Wilfred's request — tap action on the ALARM LATCH tile, FLL status
    // page). Just sends "A" to the VE2ZAZ, the exact same command
    // FllLink::beginAcquisitionPhase() already sends automatically when
    // starting the acquisition phase (see FllLink.cpp) — confirmed
    // against the manual: "A" only clears the display flag, has no effect
    // on the DAC/control loop itself, so this is a purely cosmetic/
    // informational action, no risk to the lock. Q_INVOKABLE so QML can
    // call it directly as gpsdoModel.clearFllAlarm(). No-op if no FllLink
    // is attached yet (e.g. --fll not given).
    Q_INVOKABLE void clearFllAlarm();

    // Requests a fresh "P" parameter-string read from the VE2ZAZ (12-12-2026,
    // for FllSettingsPage.qml) — unlike FllStatus, the device never reports
    // these on its own, so the UI must explicitly ask. No-op if no FllLink
    // is attached. Call once when the settings page becomes visible
    // (Component.onCompleted); setFllXxx() below already re-requests
    // automatically after every change, so manual refresh isn't otherwise
    // needed.
    Q_INVOKABLE void requestFllParameters();

    // Set one of the 5 bench-tuning parameters (see the Q_PROPERTY block
    // above for why only these 5 and not S/M/O/X). Values are clamped to
    // 1-255 here — QML steppers pass plain ints with no built-in range
    // limit, and FllLink::sendParameterCommand() would otherwise silently
    // refuse an out-of-range/zero value without the UI ever finding out.
    // Each schedules a fresh requestFllParameters() ~500ms later so the
    // displayed value updates on its own (the VE2ZAZ doesn't ACK/echo these
    // commands, so there's no earlier moment to refresh from).
    Q_INVOKABLE void setFllNegateThreshold(int value);
    Q_INVOKABLE void setFllLockLimitThreshold(int value);
    Q_INVOKABLE void setFllHoldoverThreshold(int value);
    Q_INVOKABLE void setFllHoldoverWait(int value);
    Q_INVOKABLE void setFllFineCoarseThreshold(int value);

    // Persistence for lampHistory (18-08-2026, following Wilfred's valid
    // point: 1 sample/hour only makes sense if the history survives a
    // restart — otherwise the aging trend fragments on every reboot/
    // service restart). Loads existing points from a simple
    // "epoch,volt" CSV file (if present) into m_lampHistory, and sets
    // m_lastLampHistoryPushEpoch to the last loaded point so the
    // once-per-hour throttle simply continues from where it left off
    // instead of immediately pushing a new point right after loading.
    // Call BEFORE attachAdc()/adc.start(), see main.cpp. A missing file
    // is not an error — just start empty (first run).
    void loadLampHistory(const QString &path);

    bool hasFllData() const { return m_fllStatus.valid; }
    QString lockState() const;
    QString lockLabel() const;
    QString lockSubText() const;
    QString dacHex() const;
    QString accuracyText() const;
    QString accuracyAvgText() const;
    QString freqReadoutHex() const;
    QString sampleCounterHex() const;
    QString accumDiffHex() const;
    QString holdoverHex() const;
    QString alarmText() const;
    QString rawFllLine() const { return m_rawFllLine; }

    bool hasFllParameters() const { return m_fllParameters.valid; }
    int fllNegateThreshold() const { return m_fllParameters.negateThreshold; }
    int fllLockLimitThreshold() const { return m_fllParameters.lockLimitThreshold; }
    int fllHoldoverThreshold() const { return m_fllParameters.holdoverThreshold; }
    int fllHoldoverWait() const { return m_fllParameters.holdoverWait; }
    int fllFineCoarseThreshold() const { return m_fllParameters.fineCoarseThreshold; }

    bool hasGpsData() const { return m_gpsFix.valid; }
    int satsUsed() const { return m_gpsFix.numSatellites; }
    int satsVisible() const { return m_satellites.size(); }
    QString snrAvgText() const;
    QString fixTypeText() const;
    QString hdopText() const;
    QVariantList satellites() const;
    bool hasGpsPosition() const { return m_gpsFix.hasPosition; }
    double gpsLatitude() const { return m_gpsFix.latitudeDeg; }
    double gpsLongitude() const { return m_gpsFix.longitudeDeg; }
    QVariantList positionDeviationTrack() const { return m_positionDeviationTrack; }

    bool surveyInActive() const { return m_surveyIn.active; }
    bool surveyInValid() const { return m_surveyIn.valid; }
    QString surveyInDurationText() const;
    QString surveyInAccuracyText() const;
    int surveyInObservations() const { return static_cast<int>(m_surveyIn.observations); }
    QVariantList surveyInAccHistory() const { return m_surveyInAccHistory; }

    bool hasAdcData() const { return m_hasLampData || m_hasXtalData; }
    QString lampVoltageText() const;
    QString xtalVoltageText() const;
    QVariantList lampHistory() const { return m_lampHistory; }

    QVariantList accHistory() const { return m_accHistory; }
    double lockStartEpoch() const { return m_lockStartEpoch; }

    bool hasTsicData() const { return m_hasTsicData; }
    QString tempText() const;
    QVariantList tempHistory() const { return m_tempHistory; }

    bool hasBiteLockData() const { return m_hasBiteLockData; }
    QString biteLockText() const;

signals:
    void fllChanged();
    void fllParametersChanged();
    void gpsChanged();
    void surveyInChanged();
    void surveyInAccHistoryChanged();
    void positionDeviationTrackChanged();
    void adcChanged();
    void lockAcquired();
    void lockLost();
    void rawFllLineChanged();
    void accHistoryChanged();
    void tsicChanged();
    void tempHistoryChanged();
    void biteLockChanged();

private slots:
    void onFllStatus(const FllStatus &status);
    void onFllParameters(const FllParameters &params);
    void onGpsFix(const GpsFix &fix);
    void onGpsSatellites(const QList<GpsSatellite> &satellites);
    void onSurveyIn(const SurveyInStatus &status);
    void onRawFllLine(const QByteArray &line);
    void onTsicTemperature(double celsius, quint16 rawValue);
    void onAdcVoltage(const QString &channelName, double voltage, qint16 rawCode);
    void onBiteLockChanged(bool locked);
    void onTsicScheduleTick();
    void onTsicListenTimeout();

private:
    double computeAccuracyValue() const; // Δf/f as a decimal number, from m_fllStatus
    double computeAccuracyAvgValue() const; // running average since the current L period started
    void pushAccHistoryPoint();
    void pushSurveyInAccHistoryPoint(double epoch, double accuracyM);
    void updatePositionDeviationTrack(double latDeg, double lonDeg);
    void pushTempHistoryPoint(double celsius);
    void pushLampHistoryPoint(double voltage);

    // Only kept so clearFllAlarm() can send the "A" command — not owned
    // (GpsdoModel does not own this pointer), and otherwise purely
    // read-only/translation use like the rest of this class.
    FllLink *m_fllLink = nullptr;

    // Opportunistic TSic sample scheduler (03-09-2026, Wilfred's proposal
    // following the project-brief analysis: 631 parity errors/378
    // out-of-range in 75s of ZACwire decoding with --fll+--gps active,
    // versus 0 errors in 75s with only --tsic+--bite active — the FLL/GPS
    // serial RX bursts are the plausible cause, not the sensor/wiring
    // itself). Instead of listening continuously (10Hz) and filtering
    // corrupt frames afterward, Tsic506Driver stays normally paused (see
    // pause()/resume() in Tsic506Driver.h) and onTsicScheduleTick() only
    // attempts a measurement once at least kTsicQuietMarginS has passed
    // since the last FLL (rawLineReceived, ~1x/16s) or GPS activity
    // (fixUpdated, ~1Hz). Wilfred himself noted that 10Hz isn't actually
    // needed (large thermal mass near the Rb source) — kTsicSampleIntervalS
    // already keeps the attempts sparse regardless of the quiet check.
    Tsic506Driver *m_tsicDriver = nullptr; // not owned, see m_fllLink above
    QTimer m_tsicScheduleTimer;
    bool m_tsicListening = false;
    // true once onTsicScheduleTick() has paused the driver for the first
    // time — can only happen AFTER Tsic506Driver::start() (see
    // attachTsic506() in the .cpp for why that can't happen right away at
    // attach time).
    bool m_tsicSchedulerPrimed = false;
    double m_lastFllActivityEpoch = 0.0;
    double m_lastGpsActivityEpoch = 0.0;
    static constexpr double kTsicSampleIntervalS = 2.0;   // how often to start an attempt
    static constexpr double kTsicQuietMarginS = 0.15;     // quiet required since the last FLL/GPS activity
    static constexpr int kTsicListenTimeoutMs = 400;       // give up and retry later if this elapses without a valid measurement

    FllStatus m_fllStatus;
    FllParameters m_fllParameters;
    GpsFix m_gpsFix;
    QList<GpsSatellite> m_satellites;

    // Ring buffer of ECEF positions (meters, converted from GpsFix::ecefXcm/
    // Ycm/Zcm) for the position-deviation track, oldest first. See
    // positionDeviationTrack()/updatePositionDeviationTrack() above/in the
    // .cpp.
    struct EcefPointM { double xm, ym, zm; };
    QList<EcefPointM> m_ecefHistory;
    QVariantList m_positionDeviationTrack;
    static constexpr int kPositionDeviationHistoryCap = 200;
    SurveyInStatus m_surveyIn;
    QVariantList m_surveyInAccHistory;
    // Epoch (seconds) of the last pushed surveyInAccHistory point —
    // throttle, see pushSurveyInAccHistoryPoint() in the .cpp. 0 = never
    // pushed yet.
    double m_lastSurveyInHistoryEpoch = 0.0;
    QString m_rawFllLine;

    // Running average of computeAccuracyValue(), only accumulated during
    // an uninterrupted "L" period (reset on every Unlocked/Holdover — see
    // GpsdoModel.cpp for why). Purely software-side, doesn't touch the
    // FLL's own averaging mode (M01/M02).
    double m_avgAccSum = 0.0;
    qint64 m_avgAccCount = 0;
    double m_avgAccWindowStartEpoch = 0.0;

    QVariantList m_accHistory;
    double m_lockStartEpoch = 0.0; // 0 = never locked since app start

    bool m_hasLampData = false;
    double m_lampVoltage = 0.0;
    bool m_hasXtalData = false;
    double m_xtalVoltage = 0.0;
    QVariantList m_lampHistory;
    // Epoch (seconds) of the last PUSHED lampHistory point — throttle for
    // pushLampHistoryPoint() (1x/hour, see .cpp). 0 = never pushed yet.
    double m_lastLampHistoryPushEpoch = 0.0;
    // File path for lampHistory persistence, set by loadLampHistory().
    // Empty = no persistence (e.g. if loadLampHistory() was never called)
    // — pushLampHistoryPoint() then simply skips writing.
    QString m_lampHistoryFilePath;

    // Plausibility filter against ZACwire framing errors that the parity
    // bit doesn't catch (see onTsicTemperature() in the .cpp for the full
    // explanation/sources). Well above anything the "Base plate"
    // temperature (thermal mass: the LPRO-101 housing) could realistically
    // ever do, so normal, slow drift is unaffected.
    static constexpr double kMaxTempChangeRateCPerSec = 3.0;

    // Lower bound for dt in the jump-rate calculation (see
    // onTsicTemperature() in the .cpp): temperatureRead() arrives via a
    // queued cross-thread connection (pigpio callback thread -> GUI
    // thread). If the GUI thread is briefly stuck (e.g. due to QML
    // rendering), several signals sent long ago get delivered bundled
    // together — with only a few ms between the slot calls, while the
    // underlying measurements were actually ~100ms (10Hz) apart in
    // reality. Without a lower bound that produces an artificially tiny
    // dt, which pushes a perfectly normal jump over
    // kMaxTempChangeRateCPerSec anyway — empirically observed
    // (03-09-2026): a jump from 24.88°C to 24.91°C was rejected because dt
    // was only 0.002s. Well below the nominal 100ms sample interval, so
    // real back-to-back measurements aren't affected.
    static constexpr double kMinTempSampleIntervalS = 0.05;

    // Emergency brake against a permanently stuck wrong baseline (see
    // onTsicTemperature() in the .cpp): if m_lastTempC itself was ever a
    // corrupt-but-accidentally-parity-valid value (e.g. during an EMI
    // burst), every subsequent REAL measurement would be rejected
    // indefinitely — the jump back to the actual temperature is itself
    // also "too fast". Observed on real hardware (03-09-2026): the display
    // stayed stuck at -10°C until a restart. After this many consecutive
    // rejections, the next measurement is accepted as the new baseline
    // regardless of jump rate, so a restart is no longer the only way out.
    static constexpr int kMaxTsicRejectStreak = 5;

    bool m_hasTsicData = false;
    // Number of consecutive measurements rejected by the plausibility
    // filter since the last accepted one — see kMaxTsicRejectStreak.
    int m_tsicRejectStreak = 0;
    // m_lastTempC is by construction always the last ACCEPTED value (see
    // onTsicTemperature()'s plausibility filter in the .cpp) — a rejected
    // sample never overwrites it, so this also immediately serves as the
    // reference value for the next jump check, with no separate field.
    double m_lastTempC = 0.0;
    // Epoch (seconds) of the last ACCEPTED temperature sample — reference
    // timestamp for the jump rate (°C/s) in the plausibility filter, see
    // onTsicTemperature() in the .cpp. 0 = no sample accepted yet.
    double m_lastTempAcceptEpoch = 0.0;
    QVariantList m_tempHistory;
    // Epoch (seconds) of the last PUSHED tempHistory point — throttle for
    // pushTempHistoryPoint(), see .cpp. 0 = never pushed yet.
    double m_lastTempHistoryPushEpoch = 0.0;

    bool m_hasBiteLockData = false;
    bool m_biteLocked = false; // true = LOW = locked ("Atomic lock"), false = HIGH = "Warm-up"
};
