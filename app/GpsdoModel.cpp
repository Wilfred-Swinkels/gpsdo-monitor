// GpsdoModel.cpp
//
// See GpsdoModel.h for the rationale behind the approach. This file only
// contains "translation" logic (raw FllStatus/GpsFix/GpsSatellite ->
// display strings and lists), no I/O.

#include "GpsdoModel.h"

#include <QtMath>
#include <QDateTime>
#include <QFile>
#include <QTextStream>
#include <QFileInfo>
#include <QDir>
#include <QDebug>
#include <algorithm>
#include <cmath>

GpsdoModel::GpsdoModel(QObject *parent) : QObject(parent) {
}

void GpsdoModel::attachFllLink(FllLink *link) {
    m_fllLink = link; // see clearFllAlarm()
    connect(link, &FllLink::statusUpdated, this, &GpsdoModel::onFllStatus);
    connect(link, &FllLink::parametersReported, this, &GpsdoModel::onFllParameters);
    connect(link, &FllLink::lockAcquired, this, &GpsdoModel::lockAcquired);
    connect(link, &FllLink::lockLost, this, &GpsdoModel::lockLost);
    connect(link, &FllLink::rawLineReceived, this, &GpsdoModel::onRawFllLine);
}

void GpsdoModel::clearFllAlarm() {
    if (!m_fllLink)
        return;
    // See the explanation at the declaration in GpsdoModel.h: "A" only
    // clears the display flag on the VE2ZAZ, no effect on the DAC/control
    // loop.
    m_fllLink->sendCommand(QStringLiteral("A"));
    qInfo().noquote() << "Alarm latch manually cleared via UI ('A' sent to VE2ZAZ).";

    // Optimistic UI update (24-08-2026, at Wilfred's request: "if you're
    // going to reset the alarm properly, do it on the display too").
    // Without this, ALARM LATCH kept showing the old value until the next
    // 16s status line — the flash animation on DataTile.qml already shows
    // THAT a tap happened, but not that the alarm is actually gone. '.' is
    // the same sentinel the VE2ZAZ itself uses for "no alarm" (see
    // alarmText() below), so this shows exactly the same text a real "no
    // alarm" status line would give. Purely optimistic: the next real
    // status line overwrites this with the actual value anyway, so if the
    // alarm unexpectedly stays set (e.g. a new fault between the tap and
    // that next line) it corrects itself within 16s.
    if (m_fllStatus.valid) {
        m_fllStatus.alarmLatch = QLatin1Char('.');
        emit fllChanged();
    }
}

void GpsdoModel::onFllParameters(const FllParameters &params) {
    m_fllParameters = params;
    emit fllParametersChanged();
}

void GpsdoModel::requestFllParameters() {
    if (m_fllLink)
        m_fllLink->requestParameters();
}

namespace {
// Shared by the five setFllXxx() methods below — QML steppers drive these
// with plain ints (no quint8 type in QML/JS), so an out-of-range value
// needs clamping here before it reaches FllLink::sendParameterCommand()
// (which would otherwise just silently refuse 0 without the UI finding out).
quint8 clampFllParamValue(int value) {
    return static_cast<quint8>(std::clamp(value, 1, 255));
}
} // namespace

void GpsdoModel::setFllNegateThreshold(int value) {
    if (!m_fllLink)
        return;
    m_fllLink->setNegateThreshold(clampFllParamValue(value));
    QTimer::singleShot(500, this, &GpsdoModel::requestFllParameters);
}

void GpsdoModel::setFllLockLimitThreshold(int value) {
    if (!m_fllLink)
        return;
    m_fllLink->setLockLimitThreshold(clampFllParamValue(value));
    QTimer::singleShot(500, this, &GpsdoModel::requestFllParameters);
}

void GpsdoModel::setFllHoldoverThreshold(int value) {
    if (!m_fllLink)
        return;
    m_fllLink->setHoldoverThreshold(clampFllParamValue(value));
    QTimer::singleShot(500, this, &GpsdoModel::requestFllParameters);
}

void GpsdoModel::setFllHoldoverWait(int value) {
    if (!m_fllLink)
        return;
    m_fllLink->setHoldoverWait(clampFllParamValue(value));
    QTimer::singleShot(500, this, &GpsdoModel::requestFllParameters);
}

void GpsdoModel::setFllFineCoarseThreshold(int value) {
    if (!m_fllLink)
        return;
    m_fllLink->setFineCoarseThreshold(clampFllParamValue(value));
    QTimer::singleShot(500, this, &GpsdoModel::requestFllParameters);
}

void GpsdoModel::attachGpsLink(GpsLink *link) {
    connect(link, &GpsLink::fixUpdated, this, &GpsdoModel::onGpsFix);
    connect(link, &GpsLink::satellitesUpdated, this, &GpsdoModel::onGpsSatellites);
    connect(link, &GpsLink::surveyInUpdated, this, &GpsdoModel::onSurveyIn);
}

