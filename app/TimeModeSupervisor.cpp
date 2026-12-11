#include "TimeModeSupervisor.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>

#include <cmath>

TimeModeSupervisor::TimeModeSupervisor(GpsLink *gpsLink, QObject *parent)
    : QObject(parent), m_gpsLink(gpsLink) {
    m_verifyTimeout.setSingleShot(true);
    m_verifyTimeout.setInterval(kVerifyTimeoutMs);
    connect(&m_verifyTimeout, &QTimer::timeout, this, &TimeModeSupervisor::onVerifyTimeout);

    connect(m_gpsLink, &GpsLink::timeModeReported, this, &TimeModeSupervisor::onTimeModeReported);
    connect(m_gpsLink, &GpsLink::fixUpdated, this, &TimeModeSupervisor::onFixUpdated);
    connect(m_gpsLink, &GpsLink::surveyInUpdated, this, &TimeModeSupervisor::onSurveyInUpdated);
    connect(m_gpsLink, &GpsLink::ackReceived, this, &TimeModeSupervisor::onAckReceived);
}

void TimeModeSupervisor::begin(quint32 minDurationSeconds, quint32 varLimitMm2, double moveThresholdMeters) {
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
    if (timeMode != 2) // only Fixed Mode is interesting here
        return;
    if (m_state != State::Idle)
        return; // verification already running (or just finished) -- don't start twice

    qint32 xcm = 0, ycm = 0, zcm = 0;
    quint32 varMm2 = 0;
    if (!loadPersistedPosition(xcm, ycm, zcm, varMm2)) {
        // Very first time this feature runs while the module is already
        // Fixed (e.g. an earlier session from before TimeModeSupervisor
        // existed) -- nothing to compare against. Wait for the next
        // NAV-SOL with a valid ECEF position (that IS the current,
        // already-fixed reference) and simply save it as the starting
        // point for future runs.
        QTextStream(stderr) << "TimeModeSupervisor: module is already Fixed but there is no saved "
                                "reference position yet -- current position is being recorded as "
                                "the baseline (no verification this run).\n";
        return;
    }

    QTextStream(stderr) << "TimeModeSupervisor: module is Fixed -- verifying position against the "
                            "saved reference (briefly going back to a normal 3D fix)...\n";
    m_verifyAgainstXcm = xcm;
    m_verifyAgainstYcm = ycm;
    m_verifyAgainstZcm = zcm;
    m_verifyAgainstVarMm2 = varMm2;
    m_sampleSumXcm = m_sampleSumYcm = m_sampleSumZcm = 0;
    m_sampleCount = 0;
    m_state = State::CollectingVerificationSamples;

    m_gpsLink->disableTimeMode();
    m_verifyTimeout.start();
}

void TimeModeSupervisor::onFixUpdated(const GpsFix &fix) {
    if (!fix.hasEcef)
        return;

    if (m_state == State::Idle) {
        // Bootstrap path (see onTimeModeReported): no saved position
        // known. As long as no state file has been confirmed yet, we
        // record the next incoming Fixed position as the reference.
        // m_persistedFileConfirmed prevents this from triggering a file
        // read again every second (1Hz fix rate) once that's been
        // established.
        if (m_persistedFileConfirmed)
            return;
        if (!fix.fixOk)
            return; // without a fix the ECEF position is garbage (0/0/0) -- don't save it
        qint32 existingX = 0, existingY = 0, existingZ = 0;
        quint32 existingVar = 0;
        if (loadPersistedPosition(existingX, existingY, existingZ, existingVar)) {
            m_persistedFileConfirmed = true;
            return;
        }
        savePersistedPosition(fix.ecefXcm, fix.ecefYcm, fix.ecefZcm, m_varLimitMm2);
        m_persistedFileConfirmed = true;
        return;
    }

    if (m_state != State::CollectingVerificationSamples)
        return;
    if (!fix.fixOk)
        return; // no usable fix yet after disableTimeMode(), skip

    m_sampleSumXcm += fix.ecefXcm;
    m_sampleSumYcm += fix.ecefYcm;
    m_sampleSumZcm += fix.ecefZcm;
    ++m_sampleCount;

    if (m_sampleCount >= kMaxVerifySamples) {
        m_verifyTimeout.stop();
        finishVerification();
    }
}

