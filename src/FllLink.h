#pragma once
//
// FllLink.h — bit-bang serial link + fast-lock strategy for the VE2ZAZ
// GPS Std FLL controller (on Wilfred's HAT: a PIC18F2220 running the
// VE2ZAZ firmware, reached via GPIO instead of a USB-TTL adapter — the old
// QSerialPort/USB route was removed now that the definitive HAT version is
// under construction, see PROJECT_NOTES.md "Future plans -> HAT migration
// -> FLL").
//
// Based on VE2ZAZ's "GPS-Derived 10MHz Frequency Standard — USER MANUAL v1.1"
// (GPS_Std_UserMan_v1.1.pdf), sections 4.3, 4.4.2, 4.4.3, 4.4.4, 4.4.5, 5 and 6.
//
// Transport: 4800 8N1, via pigpio's bit-bang serial (gpioWaveAddSerial for
// TX, gpioSerialReadOpen/gpioSerialRead for RX, RX polled via a QTimer) —
// this is NOT a hardware UART, so QSerialPort is never applicable here.
// Empirically validated with the standalone gpsdo_fll_gpio_test program
// before this came about, including the pigpio pitfall that the TX GPIO
// must be EXPLICITLY set to output mode (otherwise the pin stays
// electrically input/high-Z, even though pigpio reports no error). Root
// needed (pigpio talks directly to /dev/gpiomem), shares the process-wide
// PigpioGuard with Tsic506Driver/BiteLockDriver.
//
// Strategy in short (sources: see .cpp):
//  - On opening, we first wait to see what state the device is already in
//    (it starts up on its own anyway, see section 4.3) — only based on the
//    FIRST received status line do we decide:
//      - not yet locked (U/H/D): force M02 (Sample Summing) + small S
//        (0x000A = 10 samples) so the first lock comes as fast as possible.
//      - already locked (L): don't disturb it with the acquisition phase —
//        treat it as confirmed immediately and switch to steady state.
//  - From the acquisition phase: once the FLL reports a number of
//    consecutive "L" (Locked) cycles in a row, switch to M01 (Sample
//    Voting) + large S (0x0200 = 512 samples), the setting the manual
//    itself recommends for the best long-term accuracy.
//  - N/L/H/F (negate/lock-limit/holdover-limit/coarse-fine threshold) are
//    NEVER touched automatically: the manual explicitly states this needs
//    to be tuned empirically per GPS/VCXO combination (section 4.4.4) —
//    not something to guess at in firmware logic. Settable manually via
//    setNegateThreshold()/setLockLimitThreshold()/setHoldoverThreshold()/
//    setFineCoarseThreshold() (12-12-2026, for the touchscreen FLL-settings
//    page) — but only ever in direct response to an explicit user action,
//    never from within this class itself.
//
#include <QObject>
#include <QByteArray>
#include <QChar>
#include <QList>
#include <QTimer>

// One parsed FLL status line (manual section 5.1).
// Example raw string: L | U | 01FF6 | + | F | 67FC | 0120 | FFFD | 007D | 03
struct FllStatus {
    QChar   state;              // L=Locked, U=Unlocked, H=Holdover, D=Disabled
    QChar   alarmLatch;         // U/B/T/H/.  (latched since the last 'A' command)
    quint16 dacValue = 0;       // 0x0000-0x3FFF, VCXO tuning voltage
    QChar   freqAdjSign;        // +/-/=/.
    QChar   freqAdjSize;        // C=coarse (step 16), F=fine (step 1), .
    quint16 freqReadout = 0;    // nominal 0x6800 (=160,000,000 pulses/16s)
    quint16 sampleCounter = 0;  // current counter within the averaging cycle
    qint16  accumFreqDiff = 0;  // two's complement, meaning depends on M01/M02
    quint16 timestamp = 0;      // free-running 16-bit counter, +1 per 16s
    quint16 holdoverCounter = 0;
    bool    valid = false;
};

// One parsed FLL parameter string (manual section 5.2), requested via the
// "P" command -- a different shape than FllStatus above (9 fields here vs.
// 10 there), and unlike FllStatus the device does NOT report this
// proactively on its own 16s cadence, only in direct response to "P".
// Example raw string: S 0128 | F 08 | L 04 | H 08 | W C8 | N 03 | O 02 | X 01 | M 01
struct FllParameters {
    quint16 sampleSize = 0;          // S: averaging cycle size (samples per DAC update)
    quint8  fineCoarseThreshold = 0; // F: coarse/fine switch-over threshold
    quint8  lockLimitThreshold = 0;  // L: lock-detect threshold
    quint8  holdoverThreshold = 0;   // H: holdover-entry threshold
    quint8  holdoverWait = 0;        // W: holdover wait time
    quint8  negateThreshold = 0;     // N: freq-change-negate threshold
    quint8  outputMode = 0;          // O: 10MHz output mode
    quint8  vcxoSlopeSign = 0;       // X: VCXO slope sign
    quint8  averagingMode = 0;       // M: 01=Voting, 02=Summing
    bool    valid = false;
};

class FllLink : public QObject {
    Q_OBJECT
public:
    explicit FllLink(QObject *parent = nullptr);