void GpsdoModel::attachTsic506(Tsic506Driver *driver) {
    m_tsicDriver = driver; // see the scheduler explanation at m_tsicDriver in the .h
    connect(driver, &Tsic506Driver::temperatureRead, this, &GpsdoModel::onTsicTemperature);

    // NO pause() here: attachTsic506() is called in main.cpp BEFORE
    // tsicDriver.start(), so pause() would still be a no-op here
    // (m_pigpioReady only becomes true after start()) — see the
    // first-tick handling in onTsicScheduleTick() for where the "start
    // paused" moment actually happens, independent of that call order.
    connect(&m_tsicScheduleTimer, &QTimer::timeout, this, &GpsdoModel::onTsicScheduleTick);
    m_tsicScheduleTimer.start(100);
}

void GpsdoModel::attachAdc(Mcp3426Adc *adc) {
    connect(adc, &Mcp3426Adc::voltageRead, this, &GpsdoModel::onAdcVoltage);
}

void GpsdoModel::attachBiteLock(BiteLockDriver *driver) {
    connect(driver, &BiteLockDriver::lockChanged, this, &GpsdoModel::onBiteLockChanged);
}

// See the explanation at the declaration in GpsdoModel.h. Simple CSV
// format ("epoch,volt" per line) instead of something heavier
// (SQLite/JSON) — at 1 point/hour this is at most a few hundred KB per
// year, and a flat append-only text file is trivial to inspect/plot with
// external tools (Excel/gnuplot) should that ever be useful.
void GpsdoModel::loadLampHistory(const QString &path) {
    m_lampHistoryFilePath = path;

    QFile file(path);
    if (!file.exists()) {
        // First run, or the path was deliberately not created yet — not
        // an error, just start empty. The file gets created automatically
        // on the first pushed point (see pushLampHistoryPoint()).
        return;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning().noquote() << QStringLiteral("lampHistory: could not open %1 for reading, starting empty.").arg(path);
        return;
    }

    QTextStream in(&file);
    QVariantList loaded;
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QStringList parts = line.split(QLatin1Char(','));
        if (parts.size() != 2)
            continue; // corrupt/unexpected line, just skip instead of failing the whole load
        bool tOk = false, vOk = false;
        const double t = parts.at(0).toDouble(&tOk);
        const double v = parts.at(1).toDouble(&vOk);
        if (!tOk || !vOk)
            continue;

        QVariantMap point;
        point.insert(QStringLiteral("t"), t);
        point.insert(QStringLiteral("v"), v);
        loaded.append(point);
    }
    file.close();

    // Same hard cap as pushLampHistoryPoint() — if the file is ever larger
    // than the cap (e.g. manually appended to), only keep the newest
    // points.
    while (loaded.size() > 20000)
        loaded.removeFirst();

    m_lampHistory = loaded;

    // Let the throttle continue from the last loaded point instead of
    // immediately pushing a new point on the next ADC sample right after
    // loading (that would give an artificially close-together point
    // relative to the once-per-hour intent).
    if (!m_lampHistory.isEmpty()) {
        m_lastLampHistoryPushEpoch = m_lampHistory.constLast().toMap().value(QStringLiteral("t")).toDouble();
    }

    qInfo().noquote() << QStringLiteral("lampHistory: loaded %1 existing point(s) from %2.")
                              .arg(m_lampHistory.size())
                              .arg(path);
}

void GpsdoModel::onFllStatus(const FllStatus &status) {
    m_fllStatus = status;
    emit fllChanged();

    if (status.valid) {
        // First time we see "L" since the app started: this is the anchor
        // point for the "since lock" readout on the accuracy trend page.
        // No persistent storage, so this simply starts over after a
        // restart — more honest than pretending we know when it ACTUALLY
        // first locked (that could have been much earlier, before this
        // app was even running).
        if (status.state == QLatin1Char('L') && m_lockStartEpoch == 0.0) {
            m_lockStartEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
        }

        // Running average, ONLY over samples during an uninterrupted "L"
        // period — see computeAccuracyAvgValue()/accuracyAvgText() below
        // for why (averages out quantization noise, but is meaningless
        // during Unlocked/Holdover, so reset then instead of continuing
        // to average in acquisition noise). Deliberately updated BEFORE
        // pushAccHistoryPoint(), so the "avg" field of the point pushed
        // right after already includes this sample instead of lagging one
        // sample behind.
        //
        // Bugfix (18-08-2026, reported by Wilfred: "spikes from the
        // holdover" in the accuracy trend chart). `pushAccHistoryPoint()`
        // used to be called below UNCONDITIONALLY for every valid status
        // line, including during Unlocked/Holdover — those points didn't
        // get an "avg" field (avgHistoryPoints() in AccuracyTrendPage.qml
        // correctly filters those out for the chart line itself), BUT the
        // raw "v" of those same points was still counted by the
        // "AVG IN WINDOW"/"SINCE LOCK"/"NOW (16S)" readouts at the top of
        // the page (`avgInWindow()`/`avgSinceLock()`/`latestValue()` in
        // AccuracyTrendPage.qml simply read `.v` from ALL points in their
        // window, without filtering on an "avg" field) — hence the
        // disruptive jumps. Fixed by simply no longer pushing a point at
        // all outside an "L" period, instead of filtering per-readout in
        // multiple places in QML.
        if (status.state == QLatin1Char('L')) {
            if (m_avgAccCount == 0)
                m_avgAccWindowStartEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
            m_avgAccSum += computeAccuracyValue();
            ++m_avgAccCount;
            pushAccHistoryPoint();
        } else {
            m_avgAccSum = 0.0;
            m_avgAccCount = 0;
            m_avgAccWindowStartEpoch = 0.0;
        }
    }
}

