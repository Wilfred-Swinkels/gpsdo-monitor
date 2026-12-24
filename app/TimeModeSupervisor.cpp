#include "TimeModeSupervisor.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>

#include <algorithm>
#include <cmath>

TimeModeSupervisor::TimeModeSupervisor(GpsLink *gpsLink, QObject *parent)
    : QObject(parent), m_gpsLink(gpsLink) {
    m_verifyTimeout.setSingleShot(true);
    connect(&m_verifyTimeout, &QTimer::timeout, this, &TimeModeSupervisor::onVerifyTimeout);

    connect(m_gpsLink, &GpsLink::timeModeReported, this, &TimeModeSupervisor::onTimeModeReported);
    connect(m_gpsLink, &GpsLink::fixUpdated, this, &TimeModeSupervisor::onFixUpdated);
    connect(m_gpsLink, &GpsLink::surveyInUpdated, this, &TimeModeSupervisor::onSurveyInUpdated);
    connect(m_gpsLink, &GpsLink::ackReceived, this, &TimeModeSupervisor::onAckReceived);
}

void TimeModeSupervisor::begin(quint32 minDurationSeconds, quint32 varLimitMm2, double moveThresholdMeters,
                               bool restoreSaved) {
    m_restoreSaved = restoreSaved;
    m_minDurationSeconds = minDurationSeconds;
    m_varLimitMm2 = varLimitMm2;
    m_moveThresholdMeters = moveThresholdMeters;

    // Already handles the Disabled ("start Survey-In") and Survey-In-
    // running ("leave it alone") cases itself — the existing, safe
    // idempotent logic. We hook into the Fixed case separately via
    // timeModeReported() above to verify.
    if (!m_gpsLink->requestAutoSurveyIn(minDurationSeconds, varLimitMm2)) {
        QTextStream(stderr) << "TimeModeSupervisor: could not query Time Mode status "
                                "(GPS Time Mode does nothing this run).\n";
    }
}

void TimeModeSupervisor::onTimeModeReported(quint8 timeMode) {
    if (m_state != State::Idle)
        return; // already collecting -- don't start twice
    if (timeMode != 0 && timeMode != 2)
        return; // Survey-In running (or completed): leave it alone

    qint32 xcm = 0, ycm = 0, zcm = 0;
    quint32 varMm2 = 0;
    const bool haveSaved = loadPersistedPosition(xcm, ycm, zcm, varMm2);

    if (timeMode == 0) {
        if (!m_restoreSaved || !haveSaved)
            return; // GpsLink starts a fresh Survey-In
        m_gpsLink->cancelAutoSurveyIn();
        QTextStream(stderr) << "TimeModeSupervisor: module is Disabled but a full-survey position is "
                                "saved -- checking it against a fresh fix before restoring.\n";
        m_fallbackNeeded = false;
        startCheck(xcm, ycm, zcm, varMm2);
        return;
    }

    if (!haveSaved) {
        QTextStream(stderr) << "TimeModeSupervisor: module is Fixed and there is no full-survey position "
                                "saved -- leaving Fixed Mode as it is.\n";
        return;
    }

    QTextStream(stderr) << "TimeModeSupervisor: module is Fixed -- verifying position against the "
                            "saved reference (briefly going back to a normal 3D fix)...\n";
    m_fallbackNeeded = true;
    startCheck(xcm, ycm, zcm, varMm2);
    m_gpsLink->disableTimeMode();
    m_verifyTimeout.start(kFirstFixTimeoutMs);
}

void TimeModeSupervisor::startCheck(qint32 xcm, qint32 ycm, qint32 zcm, quint32 varMm2) {
    m_verifyAgainstXcm = xcm;
    m_verifyAgainstYcm = ycm;
    m_verifyAgainstZcm = zcm;
    m_verifyAgainstVarMm2 = varMm2;
    m_blocks.clear();
    m_checkClock.invalidate();
    m_state = State::CheckingPosition;
}

void TimeModeSupervisor::startBlock() {
    m_sampleSumXcm = m_sampleSumYcm = m_sampleSumZcm = 0;
    m_sampleCount = 0;
}