void TimeModeSupervisor::onVerifyTimeout() {
    if (m_state == State::CollectingVerificationSamples)
        finishVerification();
}

void TimeModeSupervisor::finishVerification() {
    if (m_state != State::CollectingVerificationSamples)
        return;
    m_state = State::Idle;

    if (m_sampleCount < kMinVerifySamples) {
        QTextStream(stderr) << "TimeModeSupervisor: too few fresh positions received ("
                             << m_sampleCount << "/" << kMinVerifySamples
                             << " needed within " << (kVerifyTimeoutMs / 1000)
                             << "s) -- falling back safely to the saved position without "
                                "judging whether it has moved.\n";
        m_gpsLink->setFixedPosition(m_verifyAgainstXcm, m_verifyAgainstYcm, m_verifyAgainstZcm,
                                     m_verifyAgainstVarMm2);
        return;
    }

    const double avgXcm = static_cast<double>(m_sampleSumXcm) / m_sampleCount;
    const double avgYcm = static_cast<double>(m_sampleSumYcm) / m_sampleCount;
    const double avgZcm = static_cast<double>(m_sampleSumZcm) / m_sampleCount;

    const double dxM = (avgXcm - m_verifyAgainstXcm) / 100.0;
    const double dyM = (avgYcm - m_verifyAgainstYcm) / 100.0;
    const double dzM = (avgZcm - m_verifyAgainstZcm) / 100.0;
    const double distanceM = std::sqrt(dxM * dxM + dyM * dyM + dzM * dzM);

    QTextStream(stderr) << "TimeModeSupervisor: averaged " << m_sampleCount << " fresh positions, "
                         << "distance from the saved reference: " << distanceM << " m "
                         << "(threshold " << m_moveThresholdMeters << " m).\n";

    if (distanceM < m_moveThresholdMeters) {
        QTextStream(stderr) << "TimeModeSupervisor: no (relevant) movement -- "
                                "Fixed Mode restored with the known, accurate position.\n";
        m_gpsLink->setFixedPosition(m_verifyAgainstXcm, m_verifyAgainstYcm, m_verifyAgainstZcm,
                                     m_verifyAgainstVarMm2);
    } else {
        QTextStream(stderr) << "TimeModeSupervisor: antenna appears to have moved -- starting a "
                                "fresh Survey-In (min " << m_minDurationSeconds << "s).\n";
        m_gpsLink->startSurveyIn(m_minDurationSeconds, m_varLimitMm2);
        // Result is saved via onSurveyInUpdated() once the new Survey-In
        // completes (valid && !active).
    }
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
    savePersistedPosition(status.meanXcm, status.meanYcm, status.meanZcm, status.meanVarMm2);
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
    xcm = obj.value(QStringLiteral("ecefXcm")).toInt();
    ycm = obj.value(QStringLiteral("ecefYcm")).toInt();
    zcm = obj.value(QStringLiteral("ecefZcm")).toInt();
    varMm2 = static_cast<quint32>(obj.value(QStringLiteral("posVarMm2")).toDouble());
    return true;
}

void TimeModeSupervisor::savePersistedPosition(qint32 xcm, qint32 ycm, qint32 zcm, quint32 varMm2) {
    if (m_lastWrittenKnown && xcm == m_lastWrittenXcm && ycm == m_lastWrittenYcm
        && zcm == m_lastWrittenZcm && varMm2 == m_lastWrittenVarMm2)
        return; // unchanged -- no needless SD card write

    QJsonObject obj;
    obj[QStringLiteral("ecefXcm")] = xcm;
    obj[QStringLiteral("ecefYcm")] = ycm;
    obj[QStringLiteral("ecefZcm")] = zcm;
    obj[QStringLiteral("posVarMm2")] = static_cast<double>(varMm2);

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
    m_persistedFileConfirmed = true;
}
