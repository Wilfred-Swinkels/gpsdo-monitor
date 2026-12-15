// Tsic506Driver.cpp
//
// See Tsic506Driver.h for the full protocol explanation and source references.
//
// Just like Mcp3426Adc, this class has its own QThread, but for a
// different reason: here it's not about keeping blocking I/O off the
// QML/UI thread, but because pigpio's edge-interrupt callback runs on its
// OWN (non-Qt) background thread regardless, independent of which thread
// calls start()/stop(). m_thread mainly exists so this QObject doesn't
// have to live on the calling (UI) thread, consistent with the other
// driver classes in this codebase.

#include "Tsic506Driver.h"
#include "PigpioGuard.h"

#include <QDebug>

#include <pigpio.h>

Tsic506Driver::Tsic506Driver(QObject *parent) : QObject(parent) {
    moveToThread(&m_thread);
    m_thread.start();
}

Tsic506Driver::~Tsic506Driver() {
    stop();
}

void Tsic506Driver::start(int gpioPin) {
    m_gpioPin = gpioPin;
    resetFrameState();

    // gpioInitialise()/gpioCfgClock() are PROCESS-global, not per instance
    // — since BiteLockDriver (18-08-2026) joined as a second pigpio user in
    // the same process, these two go through the shared, ref-counted
    // PigpioGuard instead of calling gpioInitialise()/gpioTerminate()
    // directly here — see PigpioGuard.h for why (an isolated
    // gpioTerminate() from one driver would otherwise silently shut down
    // the other driver too). The 1µs DMA sample-interval experiment (used
    // to be a standalone gpioCfgClock() call here, see the project brief
    // for the motivation — not yet empirically confirmed whether this
    // actually helps) now lives in PigpioGuard::acquire(), before the
    // first gpioInitialise() in the process.
    if (!PigpioGuard::acquire()) {
        emit errorOccurred(QStringLiteral(
            "pigpio initialization failed — is this process running as root, and is "
            "the pigpiod daemon (if installed) disabled?"));
        return;
    }
    m_pigpioReady = true;

    gpioSetMode(m_gpioPin, PI_INPUT);

    // Bugfix (18-08-2026), found during Wilfred's first hardware test: this
    // originally registered gpioSetISRFuncEx(). That function internally
    // uses the Linux sysfs GPIO mechanism (writes to
    // /sys/class/gpio/export to get a real kernel interrupt — see pigpio's
    // own documentation: "The underlying Linux sysfs GPIO interface is
    // used to provide the interrupt services"). On Raspberry Pi OS Bookworm
    // (kernel 6.6.x — exactly what runs on this Pi 3B+), that sysfs export
    // is broken: writing to /sys/class/gpio/export gives "Invalid argument"
    // (dmesg: "export_store: invalid GPIO N"), a known kernel issue (not
    // yet fixed by Raspberry Pi) affecting multiple GPIO libraries (pigpio,
    // wiringPi). Hence the "could not register interrupt handler" error.
    // gpioSetAlertFuncEx() is the correct alternative: pigpio's own
    // DMA-based GPIO sampling, uses no sysfs — this was also always the
    // original design intent (see the doc comments above/in the .h:
    // "DMA-based edge-timestamping"), the code just accidentally
    // implemented the sysfs ISR route instead of the DMA route.
    // gpioSetAlertFuncEx() reports both edges regardless (no EITHER_EDGE
    // parameter needed) and has the same callback signature (gpio, level,
    // tick, userdata), so isrTrampoline()/handleEdge() didn't need to
    // change. The silence watchdog (level=PI_TIMEOUT, see handleEdge())
    // was built into the same call for gpioSetISRFuncEx(), but is a
    // separate mechanism for gpioSetAlertFuncEx() — hence the standalone
    // gpioSetWatchdog() call below.
    if (gpioSetAlertFuncEx(m_gpioPin, &Tsic506Driver::isrTrampoline, this) < 0) {
        emit errorOccurred(QStringLiteral("could not register edge callback on GPIO %1")
                                .arg(m_gpioPin));
        return;
    }
    gpioSetWatchdog(m_gpioPin, kWatchdogTimeoutMs);
}

