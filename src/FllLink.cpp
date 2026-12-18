// FllLink.cpp
//
// Source references (VE2ZAZ GPS_Std_UserMan_v1.1.pdf):
//  - Section 4.3 "Power up": after power-up the firmware loads the last
//    saved parameters from EEPROM and ALWAYS starts in Unlocked, after
//    which it automatically starts collecting samples. So no "start
//    command" is needed — we only intervene on the S/M parameters to speed
//    up that startup.
//  - Section 4.4.3.1 (Sample Summing): "This mode is more effective when the
//    frequency averaging cycle size 'S' is smaller ... This mode is helpful in
//    acquiring a lock at a faster pace."
//  - Section 4.4.3.2 (Sample Voting): "... is more effective when the frequency
//    averaging cycle size 'S' is large ... Tests have also shown that this mode
//    yields the best accuracy. The Sample Voting mode should be used in
//    conjunction with long frequency averaging cycles."
//  - Section 4.4.5 ("S" FLL Parameter Setting): "During initial setup, the user
//    may want to reduce the Average Sample Size 'S' parameter to accelerate
//    frequency acquisition. A value of 0x000A (10 samples) is suggested. Once
//    the system is in Locked state and stabilized, the user may increase S to
//    a larger value ... a cycle size 'S' of 0x0200 (512 samples) yielded the
//    expected accuracy with the Garmin GPS-35 receiver. This was accomplished
//    in Sample Voting mode."
//  - Section 4.4.4 ("N","L","H","F" parameters): explicitly "different values may
//    yield better FLL stability depending on the GPS receiving unit or the
//    VCXO used. The user will want to experiment with these" — which is why
//    this code deliberately leaves N/L/H/F alone.
//  - Section 6 (Serial Port User Commands): 4800 baud 8N1 no flow control,
//    commands in uppercase, terminated with <CR><LF>, hex value 0x00 is
//    never allowed as a parameter.
//
// What this code does NOT do (and why):
//  - No automatic WWV/CHU zero-beat pre-tuning (manual 4.4.2). That's a
//    physical, one-time bench procedure with an HF receiver — not firmware.
//    Also, the LPRO-101 here presumably already feeds in a very stable
//    ~1-2e-10 reference, so the initial DAC error is most likely already
//    small; this is the biggest "extra" lever if acquisition turns out to
//    be slow in practice, not something to automate now.
//  - No guesswork on N/L/H/F: those stay at the firmware default until
//    they've been tuned empirically with the real GPS/VCXO combination.

#include "FllLink.h"
#include "PigpioGuard.h"
#include <QDebug>

#include <pigpio.h>
#include <unistd.h>

FllLink::FllLink(QObject *parent) : QObject(parent) {
    connect(&m_gpioPollTimer, &QTimer::timeout, this, &FllLink::pollGpioRx);
}

bool FllLink::open(int txGpio, int rxGpio) {
    m_txGpio = txGpio;
    m_rxGpio = rxGpio;

    // Shared, ref-counted pigpio init — see PigpioGuard.h. Safe alongside
    // Tsic506Driver/BiteLockDriver, which also use pigpio in the same
    // process.
    if (!PigpioGuard::acquire()) {
        qWarning() << "FllLink: pigpio initialization failed -- is this process running as root, and is "
                       "the pigpiod daemon (if installed) disabled?";
        return false;
    }
    m_pigpioReady = true;

    // Without this the TX pin stays electrically input/high-Z and a
    // signal NEVER comes out, even though pigpio otherwise reports no
    // error -- found empirically with gpsdo_fll_gpio_test (see
    // PROJECT_NOTES.md), gpioWaveAddSerial/gpioWaveTxSend don't set the
    // GPIO mode themselves.
    gpioSetMode(static_cast<unsigned>(m_txGpio), PI_OUTPUT);

    if (gpioSerialReadOpen(static_cast<unsigned>(m_rxGpio), 4800, 8) < 0) {
        qWarning() << "FllLink: could not open bit-bang serial read on GPIO" << m_rxGpio;
        PigpioGuard::release();
        m_pigpioReady = false;
        return false;
    }

    // Deliberately DO NOT send any commands before we know what state the
    // device is already in (see section 4.3: it starts up on its own,
    // there is no "power-on" command). If we blindly started the
    // acquisition phase here, we'd needlessly disturb a device that's
    // already locked and stabilized back into the fast/less-accurate
    // M02/S000A mode -- that would then cost ~13 minutes (5 cycles ×
    // 160s) to switch back to steady state. See handleLine(): the first
    // received status line determines whether we start the acquisition
    // phase or assume steady state immediately.
    m_haveSeenFirstStatus = false;

    // 200ms is plenty fast relative to the FLL's ~16s status-line cadence
    // -- no reason to poll more often than this.
    m_gpioPollTimer.start(200);
    return true;
}

