#pragma once
//
// TimeModeSupervisor.h — automatic orchestration on top of GpsLink's GPS
// Time Mode functions (see GpsLink.h), for the "has the antenna moved?"
// verification at app startup. Runs UNCONDITIONALLY on every app start as
// soon as --gps is given — no separate CLI flag needed (at Wilfred's
// explicit request: "I don't want to do extra CLI handling, this has to
// happen automatically when the program starts"), see main.cpp.
//
// Why this is its own class and not part of GpsLink/GpsdoModel:
//  - GpsLink is deliberately a thin UBX protocol layer (parses messages,
//    sends commands, no policy).
//  - GpsdoModel is deliberately a pure translation layer to QML, does no
//    I/O itself.
//  - This IS policy — a state machine with a timeout, a threshold-value
//    decision, and persistent storage — which belongs in neither of those.
//
// What this solves: GpsLink::requestAutoSurveyIn() (see GpsLink.h) is
// deliberately designed so that a simple app restart NEVER disrupts a
// running Survey-In or an already-reached Fixed Mode — that's the safe
// default. But that also means that once Fixed, there's no check at all
// anymore whether the antenna has physically moved in the meantime: in
// Fixed Mode the receiver no longer computes an independent position to
// compare against (see GpsLink.h at requestAutoSurveyIn()). This class
// implements what was earlier deliberately rejected there as "no automatic
// heuristic", but is now explicitly requested by Wilfred: at startup, if
// the module is already Fixed, briefly go back to a plain (Disabled) 3D
// fix, average a few fresh positions, and only then decide.
//
// State machine, triggered by begin():
//  1. We poll the current Time Mode via GpsLink::requestAutoSurveyIn() —
//     that command already handles the Disabled and Survey-In-running
//     cases itself (starts Survey-In or leaves it alone, unchanged
//     behavior).
//  2. INDEPENDENTLY of that, we also listen ourselves to
//     GpsLink::timeModeReported(). If we see timeMode==2 (Fixed):
//       a. No previously saved position known (very first run with this
//          feature, or the state file is gone)? Then there's nothing to
//          compare against — the CURRENT (Fixed) ECEF position from the
//          next NAV-SOL is simply saved as "last known good" and nothing
//          else happens. This prevents the very first time this feature
//          runs from immediately triggering an unnecessary re-survey.
//       b. A saved position does exist? Then actually verify:
//          - disableTimeMode() — the module goes back to computing an
//            independent 3D fix (as before Survey-In).
//          - Collect up to kMaxVerifySamples fresh fixUpdated() readings
//            with fixOk && hasEcef, with a timeout of kVerifyTimeoutMs so
//            we never wait forever if the fix stays away for whatever
//            reason.
//          - Too few samples within the timeout (antenna/cable problem,
//            poor sky view)? Then do NOT just guess: simply restore the
//            old, known position via setFixedPosition() with no further
//            action — safer than using a partial/unreliable measurement
//            to decide about "moved".
//          - Enough samples? Average them, compute the 3D distance (in
//            meters) to the saved position.
//              * Smaller than the threshold: not moved -> simply restore
//                the old, accurate position with setFixedPosition() (no
//                new days-long Survey-In needed).
//              * Greater than or equal: probably moved -> start a fresh
//                Survey-In (startSurveyIn(), same parameters as a normal
//                automatic Survey-In).
//  3. Every time a Survey-In actually completes (surveyInUpdated with
//     valid==true && active==false), the result is saved as the new "last
//     known good" position — this covers both the first-time Survey-In
//     (step 2a) and a renewed Survey-In after a detected move (step 2b).
//
// Persistent storage: a small JSON file under
// QStandardPaths::AppDataLocation. Needed because the module itself only
// remembers its Time Mode state in RAM (see GpsLink.h) — on a power-cycled
// USB module (e.g. the Pi itself restarts, or the module gets
// disconnected) there's otherwise nothing left to compare against without
// this storage of our own.
//
// Trade-off to keep in mind (deliberately accepted by Wilfred): this
// introduces a real cost relative to just the earlier-built
// zero-disruption GpsLink::requestAutoSurveyIn() alone — on EVERY app
// restart while the module is already Fixed, Time Mode loses its full
// accuracy for the duration of the verification (typically a few tens of
// seconds), even during plain iterating/restarting in development. For a
// module that keeps running for weeks/months at a stretch, that barely
// matters.