void TimeModeSupervisor::onFixUpdated(const GpsFix &fix) {
    if (m_state != State::CheckingPosition || !fix.hasEcef || !fix.fixOk)
        return; // without a usable fix the ECEF position is garbage

    if (!m_checkClock.isValid()) {
        m_checkClock.start();
        m_blockStartMs = kSettleMs;
        startBlock();
        // There is a fix, so the blocks decide from here on. The timer only
        // remains as a backstop in case the fix disappears again.
        if (m_fallbackNeeded)
            m_verifyTimeout.start(kMaxCheckMs + kBlockMs);
    }

    const qint64 elapsed = m_checkClock.elapsed();
    if (elapsed < kSettleMs)
        return;
    m_sampleSumXcm += fix.ecefXcm;
    m_sampleSumYcm += fix.ecefYcm;
    m_sampleSumZcm += fix.ecefZcm;
    ++m_sampleCount;
    if (elapsed < m_blockStartMs + kBlockMs)
        return;

    m_blockStartMs = elapsed;
    if (m_sampleCount >= kMinBlockSamples)
        evaluateBlock();
    startBlock();
}

double TimeModeSupervisor::distanceToSavedMeters(const Ecef &p) const {
    return std::hypot(p.x - m_verifyAgainstXcm, p.y - m_verifyAgainstYcm, p.z - m_verifyAgainstZcm) / 100.0;
}

void TimeModeSupervisor::evaluateBlock() {
    const Ecef block{static_cast<double>(m_sampleSumXcm) / m_sampleCount,
                     static_cast<double>(m_sampleSumYcm) / m_sampleCount,
                     static_cast<double>(m_sampleSumZcm) / m_sampleCount};
    m_blocks.append(block);
    if (m_blocks.size() > kStableBlocks)
        m_blocks.removeFirst();

    const double distanceM = distanceToSavedMeters(block);
    const qint64 seconds = m_checkClock.elapsed() / 1000;
    QTextStream(stderr) << "TimeModeSupervisor: after " << seconds << "s the average is " << distanceM
                        << " m from the saved position (threshold " << m_moveThresholdMeters << " m).\n";

    if (distanceM < m_moveThresholdMeters) {
        restoreSavedPosition();
        return;
    }
    if (distanceM > kClearlyMovedMeters) {
        startNewSurvey();
        return;
    }

    double spreadM = 0.0;
    Ecef mean;
    for (const Ecef &a : m_blocks) {
        mean.x += a.x / m_blocks.size();
        mean.y += a.y / m_blocks.size();
        mean.z += a.z / m_blocks.size();
        for (const Ecef &b : m_blocks)
            spreadM = std::max(spreadM, std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) / 100.0);
    }

    double decideOnM = 0.0;
    if (m_blocks.size() == kStableBlocks && spreadM <= kStableSpreadMeters) {
        decideOnM = distanceToSavedMeters(mean);
        QTextStream(stderr) << "TimeModeSupervisor: position is stable (spread " << spreadM << " m).\n";
    } else if (m_checkClock.elapsed() >= kMaxCheckMs) {
        decideOnM = distanceM;
        QTextStream(stderr) << "TimeModeSupervisor: position did not stabilize, deciding on the latest "
                                "average.\n";
    } else {
        return; // not sure yet, keep measuring
    }

    if (decideOnM < m_moveThresholdMeters)
        restoreSavedPosition();
    else
        startNewSurvey();
}

void TimeModeSupervisor::restoreSavedPosition() {
    m_state = State::Idle;
    m_verifyTimeout.stop();
    QTextStream(stderr) << "TimeModeSupervisor: restoring Fixed Mode with the saved position.\n";
    m_gpsLink->setFixedPosition(m_verifyAgainstXcm, m_verifyAgainstYcm, m_verifyAgainstZcm,
                                 m_verifyAgainstVarMm2);
}

void TimeModeSupervisor::startNewSurvey() {
    m_state = State::Idle;
    m_verifyTimeout.stop();
    QTextStream(stderr) << "TimeModeSupervisor: antenna appears to have moved -- starting a "
                            "fresh Survey-In (min " << m_minDurationSeconds << "s).\n";
    m_gpsLink->startSurveyIn(m_minDurationSeconds, m_varLimitMm2);
    // Result is saved via onSurveyInUpdated() once the new Survey-In
    // completes (valid && !active).
}

