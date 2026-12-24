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
//       a. No full-survey position saved? Then there's nothing to
//          compare against and Fixed Mode is simply left as it is.
//       b. A saved position does exist? Then disableTimeMode() — the
//          module goes back to computing an independent 3D fix — and check
//          it as described under "The position check" below. If no usable
//          fix arrives at all within kFirstFixTimeoutMs, the saved position
//          is restored without judging.
//  3. Every time a FULL Survey-In actually completes (surveyInUpdated with
//     valid==true && active==false and a duration of at least the
//     configured minimum), the result is saved as the new "last known good"
//     position, together with that duration. Only such a saved position is
//     ever used: a file without a (long enough) survey duration is ignored.
//  4. If we see timeMode==0 (Disabled — the module lost power, e.g. after
//     the Pi was switched off) and a full-survey position is saved, we do
//     NOT start a new Survey-In right away but run the same position check.
//     There is deliberately no timeout here: without a fix nothing is
//     decided. --reset-survey-in skips the restore.
//
// The position check: restoring may be quick, but concluding "the antenna
// has moved" costs a day of Survey-In, so that needs certainty. Single
// fixes can be meters off right after a (cold) start.
//  - From the first usable fix, kSettleMs is ignored; after that one
//    average per kBlockMs.
//  - An average within the threshold of the saved position: not moved ->
//    setFixedPosition() at once.
//  - An average more than kClearlyMovedMeters away: moved -> startSurveyIn()
//    at once, that is not measurement noise.
//  - In between: keep measuring until the last kStableBlocks averages lie
//    within kStableSpreadMeters of each other, then decide on their mean.
//  - After kMaxCheckMs the latest average decides.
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
// accuracy for the duration of the verification (typically 2 minutes, up to
// 30 if in doubt), even during plain iterating/restarting in development. For a
// module that keeps running for weeks/months at a stretch, that barely
// matters.

#include <QElapsedTimer>
#include <QList>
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
    // restoreSaved: false forces a fresh Survey-In on a Disabled module
    // (--reset-survey-in) instead of restoring the saved position.
    void begin(quint32 minDurationSeconds, quint32 varLimitMm2, double moveThresholdMeters,
               bool restoreSaved = true);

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
        CheckingPosition,
    };

    struct Ecef {
        double x = 0.0, y = 0.0, z = 0.0; // cm
    };

    static QString stateFilePath();
    // Only returns true for a position from a full Survey-In (see step 3).
    bool loadPersistedPosition(qint32 &xcm, qint32 &ycm, qint32 &zcm, quint32 &varMm2) const;
    void savePersistedPosition(qint32 xcm, qint32 ycm, qint32 zcm, quint32 varMm2,
                               quint32 durationSec);
    void startCheck(qint32 xcm, qint32 ycm, qint32 zcm, quint32 varMm2);
    void startBlock();
    void evaluateBlock();
    double distanceToSavedMeters(const Ecef &p) const;
    void restoreSavedPosition();
    void startNewSurvey();

    GpsLink *m_gpsLink = nullptr;
    State    m_state = State::Idle;

    bool m_restoreSaved = true;

    // Runs from the first usable fix of a position check.
    QElapsedTimer m_checkClock;
    qint64 m_blockStartMs = 0;
    // The most recent block averages, newest last (at most kStableBlocks).
    QList<Ecef> m_blocks;
    // Set for a check after an app restart: we took the module out of
    // Fixed Mode ourselves, so it must not stay Disabled without a fix.
    bool m_fallbackNeeded = false;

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

    static constexpr int kSettleMs = 60000;
    static constexpr int kBlockMs = 60000;
    static constexpr int kMaxCheckMs = 30 * 60000;
    static constexpr int kStableBlocks = 5;
    static constexpr double kStableSpreadMeters = 2.0;
    static constexpr double kClearlyMovedMeters = 100.0;
    // A block with fewer fix updates than this (the fix was away for most
    // of it) is thrown away.
    static constexpr int kMinBlockSamples = 30;
    // After an app restart only, see m_fallbackNeeded.
    static constexpr int kFirstFixTimeoutMs = 90000;
};
