#pragma once
//
// PigpioGuard.h — process-wide, ref-counted management of pigpio's
// gpioInitialise()/gpioTerminate(), added (18-08-2026) when a SECOND
// pigpio user (BiteLockDriver, alongside the already-existing
// Tsic506Driver) joined the same process (gpsdo_app).
//
// WHY this is needed: gpioInitialise()/gpioTerminate() are PROCESS-wide,
// not per-instance/per-driver — if every driver keeps calling its own
// uncoordinated gpioInitialise()-in-start()/gpioTerminate()-in-stop() pair
// (as Tsic506Driver did until now), then whichever driver stops FIRST
// (e.g. during a test/restart) shuts down the DMA/GPIO subsystems for ALL
// other pigpio users in the same process with its own gpioTerminate(),
// even if those are still just running — that would e.g. silently stop
// the TSic 506F temperature reading the moment the BITE driver stops for
// whatever reason. This small class counts active users and initializes/
// terminates pigpio exactly once, regardless of how many drivers use it or
// in which order they start/stop.
//
// Added benefit: `gpioCfgClock()` (the 1µs DMA sample interval, see
// Tsic506Driver) must happen BEFORE the FIRST gpioInitialise() call in the
// process — after that first call, a later gpioCfgClock() silently has no
// effect anymore. With the old, uncoordinated approach the order in which
// drivers start could silently let this fail (if BiteLockDriver happened
// to call gpioInitialise() first, before Tsic506Driver could set its
// gpioCfgClock(1,1,0)). Now that gpioCfgClock() call happens here, once,
// before the actual gpioInitialise() — regardless of which driver happens
// to call acquire() first.
//
// Thread safety: acquire()/release() are deliberately protected by a
// mutex, even though all current drivers so far call this from their own
// QThread::start() path (so in practice sequentially from main()) — a
// mutex here is cheap and prevents a subtle race condition should that
// ever change.

#include <QMutex>

class PigpioGuard {
public:
    // Increments the user count. Returns true as soon as pigpio is ready
    // for use (was already initialized by another user, or just succeeded
    // now); false if the very first gpioInitialise() itself failed (e.g.
    // no root privileges) — in that case the count stays at 0, so the
    // caller doesn't need to call release() after a false return.
    static bool acquire();

    // Decrements the user count; calls gpioTerminate() once the count
    // reaches 0. Only call after a successful (true) acquire().
    static void release();

private:
    static QMutex s_mutex;
    static int s_refCount;
};