void GpsdoModel::onGpsFix(const GpsFix &fix) {
    // Also the activity reference for the TSic sample scheduler (see
    // m_lastGpsActivityEpoch in the .h) — fixUpdated fires at the end of
    // every ~1Hz GPS NAV cycle, so this marks "just had a serial burst" so
    // onTsicScheduleTick() stays clear of it for a bit.
    m_lastGpsActivityEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    m_gpsFix = fix;
    emit gpsChanged();

    // Position-deviation track (Skyplot overlay) — only meaningful with
    // both an ECEF position (NAV-SOL) and lat/lon (NAV-POSLLH, needed as
    // the reference angle for the East/North rotation below).
    if (fix.hasEcef && fix.hasPosition) {
        m_ecefHistory.append({fix.ecefXcm / 100.0, fix.ecefYcm / 100.0, fix.ecefZcm / 100.0});
        while (m_ecefHistory.size() > kPositionDeviationHistoryCap)
            m_ecefHistory.removeFirst();
        updatePositionDeviationTrack(fix.latitudeDeg, fix.longitudeDeg);
    }
}

// Recomputes positionDeviationTrack: each point in m_ecefHistory expressed
// as a local East/North offset (meters) relative to the VERY LATEST point
// (so not relative to a fixed average) — requested 10-12-2026: "the
// reference point is the most recently received position, the rest of the
// track keeps shifting". Standard ECEF->local-ENU rotation using the
// latitude/longitude of the reference point itself (the rotation angle by
// definition changes negligibly between consecutive fixes at this scale,
// so one rotation matrix for the whole buffer suffices).
void GpsdoModel::updatePositionDeviationTrack(double latDeg, double lonDeg) {
    if (m_ecefHistory.isEmpty()) {
        m_positionDeviationTrack.clear();
        emit positionDeviationTrackChanged();
        return;
    }

    const EcefPointM &ref = m_ecefHistory.constLast();
    const double latRad = qDegreesToRadians(latDeg);
    const double lonRad = qDegreesToRadians(lonDeg);
    const double sinLat = std::sin(latRad), cosLat = std::cos(latRad);
    const double sinLon = std::sin(lonRad), cosLon = std::cos(lonRad);

    QVariantList track;
    track.reserve(m_ecefHistory.size());
    for (const EcefPointM &p : m_ecefHistory) {
        const double dx = p.xm - ref.xm;
        const double dy = p.ym - ref.ym;
        const double dz = p.zm - ref.zm;
        const double east = -sinLon * dx + cosLon * dy;
        const double north = -sinLat * cosLon * dx - sinLat * sinLon * dy + cosLat * dz;
        QVariantMap pt;
        pt.insert(QStringLiteral("e"), east);
        pt.insert(QStringLiteral("n"), north);
        track.append(pt);
    }
    m_positionDeviationTrack = track;
    emit positionDeviationTrackChanged();
}

void GpsdoModel::onGpsSatellites(const QList<GpsSatellite> &satellites) {
    m_satellites = satellites;
    emit gpsChanged();
}

void GpsdoModel::onSurveyIn(const SurveyInStatus &status) {
    const quint32 previousDuration = m_surveyIn.durationSec;
    m_surveyIn = status;
    emit surveyInChanged();

    if (status.durationSec < previousDuration) {
        // The module's own duration counter has dropped back -- this is a
        // NEW Survey-In (e.g. after --reset-survey-in or a manual
        // restart), not a continuation. Old history no longer belongs to
        // it: otherwise the chart would show a misleading jump between
        // two separate attempts (e.g. a bad-antenna period followed by a
        // fresh start with a different antenna).
        m_surveyInAccHistory.clear();
        m_lastSurveyInHistoryEpoch = 0.0;
        emit surveyInAccHistoryChanged();
    }

    if (status.active || status.valid) {
        const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
        // NAV-SVIN arrives ~1x/second; for a Survey-In lasting several
        // hours to days that would quickly add up to tens of thousands of
        // points. 1 point per 30s is plenty for a trend over hours/days.
        if (m_lastSurveyInHistoryEpoch <= 0.0 || epoch - m_lastSurveyInHistoryEpoch >= 30.0) {
            const double accuracyM = std::sqrt(static_cast<double>(status.meanVarMm2)) / 1000.0;
            pushSurveyInAccHistoryPoint(epoch, accuracyM);
            m_lastSurveyInHistoryEpoch = epoch;
        }
    }
}