void Tsic506Driver::pause() {
    if (!m_pigpioReady)
        return;
    gpioSetWatchdog(m_gpioPin, 0);
    gpioSetAlertFuncEx(m_gpioPin, nullptr, nullptr);
    resetFrameState();
}

void Tsic506Driver::resume() {
    if (!m_pigpioReady)
        return;
    resetFrameState();
    gpioSetAlertFuncEx(m_gpioPin, &Tsic506Driver::isrTrampoline, this);
    gpioSetWatchdog(m_gpioPin, kWatchdogTimeoutMs);
}

void Tsic506Driver::stop() {
    if (m_pigpioReady) {
        gpioSetWatchdog(m_gpioPin, 0);
        gpioSetAlertFuncEx(m_gpioPin, nullptr, nullptr);
        PigpioGuard::release();
        m_pigpioReady = false;
    }
    if (m_thread.isRunning()) {
        m_thread.quit();
        m_thread.wait();
    }
}

// Static C-style trampoline, as required by pigpio's gpioSetAlertFuncEx()
// (same signature gpioSetISRFuncEx() had, so this function itself didn't
// need to change for the bugfix above) — userData is the Tsic506Driver
// instance (passed in start()).
void Tsic506Driver::isrTrampoline(int gpio, int level, quint32 tick, void *userData) {
    Q_UNUSED(gpio);
    auto *self = static_cast<Tsic506Driver *>(userData);
    if (self)
        self->handleEdge(level, tick);
}

// Runs on pigpio's own callback thread, NOT on m_thread. pigpio guarantees
// that consecutive callbacks for the same GPIO never arrive overlapping/
// concurrently, so the bit/packet state below deliberately needs no mutex
// (single-threaded access, just not from the thread you'd expect).
//
// Lesson learned (18-08-2026), reverted after a failed experiment: based
// on a working BASCOM/ATmega reference implementation (Wilfred), a "wait
// exactly Tstrobe µs after the falling edge via gpioDelay(), then sample
// the current pin level via gpioRead()" approach was briefly tried here,
// instead of the duration measurement below. That worked on the ATmega
// because `Config Int0 = Falling` there is a REAL, synchronous hardware
// interrupt — the ISR fires exactly at the moment of the edge, so "wait
// Tstrobe after arrival" really does mean "Tstrobe after the physical
// edge." `gpioSetAlertFuncEx()` does NOT guarantee that: pigpio's own
// documentation explicitly states that the callback thread is only
// triggered "nominally 1000 times per second" and delivers callbacks in
// batches — so by the time our callback arrives with level==0, the REAL
// falling edge may already be up to ~1ms in the past. `gpioDelay()` waits
// from THAT moment (now), not from the physical edge — so the subsequent
// `gpioRead()` in practice sampled a random, unsynchronized moment.
// Result: almost all frames corrupt (worse than the original bug).
// Immediately reverted to the approach below.
// The duration measurement (falling-edge tick to rising-edge tick,
// compared against 1.5×Tstrobe) does NOT have this problem: pigpio's
// `tick` value is the actual DMA sample timestamp at the moment of the
// edge itself, so a difference between two ticks stays correct regardless
// of how late the callback delivers those ticks to us. That's what makes
// duration measurement the right approach in combination with
// `gpioSetAlertFuncEx()` — the remaining error rate (see project brief) is
// therefore probably noise/pull-up related, not an architectural flaw in
// the measurement method itself.
void Tsic506Driver::handleEdge(int level, quint32 tick) {
    if (level == PI_TIMEOUT) {
        // pigpio watchdog: no edge seen for kWatchdogTimeoutMs. Reset the
        // frame (prevents a half-finished transmission from breaking the
        // next one) and let the user know nothing is coming in.
        const bool wasIdle = (m_bitState == BitState::Idle && m_packetIndex == 0);
        resetFrameState();
        if (!wasIdle) {
            emit errorOccurred(QStringLiteral(
                "no more ZACwire signal on GPIO %1 (>%2ms silent) — check the TSic 506F's "
                "wiring/power").arg(m_gpioPin).arg(kWatchdogTimeoutMs));
        }
        return;
    }

    if (level == 0) {
        // Falling edge: the low phase of this bit window starts now.
        m_lowPhaseStartTick = tick;
        return;
    }

    // level == 1 (rising edge): the low phase just ended. pigpio's tick is
    // a 32-bit microsecond counter that wraps after ~72 minutes; unsigned
    // subtraction gives the correct (small) difference across that wrap too.
    const quint32 lowDurationUs = tick - m_lowPhaseStartTick;
    handleLowPulse(lowDurationUs);
}