void TimeModeSupervisor::onVerifyTimeout() {
    if (m_state != State::CheckingPosition)
        return;
    QTextStream(stderr) << "TimeModeSupervisor: no usable fix -- falling back safely to the saved "
                            "position without judging whether it has moved.\n";
    restoreSavedPosition();
}

void TimeModeSupervisor::onAckReceived(quint8 msgClass, quint8 msgId, bool acked) {
    if (msgClass != 0x06 || msgId != 0x71) // only CFG-TMODE3 is relevant here
        return;
    if (acked)
        return; // accepted -- nothing special needed, normal flow continues
    if (m_triedDirectSetFallback)
        return; // already tried once this session -- don't keep repeating

    // The module even rejects the empty CFG-TMODE POLL. Some (especially
    // cheaper) modules/firmware builds don't correctly implement the poll
    // variant of a message, while a real Set command (with content) does
    // work fine -- so try it directly once as a test, instead of just
    // leaving it at that. Safe to try: there was never a valid
    // Survey-In/Fixed Mode on this module, so there's nothing to disrupt.
    m_triedDirectSetFallback = true;
    QTextStream(stderr) << "TimeModeSupervisor: module rejected the CFG-TMODE3 status request (poll) "
                            "(NAK) -- trying a direct Survey-In command once as a test (with content, "
                            "not a poll)...\n";
    m_gpsLink->startSurveyIn(m_minDurationSeconds, m_varLimitMm2);
}

void TimeModeSupervisor::onSurveyInUpdated(const SurveyInStatus &status) {
    if (!status.valid || status.active)
        return; // only an actually COMPLETED Survey-In is a new reference
    if (m_minDurationSeconds == 0 || status.durationSec < m_minDurationSeconds)
        return; // not a full survey (or --skip-time-mode): keep what we have
    savePersistedPosition(status.meanXcm, status.meanYcm, status.meanZcm, status.meanVarMm2,
                          status.durationSec);
}

QString TimeModeSupervisor::stateFilePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/gps_fixed_position.json");
}

bool TimeModeSupervisor::loadPersistedPosition(qint32 &xcm, qint32 &ycm, qint32 &zcm, quint32 &varMm2) const {
    QFile file(stateFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return false;
    const QJsonObject obj = doc.object();
    if (!obj.contains(QStringLiteral("ecefXcm")) || !obj.contains(QStringLiteral("ecefYcm"))
        || !obj.contains(QStringLiteral("ecefZcm")))
        return false;
    if (obj.value(QStringLiteral("surveyDurationSec")).toDouble() < m_minDurationSeconds)
        return false; // not (provably) from a full Survey-In
    xcm = obj.value(QStringLiteral("ecefXcm")).toInt();
    ycm = obj.value(QStringLiteral("ecefYcm")).toInt();
    zcm = obj.value(QStringLiteral("ecefZcm")).toInt();
    varMm2 = static_cast<quint32>(obj.value(QStringLiteral("posVarMm2")).toDouble());
    return true;
}

void TimeModeSupervisor::savePersistedPosition(qint32 xcm, qint32 ycm, qint32 zcm, quint32 varMm2,
                                               quint32 durationSec) {
    if (m_lastWrittenKnown && xcm == m_lastWrittenXcm && ycm == m_lastWrittenYcm
        && zcm == m_lastWrittenZcm && varMm2 == m_lastWrittenVarMm2)
        return; // unchanged -- no needless SD card write

    QJsonObject obj;
    obj[QStringLiteral("ecefXcm")] = xcm;
    obj[QStringLiteral("ecefYcm")] = ycm;
    obj[QStringLiteral("ecefZcm")] = zcm;
    obj[QStringLiteral("posVarMm2")] = static_cast<double>(varMm2);
    obj[QStringLiteral("surveyDurationSec")] = static_cast<double>(durationSec);

    QFile file(stateFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream(stderr) << "TimeModeSupervisor: could not save reference position to "
                             << file.fileName() << "\n";
        return;
    }
    file.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));

    m_lastWrittenKnown = true;
    m_lastWrittenXcm = xcm;
    m_lastWrittenYcm = ycm;
    m_lastWrittenZcm = zcm;
    m_lastWrittenVarMm2 = varMm2;
}