void GpsdoModel::onRawFllLine(const QByteArray &line) {
    // Activity reference for the TSic sample scheduler, see onGpsFix()
    // above — FLL only sends ~1x/16s, but the same margin applies.
    m_lastFllActivityEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    m_rawFllLine = QString::fromLatin1(line).trimmed();
    emit rawFllLineChanged();
}

// TSic sample scheduler (03-09-2026): see the explanation at m_tsicDriver
// etc. in the .h. Runs on a timer instead of listening continuously —
// only tries to resume() if kTsicSampleIntervalS has already passed since
// the last accepted measurement (or there never was one) AND at least
// kTsicQuietMarginS has passed since the last FLL/GPS serial activity.
void GpsdoModel::onTsicScheduleTick() {
    if (!m_tsicDriver || m_tsicListening)
        return;

    // First tick AFTER Tsic506Driver::start(): at this point the driver is
    // still listening continuously (start() registers the callback right
    // away, see attachTsic506() above for why pause() couldn't happen
    // there yet). Pause it here for the first time and wait for the next
    // tick to actually make an attempt — prevents this tick from both
    // pausing and immediately resuming again.
    if (!m_tsicSchedulerPrimed) {
        m_tsicSchedulerPrimed = true;
        m_tsicDriver->pause();
        return;
    }

    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    if (m_hasTsicData && (epoch - m_lastTempAcceptEpoch) < kTsicSampleIntervalS)
        return;
    if ((epoch - m_lastFllActivityEpoch) < kTsicQuietMarginS)
        return;
    if ((epoch - m_lastGpsActivityEpoch) < kTsicQuietMarginS)
        return;

    m_tsicListening = true;
    m_tsicDriver->resume();
    QTimer::singleShot(kTsicListenTimeoutMs, this, &GpsdoModel::onTsicListenTimeout);
}

// Fires kTsicListenTimeoutMs after each resume() attempt. If a valid
// measurement was accepted in that time, onTsicTemperature() has already
// set m_tsicListening to false and already called pause() — then this is
// a no-op. Otherwise: give up on this attempt (e.g. the quiet window
// turned out not to be quiet enough after all), pause, and try again on
// the next tick.
void GpsdoModel::onTsicListenTimeout() {
    if (!m_tsicListening)
        return;
    m_tsicListening = false;
    if (m_tsicDriver)
        m_tsicDriver->pause();
}

// Bugfix (24-08-2026, reported by Wilfred: a reading of -3.5°C, "that's
// absolutely impossible" at room temperature). Investigated with sources
// at hand (IST AG's official ZACwire app note, and the reference
// implementations grillbaer/python-tsic and lebuni/ZACwire-Library — see
// the project brief for the full comparison): the bit threshold
// (1.0×Tstrobe, since the previous bugfix), the packet composition
// (high_byte*256+low_byte), and the TSic-506 formula ((raw/2047)*70-10) in
// Tsic506Driver.cpp turned out to already match both references exactly —
// no bug found in the decoding itself.
//
// The actual cause: the parity check in Tsic506Driver::onByteComplete()
// is a classic even-parity bit, and IST AG's own app note explicitly says
// about it: "intended for use ... in a noisy environment" but by
// definition only catches an ODD number of bit errors in a byte — in a
// (rare, but on an unshielded single-wire connection right next to a
// 24V/1.7A Rb physics package definitely not unthinkable) disturbance that
// flips an EVEN number of bits, a completely wrong-but-still-parity-valid
// value slips through unnoticed. lebuni's ZACwire-Library (a widely used
// Arduino reference for the same sensor family) therefore does NOT solve
// exactly this problem with a stronger checksum, but with a
// plausibility/outlier filter based on a maximum rate of change (their
// `maxChangeRate`, default 10°C/s: if exceeded, the previous accepted
// value is kept instead of the new one). That pattern is adopted here: a
// baseplate temperature near an Rb oscillator has a large thermal mass
// and cannot possibly jump tens of degrees in a fraction of a second, so
// such a jump is itself a more reliable "this frame is corrupt" signal
// than the parity bit alone.
void GpsdoModel::onTsicTemperature(double celsius, quint16 /*rawValue*/) {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;

    if (m_hasTsicData) {
        // Lower bound on dt (see kMinTempSampleIntervalS in the .h):
        // prevents bundled/delayed queued signals (GUI thread briefly busy
        // with QML rendering) from producing an artificially tiny dt,
        // which would otherwise wrongly reject a perfectly normal jump.
        const double dt = std::max(epoch - m_lastTempAcceptEpoch, kMinTempSampleIntervalS);
        const double rate = std::abs(celsius - m_lastTempC) / dt;
        if (rate > kMaxTempChangeRateCPerSec && m_tsicRejectStreak < kMaxTsicRejectStreak) {
            ++m_tsicRejectStreak;
            qWarning().noquote() << QStringLiteral(
                "TSic 506F: implausible jump ignored (%1°C -> %2°C in "
                "%3s = %4°C/s, limit %5°C/s, %6/%7 in a row) — probably "
                "a ZACwire framing error that the parity bit didn't "
                "catch. Last accepted value stays on the display.")
                .arg(m_lastTempC, 0, 'f', 2)
                .arg(celsius, 0, 'f', 2)
                .arg(dt, 0, 'f', 3)
                .arg(rate, 0, 'f', 2)
                .arg(kMaxTempChangeRateCPerSec, 0, 'f', 1)
                .arg(m_tsicRejectStreak)
                .arg(kMaxTsicRejectStreak);
            return; // last accepted value/timestamp stay unchanged
        }
        if (m_tsicRejectStreak >= kMaxTsicRejectStreak) {
            qWarning().noquote() << QStringLiteral(
                "TSic 506F: %1 jumps in a row ignored — baseline was "
                "probably corrupt itself, %2°C accepted as the new "
                "reference despite the rate of change.")
                .arg(m_tsicRejectStreak)
                .arg(celsius, 0, 'f', 2);
        }
    }

    m_tsicRejectStreak = 0;
    m_hasTsicData = true;
    m_lastTempC = celsius;
    m_lastTempAcceptEpoch = epoch;
    qInfo().noquote() << QStringLiteral("TSic 506F: %1°C accepted.").arg(celsius, 0, 'f', 2);
    emit tsicChanged();
    pushTempHistoryPoint(celsius);

    // Scheduler (see onTsicScheduleTick()): this attempt succeeded,
    // immediately pause again instead of waiting for the
    // kTsicListenTimeoutMs watchdog — the shorter the listening window,
    // the smaller the chance of still hitting an FLL/GPS burst.
    if (m_tsicListening) {
        m_tsicListening = false;
        if (m_tsicDriver)
            m_tsicDriver->pause();
    }
}