void FllLink::close() {
    m_gpioPollTimer.stop();
    gpioSerialReadClose(static_cast<unsigned>(m_rxGpio));
    if (m_pigpioReady) {
        PigpioGuard::release();
        m_pigpioReady = false;
    }
}

void FllLink::sendCommand(const QString &cmd) {
    // Manual section 6: uppercase, terminated with <CR><LF>.
    sendGpioBytes((cmd + QStringLiteral("\r\n")).toLatin1());
}

void FllLink::requestParameters() {
    sendCommand(QStringLiteral("P"));
}

void FllLink::sendParameterCommand(QChar letter, quint8 value) {
    if (value == 0) {
        qWarning() << "FllLink: refusing to send" << letter << "00 -- 0x00 is never a valid "
                      "VE2ZAZ parameter value (manual section 6)";
        return;
    }
    sendCommand(QStringLiteral("%1%2").arg(letter).arg(value, 2, 16, QLatin1Char('0')).toUpper());
}

void FllLink::setNegateThreshold(quint8 value) { sendParameterCommand(QLatin1Char('N'), value); }
void FllLink::setLockLimitThreshold(quint8 value) { sendParameterCommand(QLatin1Char('L'), value); }
void FllLink::setHoldoverThreshold(quint8 value) { sendParameterCommand(QLatin1Char('H'), value); }
void FllLink::setHoldoverWait(quint8 value) { sendParameterCommand(QLatin1Char('W'), value); }
void FllLink::setFineCoarseThreshold(quint8 value) { sendParameterCommand(QLatin1Char('F'), value); }

void FllLink::sendGpioBytes(const QByteArray &bytes) {
    if (!m_pigpioReady || bytes.isEmpty())
        return;

    gpioWaveClear();
    const int added = gpioWaveAddSerial(
        static_cast<unsigned>(m_txGpio), 4800, 8, 2, 0,
        static_cast<unsigned>(bytes.size()), const_cast<char *>(bytes.constData()));
    if (added < 0) {
        qWarning() << "FllLink: gpioWaveAddSerial failed" << added;
        return;
    }
    const int waveId = gpioWaveCreate();
    if (waveId < 0) {
        qWarning() << "FllLink: gpioWaveCreate failed" << waveId;
        return;
    }
    // FLL commands are short (a few characters) and only sent during phase
    // transitions, so this short blocking wait (a few ms at 4800 baud) on
    // the calling (GUI) thread is not a problem -- same pattern as
    // gpsdo_fll_gpio_test.
    gpioWaveTxSend(static_cast<unsigned>(waveId), PI_WAVE_MODE_ONE_SHOT);
    while (gpioWaveTxBusy())
        usleep(1000);
    gpioWaveDelete(static_cast<unsigned>(waveId));
}

void FllLink::pollGpioRx() {
    char buf[256];
    const int n = gpioSerialRead(static_cast<unsigned>(m_rxGpio), buf, sizeof(buf));
    if (n > 0)
        processIncomingBytes(QByteArray(buf, n));
    else if (n < 0)
        qWarning() << "FllLink: gpioSerialRead error" << n;
}

void FllLink::beginAcquisitionPhase() {
    m_phase = Phase::Acquisition;
    m_consecutiveLocked = 0;

    // Make sure the FLL control loop is active (in case a previous session
    // left it in Disabled state, e.g. after manual tuning -- 4.4.2 step 10).
    sendCommand(QStringLiteral("E"));
    // Start with a clean alarm latch so the status string doesn't
    // immediately show a stale, no-longer-relevant alarm flag.
    sendCommand(QStringLiteral("A"));

    // The actual speed optimization: small averaging cycle + Summing.
    sendCommand(QString::fromLatin1(kAcquisitionMode));
    sendCommand(QString::fromLatin1(kAcquisitionCycle));
}