    // Opens the bit-bang serial link to the PIC18F2220 (VE2ZAZ firmware) on
    // Wilfred's HAT. txGpio/rxGpio are BCM GPIO numbers (current wiring:
    // TX=5 (Pi -> PIC RX), RX=6 (PIC TX -> Pi) — see the explanation at the
    // top of this file).
    bool open(int txGpio, int rxGpio);
    void close();

    enum class Phase { Acquisition, SteadyState };
    Phase phase() const { return m_phase; }

    // Made public (18-08-2026) for GpsdoModel::clearFllAlarm(): sends a
    // standalone VE2ZAZ command (e.g. "A" to clear the alarm latch). Was
    // already used internally by beginAcquisitionPhase() ("E"/"A"); this is
    // the first time something outside FllLink itself sends a command.
    void sendCommand(const QString &cmd);

    // Requests a fresh parameter string ("P", manual section 5.2) -- the
    // result comes back asynchronously via parametersReported(), not as a
    // return value, same pattern as the rest of this class (everything is
    // signal-driven since the transport itself is async).
    void requestParameters();

    // N/L/H/F setters (12-12-2026, for the FLL-settings UI page): the
    // manual explicitly calls these out as needing empirical per-GPS/VCXO
    // bench tuning (section 4.4.4, see also the class-level comment) -- so
    // unlike kAcquisitionMode/kAcquisitionCycle these are never touched
    // automatically, only in direct response to an explicit user action.
    // Deliberately NOT exposing setters for O (10MHz output mode) or X
    // (VCXO slope sign): getting either of those wrong risks disabling the
    // output entirely or inverting the control-loop direction, which is a
    // different risk category than the other four. Each formats the
    // correct 2-hex-digit VE2ZAZ command and sends it -- the updated value
    // is only reflected in the next requestParameters() response, these
    // setters don't update FllParameters themselves (the device doesn't
    // ACK/echo).
    void setNegateThreshold(quint8 value);     // Nxx
    void setLockLimitThreshold(quint8 value);  // Lxx
    void setHoldoverThreshold(quint8 value);   // Hxx
    // Wxx (added later, same rules as above): holdover wait -- the number of
    // 16s samples spent in Holdover before the FLL gives up and goes to
    // Unlocked (manual section 5.2.5).
    void setHoldoverWait(quint8 value);        // Wxx
    void setFineCoarseThreshold(quint8 value); // Fxx

signals:
    void statusUpdated(const FllStatus &status);
    void parametersReported(const FllParameters &params);
    void lockAcquired();   // fires exactly once: the FIRST confirmed lock
    void lockLost();       // fires if a previously confirmed lock drops

    // Diagnostic: fires for EVERY full line that comes in, before parsing —
    // so also for menu/version text and the parameter string (section
    // 5.2). Added after a debug session where there was no visible
    // distinction between "nothing is coming in" (wiring/baud rate) and
    // "something is coming in but it doesn't parse" (wrong format) — with
    // this signal that's immediately visible in the CLI/logs.
    void rawLineReceived(const QByteArray &line);

    // Fires when a line can NOT be parsed as the 10-field status string
    // (wrong number of fields, or a field that isn't a valid hex value).
    void parseError(const QByteArray &line, const QString &reason);

private slots:
    void pollGpioRx();

private:
    void beginAcquisitionPhase();
    void switchToSteadyStatePhase();
    void handleLine(const QByteArray &line);
    static bool parseStatus(const QByteArray &line, FllStatus &out, QString &errorOut);
    static bool parseParameters(const QByteArray &line, FllParameters &out, QString &errorOut);

    // Shared by the four public setXxxThreshold() methods above: formats
    // "<letter><2 hex digits>" and sends it, after guarding against 0x00
    // (manual section 6: "hex value 0x00 is never allowed as a parameter")
    // here at the protocol-authoritative layer rather than trusting every
    // caller -- e.g. a QML stepper that allows decrementing down to 0.
    void sendParameterCommand(QChar letter, quint8 value);

    void processIncomingBytes(const QByteArray &bytes);
    void sendGpioBytes(const QByteArray &bytes);

    QByteArray m_rxBuffer;

    // --- GPIO bit-bang transport ------------------------------------------
    int    m_txGpio = -1;
    int    m_rxGpio = -1;
    bool   m_pigpioReady = false;
    QTimer m_gpioPollTimer;

    Phase m_phase = Phase::Acquisition;
    int   m_consecutiveLocked = 0;
    bool  m_haveAcquiredLock = false;
    bool  m_haveSeenFirstStatus = false; // determines whether open() starts the acquisition phase

    // --- Settings that determine acquisition speed -----------------------------
    // S = averaging cycle size (number of 16s samples per DAC update).
    // M = averaging mode (01=Voting, 02=Summing).
    static constexpr const char *kAcquisitionMode  = "M02";   // Summing: faster lock with small S (4.4.3.1)
    static constexpr const char *kAcquisitionCycle = "S000A"; // 10 samples = 160s/cycle (the manual's own recommendation, 4.4.5)
    static constexpr const char *kSteadyStateMode  = "M01";   // Voting: best accuracy with large S (4.4.3.2)
    static constexpr const char *kSteadyStateCycle = "S0200"; // 512 samples (the manual's own example value, 4.4.5)
    static constexpr int kLockConfirmCycles = 5;               // only trust it after 5 consecutive "L" cycles (~80s in the acquisition phase)
};