// channelName is "lamp" or "xtal" — see the ChannelConfig::name assignment
// in main.cpp (the attachAdc() caller), analogous to how main_test_cli.cpp
// has already done this standalone for a while.
void GpsdoModel::onAdcVoltage(const QString &channelName, double voltage, qint16 /*rawCode*/) {
    if (channelName == QLatin1String("lamp")) {
        m_hasLampData = true;
        m_lampVoltage = voltage;
        pushLampHistoryPoint(voltage);
        emit biteLockChanged(); // biteLockText() depends on the lamp voltage too
    } else if (channelName == QLatin1String("xtal")) {
        m_hasXtalData = true;
        m_xtalVoltage = voltage;
    }
    emit adcChanged();
}

void GpsdoModel::onBiteLockChanged(bool locked) {
    m_hasBiteLockData = true;
    m_biteLocked = locked;
    emit biteLockChanged();
}

// --- VE2ZAZ / FllLink -------------------------------------------------

QString GpsdoModel::lockState() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QString(m_fllStatus.state);
}

QString GpsdoModel::lockLabel() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("NO DATA");
    switch (m_fllStatus.state.toLatin1()) {
    case 'L': return QStringLiteral("LOCKED");
    case 'U': return QStringLiteral("UNLOCKED");
    case 'H': return QStringLiteral("HOLDOVER");
    case 'D': return QStringLiteral("DISABLED");
    default:  return QStringLiteral("UNKNOWN");
    }
}

QString GpsdoModel::lockSubText() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("Waiting for connection to VE2ZAZ...");
    switch (m_fllStatus.state.toLatin1()) {
    case 'L': return QStringLiteral("Frequency stabilized on GPS reference");
    case 'U': return QStringLiteral("Acquisition in progress — not yet locked");
    // H only says that a 16 s frequency sample was off by at least the
    // holdover limit (manual section 3.2.2), not why -- so don't claim
    // that GPS is gone.
    case 'H': return QStringLiteral("Frequency off limit — holding last DAC value");
    case 'D': return QStringLiteral("FLL control disabled");
    default:  return QStringLiteral("Unknown status");
    }
}

QString GpsdoModel::dacHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.dacValue, 4, 16, QLatin1Char('0')).toUpper();
}

double GpsdoModel::computeAccuracyValue() const {
    if (!m_fllStatus.valid)
        return 0.0;
    // freqReadout is nominally 0x6800 (=160,000,000 pulses/16s at 10MHz).
    // Difference from that zero point, interpreted as signed 16-bit
    // because of wraparound around the nominal value.
    const qint16 raw = static_cast<qint16>(static_cast<quint16>(m_fllStatus.freqReadout - 0x6800));
    const double deltaFHz = raw / 16.0;      // 1 LSB = 1/16 Hz
    return deltaFHz / 1.0e7;                 // f_nominal = 10 MHz
}

QString GpsdoModel::accuracyText() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    const double deltaFOverF = computeAccuracyValue();
    const double deltaFHz = deltaFOverF * 1.0e7;
    return QStringLiteral("%1%2 (%3 Hz)")
        .arg(deltaFOverF >= 0 ? QStringLiteral("+") : QString())
        .arg(deltaFOverF, 0, 'e', 2)
        .arg(deltaFHz, 0, 'f', 3);
}

double GpsdoModel::computeAccuracyAvgValue() const {
    if (m_avgAccCount == 0)
        return 0.0;
    return m_avgAccSum / static_cast<double>(m_avgAccCount);
}