void FllLink::switchToSteadyStatePhase() {
    if (m_phase == Phase::SteadyState)
        return;
    m_phase = Phase::SteadyState;

    // Lock confirmed: now switch to the configuration the manual itself
    // designates as best-accuracy-for-the-long-term.
    sendCommand(QString::fromLatin1(kSteadyStateMode));
    sendCommand(QString::fromLatin1(kSteadyStateCycle));
}

void FllLink::processIncomingBytes(const QByteArray &bytes) {
    m_rxBuffer += bytes;

    int idx;
    while ((idx = m_rxBuffer.indexOf("\r\n")) != -1) {
        const QByteArray line = m_rxBuffer.left(idx);
        m_rxBuffer.remove(0, idx + 2);
        if (!line.isEmpty())
            handleLine(line);
    }
}

void FllLink::handleLine(const QByteArray &line) {
    emit rawLineReceived(line);

    FllStatus status;
    QString parseErrorReason;
    // The 10-field FLL status string (section 5.1) is what arrives on the
    // device's own ~16s cadence, so try that shape first.
    if (!parseStatus(line, status, parseErrorReason)) {
        // Not a status line -- try the 9-field parameter string instead
        // (section 5.2, only arrives in direct response to our own "P"
        // request, see requestParameters()). Menu/version text matches
        // neither shape and falls through to parseError() below, same as
        // before -- this still lets "nothing is coming in" and "something
        // is coming in but it doesn't parse" be told apart.
        FllParameters params;
        QString paramsErrorReason;
        if (parseParameters(line, params, paramsErrorReason)) {
            emit parametersReported(params);
            return;
        }
        emit parseError(line, parseErrorReason);
        return;
    }

    emit statusUpdated(status);

    if (!m_haveSeenFirstStatus) {
        m_haveSeenFirstStatus = true;
        if (status.state == QLatin1Char('L')) {
            // Already locked when connecting: don't needlessly disturb it
            // with the acquisition phase. Treat it as confirmed
            // immediately and go to the accurate steady-state
            // configuration (M01/S0200) -- we don't know for sure which
            // M/S the device is currently using (could still be from the
            // previous session), so set it explicitly instead of assuming
            // it's already fine.
            m_phase = Phase::Acquisition; // switchToSteadyStatePhase() expects this
            m_consecutiveLocked = kLockConfirmCycles;
            m_haveAcquiredLock = true;
            emit lockAcquired();
            switchToSteadyStatePhase();
        } else {
            // Not yet locked: this is exactly the case the fast-lock
            // strategy is meant for.
            beginAcquisitionPhase();
        }
        return;
    }

    if (status.state == QLatin1Char('L')) {
        if (++m_consecutiveLocked >= kLockConfirmCycles) {
            if (!m_haveAcquiredLock) {
                m_haveAcquiredLock = true;
                emit lockAcquired();
                switchToSteadyStatePhase();
            }
        }
    } else {
        if (m_haveAcquiredLock && m_consecutiveLocked >= kLockConfirmCycles) {
            emit lockLost();
        }
        m_consecutiveLocked = 0;
    }
}

