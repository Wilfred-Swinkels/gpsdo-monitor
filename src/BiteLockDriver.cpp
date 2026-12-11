// BiteLockDriver.cpp
//
// See BiteLockDriver.h for the full explanation. Just like Tsic506Driver,
// has its own QThread (so the QObject doesn't have to live on the
// calling/UI thread — the pigpio callback itself runs on its own thread
// regardless, independent of m_thread).

#include "BiteLockDriver.h"
#include "PigpioGuard.h"

#include <QDebug>

#include <pigpio.h>

BiteLockDriver::BiteLockDriver(QObject *parent) : QObject(parent) {
    moveToThread(&m_thread);
    m_thread.start();
}

BiteLockDriver::~BiteLockDriver() {
    stop();
}

void BiteLockDriver::start(int gpioPin) {
    m_gpioPin = gpioPin;

    // Shared, ref-counted pigpio init — see PigpioGuard.h. Safe alongside
    // Tsic506Driver, which also uses pigpio in the same process.
    if (!PigpioGuard::acquire()) {
        emit errorOccurred(QStringLiteral(
            "pigpio initialization failed — is this process running as root, and is "
            "the pigpiod daemon (if installed) disabled?"));
        return;
    }
    m_pigpioReady = true;

    gpioSetMode(m_gpioPin, PI_INPUT);

    // Same DMA-based edge callback as Tsic506Driver (NOT gpioSetISRFuncEx()
    // — that uses the sysfs GPIO mechanism that's broken on this Pi/kernel,
    // see Tsic506Driver.h/the project brief) — here purely for level-change
    // detection, no bit timing needed.
    if (gpioSetAlertFuncEx(m_gpioPin, &BiteLockDriver::isrTrampoline, this) < 0) {
        emit errorOccurred(QStringLiteral("could not register edge callback on GPIO %1")
                                .arg(m_gpioPin));
        return;
    }

    // Immediately emit the CURRENT level (see the doc comment at
    // lockChanged() in the .h) — without this the UI would only show
    // something after the FIRST physical edge, while the signal may well
    // already have been constant for a while by the time gpsdo_app starts
    // (e.g. the Rb source was already locked before the app started).
    const int initialLevel = gpioRead(m_gpioPin);
    if (initialLevel == PI_BAD_GPIO) {
        emit errorOccurred(QStringLiteral("could not read initial level on GPIO %1")
                                .arg(m_gpioPin));
        return;
    }
    handleEdge(initialLevel);
}

void BiteLockDriver::stop() {
    if (m_pigpioReady) {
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
// — userData is the BiteLockDriver instance (passed in start()).
void BiteLockDriver::isrTrampoline(int gpio, int level, quint32 tick, void *userData) {
    Q_UNUSED(gpio);
    Q_UNUSED(tick); // no bit timing needed for this slow, static signal
    auto *self = static_cast<BiteLockDriver *>(userData);
    if (self)
        self->handleEdge(level);
}

void BiteLockDriver::handleEdge(int level) {
    // level 0 = LOW = locked, level 1 = HIGH = unlocked/warming up (see
    // BiteLockDriver.h for the signal meaning) — PI_TIMEOUT (2) can't
    // occur here because no gpioSetWatchdog() is deliberately registered,
    // but exclude it defensively anyway instead of assuming level is
    // always 0/1.
    if (level != 0 && level != 1)
        return;
    emit lockChanged(level == 0);
}
