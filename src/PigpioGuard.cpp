// PigpioGuard.cpp
//
// See PigpioGuard.h for the why. Simple ref-counting with a mutex.

#include "PigpioGuard.h"

#include <pigpio.h>

QMutex PigpioGuard::s_mutex;
int PigpioGuard::s_refCount = 0;

bool PigpioGuard::acquire() {
    QMutexLocker locker(&s_mutex);
    if (s_refCount > 0) {
        ++s_refCount;
        return true;
    }

    // Only on the VERY FIRST acquire() in the process: reduce pigpio's
    // default 5µs DMA sample interval to 1µs (see Tsic506Driver.h for the
    // rationale — not yet empirically confirmed whether this actually
    // helps, but it can't hurt). Must happen before gpioInitialise(), and
    // has no effect afterwards. cfgPeripheral=1 (PCM) instead of 0 (PWM)
    // to avoid risking a conflict should anything else on this Pi ever use
    // the hardware PWM.
    gpioCfgClock(1, 1, 0);

    if (gpioInitialise() < 0)
        return false;

    s_refCount = 1;
    return true;
}

void PigpioGuard::release() {
    QMutexLocker locker(&s_mutex);
    if (s_refCount <= 0)
        return; // release() without a preceding successful acquire() -- ignore instead of crashing
    --s_refCount;
    if (s_refCount == 0)
        gpioTerminate();
}