// Software-side running average of the same Δf/f value as accuracyText(),
// built up since the start of the current uninterrupted "L" period.
// Purpose: computeAccuracyValue() is quantized in steps of 6.25e-9 (1 LSB
// of the 16-bit freq. counter over 16s) — a single sample can therefore
// never show finer than that, and often just oscillates between 0 and
// ±1 LSB. Averaging many of those samples (classic oversampling, same
// principle as a dithered ADC) gradually removes that quantization step
// from the average, and after averaging long enough (order of hours) the
// reading can go deeper than 1e-9/1e-10 — bounded by the actual noise of
// the Rb source itself, no longer by this arithmetic floor. Deliberately
// NO change to the FLL's averaging mode (M01/M02) — that would affect the
// acquisition/lock strategy (see FllLink), this is purely a display
// calculation on the status lines already coming in.
QString GpsdoModel::accuracyAvgText() const {
    if (m_avgAccCount == 0)
        return QStringLiteral("waiting for uninterrupted lock");

    const double avg = computeAccuracyAvgValue();
    const double windowSec = QDateTime::currentMSecsSinceEpoch() / 1000.0 - m_avgAccWindowStartEpoch;

    QString windowText;
    if (windowSec < 90.0) {
        windowText = QStringLiteral("%1s").arg(qRound(windowSec));
    } else if (windowSec < 3600.0) {
        windowText = QStringLiteral("%1m").arg(qRound(windowSec / 60.0));
    } else {
        const int hours = static_cast<int>(windowSec / 3600.0);
        const int mins = qRound(std::fmod(windowSec, 3600.0) / 60.0);
        windowText = QStringLiteral("%1h%2m").arg(hours).arg(mins, 2, 10, QLatin1Char('0'));
    }

    return QStringLiteral("%1 (%2x): %3%4")
        .arg(windowText)
        .arg(m_avgAccCount)
        .arg(avg >= 0 ? QStringLiteral("+") : QString())
        .arg(avg, 0, 'e', 3);
}

QString GpsdoModel::freqReadoutHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.freqReadout, 4, 16, QLatin1Char('0')).toUpper();
}

QString GpsdoModel::sampleCounterHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.sampleCounter, 4, 16, QLatin1Char('0')).toUpper();
}

QString GpsdoModel::accumDiffHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    const qint16 v = m_fllStatus.accumFreqDiff;
    const quint16 mag = static_cast<quint16>(v < 0 ? -v : v);
    const QString sign = v < 0 ? QStringLiteral("-") : QStringLiteral("+");
    const QString hex = QStringLiteral("%1").arg(mag, 4, 16, QLatin1Char('0')).toUpper();
    return sign + QStringLiteral("0x") + hex;
}

QString GpsdoModel::holdoverHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.holdoverCounter, 4, 16, QLatin1Char('0')).toUpper();
}

QString GpsdoModel::alarmText() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    if (m_fllStatus.alarmLatch == QLatin1Char('.'))
        return QStringLiteral("No alarm");
    return QString(m_fllStatus.alarmLatch);
}

void GpsdoModel::pushAccHistoryPoint() {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;

    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), computeAccuracyValue());
    // Running average at this moment (see computeAccuracyAvgValue()) —
    // only present during an uninterrupted "L" period, since outside lock
    // there's no meaningful average. AccuracyTrendPage.qml plots this
    // series instead of the raw/quantized "v" series above.
    //
    // Bugfix (24-08-2026, reported by Wilfred: an exact "0.00" average
    // "also looks like spikes"). AccuracyTrendPage.qml's TrendChart draws
    // on a logarithmic Y axis (yFracLog() in TrendChart.qml) and always
    // clamps |v| to its minimum yMinLog (1e-11) for that — makes sense,
    // since log(0) doesn't exist. For a truly 0.0 average (quite common
    // especially early in a lock period: with few samples there's a good
    // chance the sum of the quantized instantaneous values happens to
    // land exactly on zero) that means: the point gets drawn at the
    // bottom of the chart, which looks like a disruptive dip/spike in the
    // middle of an otherwise smoothly declining series — the same
    // symptom as the earlier holdover spikes, just now caused by the log
    // scale itself instead of by unlocked data. Fixed by simply not
    // including such an exact-zero average as an "avg" field at all —
    // avgHistoryPoints() in AccuracyTrendPage.qml already filters out
    // points without "avg" anyway (same mechanism as the previous
    // bugfix), so the chart line then simply skips over this point
    // instead of diving to the bottom. The running average itself
    // (m_avgAccSum/m_avgAccCount above) keeps counting it normally — this
    // only affects what ends up in the chart.
    if (m_avgAccCount > 0) {
        const double avg = computeAccuracyAvgValue();
        if (avg != 0.0) {
            point.insert(QStringLiteral("avg"), avg);
        }
    }
    m_accHistory.append(point);

    // Capped at the last 24 hours, with a hard backstop on the number of
    // points (defensive, in case the system clock jumps strangely due to
    // e.g. an NTP step).
    const double cutoff = epoch - 24.0 * 3600.0;
    while (!m_accHistory.isEmpty() &&
           m_accHistory.constFirst().toMap().value(QStringLiteral("t")).toDouble() < cutoff) {
        m_accHistory.removeFirst();
    }
    while (m_accHistory.size() > 8000) {
        m_accHistory.removeFirst();
    }

    emit accHistoryChanged();
}