void Tsic506Driver::handleLowPulse(quint32 lowDurationUs) {
    // Resync on the pause between measurements: whatever came before is
    // discarded and the next low pulse is packet 1's start bit.
    if (lowDurationUs > kFrameGapUs) {
        resetFrameState();
        return;
    }

    if (m_bitState == BitState::Idle) {
        // Between packet 1 and 2: only a pulse about as long as packet 1's
        // start bit can be packet 2's start bit; skip anything else.
        if (m_packetIndex == 1) {
            const double ref = static_cast<double>(m_packet1StrobeUs);
            if (lowDurationUs < ref * (1.0 - kStartBitTolerance)
                || lowDurationUs > ref * (1.0 + kStartBitTolerance))
                return;
        }
        // This is the low phase of the START bit of a new byte — that
        // duration is by definition the Tstrobe reference for the rest of
        // this byte (self-clocking, see doc comment in the .h).
        m_strobeUs = lowDurationUs;
        m_bitState = BitState::ReceivingByte;
        m_bitsReceived = 0;
        m_byteValue = 0;
        m_parityAccum = 0;
        m_bitDurations.clear();
        return;
    }

    // Data or parity bit: shorter than (margin x) Tstrobe = 1, longer = 0.
    const bool bitIsOne = lowDurationUs < static_cast<quint32>(m_strobeUs * kBitThresholdFactor);
    m_bitDurations.append(lowDurationUs); // diagnostic, see byteDecoded()

    if (m_bitsReceived < 8) {
        m_byteValue = static_cast<quint8>((m_byteValue << 1) | (bitIsOne ? 1 : 0));
        m_parityAccum ^= (bitIsOne ? 1 : 0);
        ++m_bitsReceived;
        return;
    }

    // 9th bit = parity bit. Even parity: the parity bit should equal the
    // XOR of the 8 data bits (so the total number of 1 bits including the
    // parity bit is even). Polarity not yet hardware-validated, see doc
    // comment in the .h.
    const bool parityBit = bitIsOne;
    const bool parityOk = (parityBit == (m_parityAccum != 0));

    const quint8 completedByte = m_byteValue;
    emit byteDecoded(m_strobeUs, m_bitDurations, completedByte, parityOk);
    m_bitState = BitState::Idle;
    onByteComplete(completedByte, parityOk);
}

void Tsic506Driver::onByteComplete(quint8 byteValue, bool parityOk) {
    if (!parityOk) {
        emit errorOccurred(QStringLiteral("ZACwire parity error on GPIO %1 (packet %2)")
                                .arg(m_gpioPin)
                                .arg(m_packetIndex == 0 ? "1 (high bits)" : "2 (low bits)"));
        m_packetIndex = 0; // discard frame, start over at the next packet
        return;
    }

    if (m_packetIndex == 0) {
        m_highByte = byteValue;
        m_packet1StrobeUs = m_strobeUs;
        m_packetIndex = 1;
        return;
    }

    // Second packet complete: raw = high_byte*256 + low_byte (0..2047 for
    // an 11-bit sensor like the TSic 506).
    m_packetIndex = 0;
    const quint16 raw = (static_cast<quint16>(m_highByte) << 8) | byteValue;
    if (raw > 2047) {
        emit errorOccurred(QStringLiteral(
            "ZACwire: raw value %1 outside the valid 11-bit range (0..2047) on GPIO %2 — "
            "probably an undetected framing/parity error")
                                .arg(raw)
                                .arg(m_gpioPin));
        return;
    }

    // TSic-506F-specific conversion, see doc comment in the .h.
    const double celsius = (raw / 2047.0) * 70.0 - 10.0;
    emit temperatureRead(celsius, raw);
}

void Tsic506Driver::resetFrameState() {
    m_bitState = BitState::Idle;
    m_bitsReceived = 0;
    m_byteValue = 0;
    m_parityAccum = 0;
    m_packetIndex = 0;
    m_highByte = 0;
    m_bitDurations.clear();
}
