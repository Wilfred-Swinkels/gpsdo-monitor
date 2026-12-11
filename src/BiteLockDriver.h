#pragma once
//
// BiteLockDriver.h — driver for the BITE lock-detect signal of the
// Efratom LPRO-101 (J1 pin 6), decided 17-08-2026 (see the project brief
// section "Lock detect — BITE signal LPRO-101 on GPIO27"). Much simpler
// than Tsic506Driver: this is a slow/static digital signal (no ~125µs
// ZACwire bit timing), so just a pigpio level read + edge callback — no
// bit decoding, no Tstrobe reference measurement needed.
//
// GPIO assignment (decided 17-08-2026): **BCM GPIO 27** (physical header
// pin 13), via a resistive level divider (R1=3.0kΩ/R2=5.6kΩ, see "Voltage
// dividers — sizing" in the project brief) — the BITE signal itself goes
// up to 4.2–4.8V (HIGH), far above what the Pi GPIOs tolerate (absolute
// max ≈ 3.8V), hence the divider ahead of GPIO27.
//
// Signal meaning (LPRO-101 J1 pin 6, "BITE OUTPUT"): LOW (<50mV, so also
// low after the divider) = LOCKED, HIGH (4.2–4.8V before the divider,
// ~3.1–3.3V after) = warm-up/UNLOCKED. UI text confirmed by Wilfred
// (17-08-2026): LOW -> **"Atomic lock"**, HIGH -> **"Warm-up"** — that
// translation happens in GpsdoModel::biteLockText(), not here; this driver
// only returns the raw boolean.
//
// Uses the same pigpio DMA-based edge callback as Tsic506Driver
// (gpioSetAlertFuncEx(), NOT gpioSetISRFuncEx() — the latter internally
// uses the sysfs GPIO mechanism that's broken on this Pi/kernel, see
// Tsic506Driver.h/the project brief for the full bugfix history), purely
// for consistency/reuse of the same, already-verified GPIO approach — not
// because this signal needs pigpio's DMA precision (a simple libgpiod
// polling approach would work fine too for this slow signal, see the
// project brief). pigpio's own init/terminate goes through the shared
// `PigpioGuard` (ref-counted, process-global) — see PigpioGuard.h —
// because Tsic506Driver in the same process also uses pigpio and
// gpioInitialise()/gpioTerminate() can't be called per-driver without
// disturbing the other.
//
// **Not yet empirically tested against real hardware** — the same caveat
// Tsic506Driver originally had: built from the datasheet/decision spec
// above, still to be verified once the BITE signal is physically wired to
// GPIO27. Use `gpsdo_test_cli --bite 27` for standalone verification
// before this is fully trusted in the UI (same order as was followed for
// the TSic 506F at the time).

#include <QObject>
#include <QThread>

class BiteLockDriver : public QObject {
    Q_OBJECT
public:
    explicit BiteLockDriver(QObject *parent = nullptr);
    ~BiteLockDriver() override;

    // gpioPin = BCM GPIO number. Wilfred's chosen pin: **27** (see doc
    // comment at the top) — no hardcoded default in this class itself,
    // same pattern as Tsic506Driver::start(gpioPin).
    void start(int gpioPin);
    void stop();

signals:
    // locked = true on LOW (locked), false on HIGH (unlocked/warming up).
    // Fires both on every physical level change and (once, right after
    // start()) with the CURRENT level — so the UI doesn't have to wait for
    // the first edge if the signal has already been constant for a while
    // (e.g. the Rb source was already locked before gpsdo_app started).
    //
    // Note: this signal is emitted from the pigpio callback thread (not
    // from m_thread) — always safe with Qt's signal/slot mechanism as long
    // as the receiving side has a running event loop (an auto connection
    // then automatically becomes a queued connection), same precedent as
    // Tsic506Driver::temperatureRead().
    void lockChanged(bool locked);

    // Fires on a pigpio initialization error. DELIBERATELY NO pigpio
    // watchdog here (unlike Tsic506Driver's 500ms watchdog) — pigpio's
    // gpioSetWatchdog() only allows up to 60000ms (60s) anyway, far too
    // short to meaningfully distinguish between "signal has been stable
    // LOCKED for hours" (normal, desired behavior — the Rb source can
    // stay locked for days at a stretch) and an actual fault. A
    // permanently constant level is therefore NOT an error condition here,
    // unlike for the 10Hz ZACwire sensor.
    void errorOccurred(const QString &message);

private:
    static void isrTrampoline(int gpio, int level, quint32 tick, void *userData);
    void handleEdge(int level);

    QThread m_thread;
    int m_gpioPin = -1;
    bool m_pigpioReady = false;
};