void GpsdoModel::pushSurveyInAccHistoryPoint(double epoch, double accuracyM) {
    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), accuracyM);
    m_surveyInAccHistory.append(point);

    // No 24h time cutoff like accHistory (a Survey-In itself often already
    // takes around 24h or longer) -- the 30s sample spacing above already
    // keeps this small regardless (max. ~2880 points per 24h), a hard cap
    // is only a defensive backstop.
    while (m_surveyInAccHistory.size() > 8000)
        m_surveyInAccHistory.removeFirst();

    emit surveyInAccHistoryChanged();
}

// --- NEO-M8P / GpsLink ------------------------------------------------

QString GpsdoModel::snrAvgText() const {
    if (m_satellites.isEmpty())
        return QStringLiteral("—");

    int sum = 0;
    int count = 0;
    for (const auto &sat : m_satellites) {
        if (sat.usedInFix) {
            sum += sat.cno;
            ++count;
        }
    }
    if (count == 0)
        return QStringLiteral("—");

    const double avg = static_cast<double>(sum) / count;
    return QStringLiteral("%1 dBHz").arg(avg, 0, 'f', 0);
}

QString GpsdoModel::fixTypeText() const {
    if (!m_gpsFix.valid)
        return QStringLiteral("No data");
    if (!m_gpsFix.fixOk)
        return QStringLiteral("No fix");
    switch (m_gpsFix.fixType) {
    case 0: return QStringLiteral("No fix");
    case 1: return QStringLiteral("Dead-reckoning");
    case 2: return QStringLiteral("2D fix");
    case 3: return QStringLiteral("3D fix");
    case 4: return QStringLiteral("GPS + DR");
    case 5: return QStringLiteral("Time only");
    default: return QStringLiteral("Unknown");
    }
}

QString GpsdoModel::hdopText() const {
    if (!m_gpsFix.valid)
        return QStringLiteral("—");
    return QString::number(m_gpsFix.hdop, 'f', 2);
}

QString GpsdoModel::surveyInDurationText() const {
    if (!m_surveyIn.active && !m_surveyIn.valid && m_surveyIn.observations == 0)
        return QStringLiteral("— (survey-in not active)");
    const quint32 s = m_surveyIn.durationSec;
    if (s < 3600)
        return QStringLiteral("%1m").arg(s / 60);
    const quint32 hours = s / 3600;
    const quint32 mins = (s % 3600) / 60;
    if (hours < 24)
        return QStringLiteral("%1h%2m").arg(hours).arg(mins, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1d %2h").arg(hours / 24).arg(hours % 24);
}

QString GpsdoModel::surveyInAccuracyText() const {
    if (!m_surveyIn.active && !m_surveyIn.valid && m_surveyIn.observations == 0)
        return QStringLiteral("—");
    // meanVarMm2 is a 3D variance in mm² -> stddev in mm is the square
    // root, divided by 1000 for meters.
    const double stddevM = std::sqrt(static_cast<double>(m_surveyIn.meanVarMm2)) / 1000.0;
    return QStringLiteral("±%1 m").arg(stddevM, 0, 'f', 2);
}

// --- TSic 506F / "Base plate" temperature -----------------------------

// Ready-to-display text, including degree symbol + "C" — requested
// (18-08-2026): "there should be a degree symbol and a C after the
// temperature". One decimal, matching the sensor's specified accuracy
// (±0.1K over the 5..45°C range, see Tsic506Driver.h) — more decimals
// would suggest a precision the sensor doesn't actually deliver.
QString GpsdoModel::tempText() const {
    if (!m_hasTsicData)
        return QStringLiteral("—");
    return QStringLiteral("%1°C").arg(m_lastTempC, 0, 'f', 1);
}

// Throttled relative to the sensor's 10Hz sample rate (see
// Tsic506Driver.h) — pushing every sample would fill the 24h
// history/8000-point limit (same cap as pushAccHistoryPoint()) within a
// few minutes. One point per ~10s is plenty for a temperature trend
// (which by nature changes slowly) and comfortably fits within the
// 8000-point limit over 24 hours (24*3600/10 = 8640, so the time cutoff
// prunes slightly before the hard limit below would ever be reached).
void GpsdoModel::pushTempHistoryPoint(double celsius) {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    if (m_lastTempHistoryPushEpoch != 0.0 && (epoch - m_lastTempHistoryPushEpoch) < 10.0)
        return;
    m_lastTempHistoryPushEpoch = epoch;

    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), celsius);
    m_tempHistory.append(point);

    const double cutoff = epoch - 24.0 * 3600.0;
    while (!m_tempHistory.isEmpty() &&
           m_tempHistory.constFirst().toMap().value(QStringLiteral("t")).toDouble() < cutoff) {
        m_tempHistory.removeFirst();
    }
    while (m_tempHistory.size() > 8000) {
        m_tempHistory.removeFirst();
    }

    emit tempHistoryChanged();
}