bool FllLink::parseStatus(const QByteArray &line, FllStatus &out, QString &errorOut) {
    // Example: L | U | 01FF6 | + | F | 67FC | 0120 | FFFD | 007D | 03
    const QList<QByteArray> f = line.split('|');
    if (f.size() != 10) {
        errorOut = QStringLiteral("expected 10 '|'-separated fields, got %1").arg(f.size());
        return false;
    }

    auto trimmed = [](const QByteArray &b) { return b.trimmed(); };
    bool ok = true;

    const QByteArray stateF = trimmed(f[0]);
    if (stateF.size() != 1) { errorOut = QStringLiteral("field 1 (state) is not 1 character"); return false; }
    out.state = QChar::fromLatin1(stateF.at(0));

    const QByteArray alarmF = trimmed(f[1]);
    if (alarmF.size() != 1) { errorOut = QStringLiteral("field 2 (alarm) is not 1 character"); return false; }
    out.alarmLatch = QChar::fromLatin1(alarmF.at(0));

    out.dacValue = trimmed(f[2]).toUShort(&ok, 16);
    if (!ok) { errorOut = QStringLiteral("field 3 (dac) is not a valid hex value"); return false; }

    const QByteArray signF = trimmed(f[3]);
    if (signF.size() != 1) { errorOut = QStringLiteral("field 4 (freq.sign) is not 1 character"); return false; }
    out.freqAdjSign = QChar::fromLatin1(signF.at(0));

    const QByteArray sizeF = trimmed(f[4]);
    if (sizeF.size() != 1) { errorOut = QStringLiteral("field 5 (freq.size) is not 1 character"); return false; }
    out.freqAdjSize = QChar::fromLatin1(sizeF.at(0));

    out.freqReadout = trimmed(f[5]).toUShort(&ok, 16);
    if (!ok) { errorOut = QStringLiteral("field 6 (freq readout) is not a valid hex value"); return false; }
    out.sampleCounter = trimmed(f[6]).toUShort(&ok, 16);
    if (!ok) { errorOut = QStringLiteral("field 7 (sample counter) is not a valid hex value"); return false; }
    out.accumFreqDiff = static_cast<qint16>(trimmed(f[7]).toUShort(&ok, 16));
    if (!ok) { errorOut = QStringLiteral("field 8 (accum. diff) is not a valid hex value"); return false; }
    out.timestamp = trimmed(f[8]).toUShort(&ok, 16);
    if (!ok) { errorOut = QStringLiteral("field 9 (timestamp) is not a valid hex value"); return false; }
    out.holdoverCounter = trimmed(f[9]).toUShort(&ok, 16);
    if (!ok) { errorOut = QStringLiteral("field 10 (holdover) is not a valid hex value"); return false; }

    out.valid = true;
    return true;
}

bool FllLink::parseParameters(const QByteArray &line, FllParameters &out, QString &errorOut) {
    // Example: S 0128 | F 08 | L 04 | H 08 | W C8 | N 03 | O 02 | X 01 | M 01
    const QList<QByteArray> f = line.split('|');
    if (f.size() != 9) {
        errorOut = QStringLiteral("expected 9 '|'-separated fields, got %1").arg(f.size());
        return false;
    }

    // Field order is fixed by the manual (S/F/L/H/W/N/O/X/M) -- checked
    // here so a format change upstream fails loudly (via parseError())
    // instead of silently mis-assigning a value to the wrong parameter.
    auto parseField = [&errorOut](const QByteArray &rawField, int fieldNum, char expectedLetter,
                                   quint32 &valueOut) -> bool {
        const QByteArray field = rawField.trimmed();
        if (field.isEmpty() || field.at(0) != expectedLetter) {
            errorOut = QStringLiteral("field %1: expected to start with '%2'")
                           .arg(fieldNum).arg(QLatin1Char(expectedLetter));
            return false;
        }
        bool ok = false;
        valueOut = field.mid(1).trimmed().toUInt(&ok, 16);
        if (!ok) {
            errorOut = QStringLiteral("field %1 ('%2') is not a valid hex value")
                           .arg(fieldNum).arg(QLatin1Char(expectedLetter));
            return false;
        }
        return true;
    };

    quint32 v = 0;
    if (!parseField(f[0], 1, 'S', v)) return false;
    out.sampleSize = static_cast<quint16>(v);
    if (!parseField(f[1], 2, 'F', v)) return false;
    out.fineCoarseThreshold = static_cast<quint8>(v);
    if (!parseField(f[2], 3, 'L', v)) return false;
    out.lockLimitThreshold = static_cast<quint8>(v);
    if (!parseField(f[3], 4, 'H', v)) return false;
    out.holdoverThreshold = static_cast<quint8>(v);
    if (!parseField(f[4], 5, 'W', v)) return false;
    out.holdoverWait = static_cast<quint8>(v);
    if (!parseField(f[5], 6, 'N', v)) return false;
    out.negateThreshold = static_cast<quint8>(v);
    if (!parseField(f[6], 7, 'O', v)) return false;
    out.outputMode = static_cast<quint8>(v);
    if (!parseField(f[7], 8, 'X', v)) return false;
    out.vcxoSlopeSign = static_cast<quint8>(v);
    if (!parseField(f[8], 9, 'M', v)) return false;
    out.averagingMode = static_cast<quint8>(v);

    out.valid = true;
    return true;
}