#include <QObject>
#include <QString>
#include <QTimer>

#include "GpsLink.h"

class TimeModeSupervisor : public QObject {
    Q_OBJECT
public:
    explicit TimeModeSupervisor(GpsLink *gpsLink, QObject *parent = nullptr);

    // Starts the state machine above. minDurationSeconds/varLimitMm2: same
    // meaning as for GpsLink::startSurveyIn() — used both for the first
    // Survey-In (via requestAutoSurveyIn()) and for a renewed Survey-In
    // after a detected move.
    // moveThresholdMeters: 3D distance from the saved position above which
    // the antenna is considered "moved".
    void begin(quint32 minDurationSeconds, quint32 varLimitMm2, double moveThresholdMeters);

private slots:
    void onTimeModeReported(quint8 timeMode);
    void onFixUpdated(const GpsFix &fix);
    void onSurveyInUpdated(const SurveyInStatus &status);
    void onVerifyTimeout();
    // Fallback for modules/firmware that reject the CFG-TMODE POLL (empty
    // message) (NAK) but may well accept a real Set command (with
    // content) — some (especially cheaper) implementations have that kind
    // of asymmetry. See main.cpp/GpsLink.h for why this exists: on
    // Wilfred's real LEA-5T, the poll came back with a NAK, even though
    // the device really is labeled "5T" (the timing variant).
    void onAckReceived(quint8 msgClass, quint8 msgId, bool acked);

private:
    enum class State {
        Idle,
        CollectingVerificationSamples,
    };

    static QString stateFilePath();
    bool loadPersistedPosition(qint32 &xcm, qint32 &ycm, qint32 &zcm, quint32 &varMm2) const;
    void savePersistedPosition(qint32 xcm, qint32 ycm, qint32 zcm, quint32 varMm2);
    void finishVerification();

    GpsLink *m_gpsLink = nullptr;
    State    m_state = State::Idle;

    // Once we know a state file exists (via a successful load or save),
    // onFixUpdated() doesn't need to secretly re-check on every fix (1Hz)
    // whether the bootstrap path still applies.
    bool m_persistedFileConfirmed = false;

    // One-shot: prevents the NAK-on-poll fallback (onAckReceived) from
    // repeating itself if the direct Set command also keeps returning a
    // NAK.
    bool m_triedDirectSetFallback = false;

    quint32 m_minDurationSeconds = 0;
    quint32 m_varLimitMm2 = 0;
    double  m_moveThresholdMeters = 5.0;

    // Saved reference position the ongoing verification compares against
    // — kept separate from whatever may later be reloaded from the state
    // file, so a verification already in progress never gets a different
    // reference partway through.
    qint32  m_verifyAgainstXcm = 0;
    qint32  m_verifyAgainstYcm = 0;
    qint32  m_verifyAgainstZcm = 0;
    quint32 m_verifyAgainstVarMm2 = 0;

    // Sums instead of a list of samples — enough for a simple average, no
    // need to keep the individual measurements.
    qint64 m_sampleSumXcm = 0;
    qint64 m_sampleSumYcm = 0;
    qint64 m_sampleSumZcm = 0;
    int    m_sampleCount = 0;

    QTimer m_verifyTimeout;

    // Remembers what was last written TO DISK, so onSurveyInUpdated()
    // (which can keep receiving the same valid&&!active status every
    // second after a completed Survey-In, for as long as the module stays
    // Fixed) doesn't write to the SD card again on every identical update.
    bool    m_lastWrittenKnown = false;
    qint32  m_lastWrittenXcm = 0;
    qint32  m_lastWrittenYcm = 0;
    qint32  m_lastWrittenZcm = 0;
    quint32 m_lastWrittenVarMm2 = 0;

    // Enough to sufficiently average out noise in a single fix (typically
    // a few meters without Survey-In averaging), without making the
    // verification take needlessly long.
    static constexpr int kMaxVerifySamples = 20;
    static constexpr int kVerifyTimeoutMs = 90000; // 90s
    // Minimum number of samples to still base a meaningful "moved?"
    // decision on — with fewer, simply fall back safely to the old
    // position.
    static constexpr int kMinVerifySamples = 5;
};