// --- MCP3426 / lamp/xtal voltage -------------------------------------

QString GpsdoModel::lampVoltageText() const {
    if (!m_hasLampData)
        return QStringLiteral("—");
    return QStringLiteral("%1 V").arg(m_lampVoltage, 0, 'f', 2);
}

QString GpsdoModel::xtalVoltageText() const {
    if (!m_hasXtalData)
        return QStringLiteral("—");
    return QStringLiteral("%1 V").arg(m_xtalVoltage, 0, 'f', 2);
}

// 1 point per hour (LPRO-101 aging is a slow trend over days/weeks, see
// the "Lamp voltage — aging vs. lock-search jitter" section in the
// project brief) — deliberately NOT the live/instant voltage, which
// already has its own spot in lampVoltageText()/the Overview tile. No
// time cutoff (unlike pushTempHistoryPoint()/pushAccHistoryPoint()):
// LampAgingPage.qml offers a "30d"/"All" zoom option, so a 24h cutoff
// would make that pointless. Only a generous hard point cap as a backstop
// (20,000 points at 1/hour = >2 years of history, plenty to never be hit
// in practice, but prevents unbounded growth should the app keep running
// for months without a restart).
void GpsdoModel::pushLampHistoryPoint(double voltage) {
    // Below this there is no LPRO connected (or no lamp signal at all), not an
    // aging lamp: recording it would drag the trend down to zero. Checked
    // before the throttle, so the first real reading is stored right away.
    constexpr double kMinRecordedLampVolts = 0.5;
    if (voltage < kMinRecordedLampVolts)
        return;

    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    if (m_lastLampHistoryPushEpoch != 0.0 && (epoch - m_lastLampHistoryPushEpoch) < 3600.0)
        return;
    m_lastLampHistoryPushEpoch = epoch;

    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), voltage);
    m_lampHistory.append(point);

    while (m_lampHistory.size() > 20000) {
        m_lampHistory.removeFirst();
    }

    // Persistence (18-08-2026): append-only, so a crash/power loss costs
    // at most the very last point instead of the whole history (unlike
    // rewriting the complete file every time). Empty path =
    // loadLampHistory() never called (e.g. old test-cli paths) — then
    // simply stays in-memory only, as before.
    if (!m_lampHistoryFilePath.isEmpty()) {
        QFile file(m_lampHistoryFilePath);
        if (file.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream out(&file);
            out << QString::number(epoch, 'f', 3) << ',' << QString::number(voltage, 'f', 6) << '\n';
        } else {
            qWarning().noquote() << QStringLiteral("lampHistory: could not open %1 for writing — point only kept in-memory.")
                                         .arg(m_lampHistoryFilePath);
        }
    }

    // adcChanged() (already emitted by onAdcVoltage() before this call)
    // already covers lampVoltageText()/xtalVoltageText() — lampHistory
    // needs its own NOTIFY because LampAgingPage.qml only listens to
    // adcChanged via the same property group, so this is deliberately the
    // same emit as the rest of the ADC properties instead of a separate
    // signal (no separate lampHistoryChanged() needed, unlike
    // tempHistoryChanged() — that follows a DIFFERENT Q_PROPERTY cluster
    // with its own NOTIFY).
}

// --- BITE lock detect (LPRO-101 J1 pin 6) on GPIO27 --------------------

// Translates the raw boolean into the UI text Wilfred confirmed
// (17-08-2026): LOW (locked) -> "Atomic lock", HIGH (unlocked/warming up)
// -> "Warm-up". Replaces the fix-type tile on the Overview screen.
//
// LOW on its own proves nothing: the level divider on the HAT also pulls
// GPIO27 low when no LPRO is connected at all. "Atomic lock" therefore
// also requires a lamp voltage that shows a working LPRO; the datasheet
// calls anything below 3 V a unit that needs service.
QString GpsdoModel::biteLockText() const {
    constexpr double kMinLampVolts = 3.0;

    if (!m_hasBiteLockData)
        return QStringLiteral("—");
    if (!m_biteLocked)
        return QStringLiteral("Warm-up");
    if (!m_hasLampData) // lamp voltage unknown (no ADC): can't confirm either way
        return QStringLiteral("—");
    return m_lampVoltage >= kMinLampVolts ? QStringLiteral("Atomic lock")
                                          : QStringLiteral("No LPRO / lamp");
}

QVariantList GpsdoModel::satellites() const {
    QVariantList list;
    list.reserve(m_satellites.size());
    for (const auto &s : m_satellites) {
        QVariantMap m;
        m.insert(QStringLiteral("svid"), s.svid);
        m.insert(QStringLiteral("elevationDeg"), s.elevationDeg);
        m.insert(QStringLiteral("azimuthDeg"), s.azimuthDeg);
        m.insert(QStringLiteral("cno"), s.cno);
        m.insert(QStringLiteral("usedInFix"), s.usedInFix);
        m.insert(QStringLiteral("unhealthy"), s.unhealthy);
        list.append(m);
    }
    return list;
}
