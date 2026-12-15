#pragma once
//
// Tsic506Driver.h — driver for the IST AG TSic 506F digital temperature
// sensor (TO92, pin1=GND pin2=Signal pin3=VDD), read via the sensor's own
// single-wire ZACwire(R) protocol on a single Pi GPIO pin. Added alongside
// (not instead of) the MCP3426 ADC — that one is still planned for the
// LPRO-101's lamp/xtal voltage as soon as the PCB is ready.
//
// Motivation/goal (Wilfred, 16-08-2026): measure temperature near the Rb
// physics package, to be able to correlate possible Δf/f drift with
// ambient temperature.
//
// GPIO assignment (Wilfred, 16-08-2026): **BCM GPIO 17** for the TSic 506F's
// ZACwire signal. The MCP3426 ADC goes on the standard I2C1 bus (BCM GPIO
// 2 = SDA, BCM GPIO 3 = SCL, `/dev/i2c-1`) — that's the normal, fixed I2C
// pin pair on the Pi header and needs no separate assignment in this code.
// Exact placement of the sensor relative to the Rb source, and whether a
// pull-up is needed on the signal wire, are NOT yet confirmed/empirically
// determined — see the driver-wide caveat further down in this file.
//
// ZACwire is NOT I2C/SPI but IST AG's own, self-clocking single-wire
// protocol. Layout below checked against the official IST AG ZACwire app
// note plus several independent open-source implementations (notably
// grillbaer/python-tsic, a Raspberry Pi + pigpio reference implementation
// for exactly this sensor family):
//
//  One complete measurement = 2 packets, each: start bit + 8 data bits +
//  1 (even) parity bit, MSB first. Between packets (and after the second,
//  until the next measurement) the line stays high for 1 bit window
//  ("stop"). For 11-bit sensors like the TSic 506:
//    packet 1 = the 3 highest bits of the 11-bit raw value (padded with
//               leading zeros to a full byte)
//    packet 2 = the 8 lowest bits
//    raw (0..2047) = packet1_byte * 256 + packet2_byte
//
//  Bit encoding (self-clocking, no fixed baud-rate assumption needed): the
//  LOW phase of the START bit is the reference ("Tstrobe") for the rest of
//  THAT byte — every following data/parity bit also has a low phase
//  followed by a high phase, and the DURATION of that low phase relative
//  to Tstrobe determines the bit value: shorter than Tstrobe = 1, longer
//  than Tstrobe = 0. Nominal bit rate ~8kHz (~125µs bit window) — which is
//  why this can NOT be reliably decoded with plain sysfs/libgpiod polling;
//  this uses pigpio (DMA-based edge timestamping, µs resolution) instead
//  of a QTimer polling loop like Mcp3426Adc.
//
//  Temperature conversion, SPECIFIC to the TSic 506F (11-bit, range
//  -10°C..+60°C — confirmed to be a DIFFERENT formula than other TSic
//  variants such as the 306/716 with their own range/resolution):
//    T[°C] = (raw / 2047.0) * 70.0 - 10.0
//
//  Other datasheet specs (IST AG): accuracy ±0.1K across +5..+45°C,
//  ±0.2K over the full range; resolution 0.034K; sample rate 10Hz;
//  supply 3.0-5.5V, typ. 30µA @ 3.3V/25°C.
//
// Bit decoding: duration measurement of the full low phase (falling edge
// to rising edge) against a Tstrobe threshold — see handleEdge()/
// handleLowPulse() in the .cpp. On 18-08-2026, briefly tried replacing
// this with a "wait Tstrobe µs after the falling edge, then sample the pin
// level" approach (by analogy with a working BASCOM/ATmega reference
// Wilfred brought up) — that turned out to be NOT compatible with how
// pigpio's `gpioSetAlertFuncEx()` delivers callbacks (in batches, with up
// to ~1ms latency relative to the physical edge), and actually produced
// MORE corrupt frames on real hardware. Reverted; see the detailed
// explanation in the .cpp at handleEdge(). The duration measurement below
// only uses pigpio's `tick` values (accurate DMA sample timestamps,
// insensitive to delivery latency), and is therefore compatible with
// `gpioSetAlertFuncEx()`.
//
// **Threshold empirically confirmed (18-08-2026)** via the `byteDecoded()`
// diagnostic signal (see below) on real hardware: with Tstrobe≈64µs, data-
// bit low-phase durations cluster very tightly around ~32µs ("1") and
// ~96µs ("0") — that's **0.5×Tstrobe and 1.5×Tstrobe**, NOT 1× and 2× as
// originally assumed. The old threshold (1.5×Tstrobe = 96) sat right on
// top of the "0" cluster instead of safely between the two — a few µs of
// normal measurement jitter (95 instead of 96, well within the observed
// spread) could then push a "0" bit right over the threshold into "1",
// which exactly explains the intermittent parity/framing errors. **Fixed:**
// `kBitThresholdFactor` from 1.5 to **1.0×Tstrobe** — exactly the midpoint
// between the two clusters (32 and 96), giving ~30µs margin on either side
// instead of almost none. Consistent with the BASCOM reference: it waits
// exactly Tstrobe µs and then samples — for a "1" bit (~32µs) the line is
// long back high by then, for a "0" bit (~96µs) it's still low; that IS
// literally a 1×Tstrobe threshold.
//
// Still OPEN, not yet empirically verified:
//  - The polarity of the parity bit (even parity: assumed that the total
//    number of 1 bits including the parity bit must be even) — the
//    threshold fix above already resolved most parity errors, so this now
//    also seems implicitly confirmed, but hasn't been explicitly tested
//    against an edge case.
//  - Whether an external pull-up resistor is needed on the signal pin —
//    an earlier test showed no noticeable effect; now appears to likely
//    not have been needed, the threshold was the real cause. Can stay in
//    place regardless (doesn't hurt).
//
// Requires libpigpio (not the pigpiod daemon — this driver links directly
// against the library and talks to /dev/gpiomem itself, so gpioInitialise()
// runs in-process). That requires root privileges, which is already the
// case because gpsdo_app runs as a systemd service with User=root (see
// systemd/gpsdo-monitor.service) — so no extra permission hassle. Make
// sure the pigpiod daemon (if it's ever installed separately) is NOT
// running at the same time: it claims the same GPIO hardware exclusively.
//
// pigpio init/terminate has, since 18-08-2026, gone through the shared
// `PigpioGuard` (ref-counted) instead of calling gpioInitialise()/
// gpioTerminate() directly here — needed since `BiteLockDriver` joined as
// a second pigpio user in the same process, see PigpioGuard.h.
//
// Sources: IST AG ZACwire interface app note (protocol framing, bit
// encoding, timing), IST AG TSic 506 datasheet (conversion formula, range,
// accuracy, pinout, supply), and the open-source reference implementation
// github.com/grillbaer/python-tsic (Raspberry Pi + pigpio, same sensor
// family) plus additional independent implementations to cross-check the
// bit-encoding rule.

#include <QObject>
#include <QThread>
#include <QVector>

class Tsic506Driver : public QObject {
    Q_OBJECT
public:
    explicit Tsic506Driver(QObject *parent = nullptr);
    ~Tsic506Driver() override;

    // gpioPin = BCM GPIO number (not the physical pin-header position) that
    // the TSic 506F's Signal pin (pin 2) is connected to. Wilfred's chosen
    // pin: **17** (see doc comment at the top of this file) — no hardcoded
    // default in this class itself, stays an explicit parameter just like
    // Mcp3426Adc::start()'s device/address arguments; see
    // gpsdo_test_cli --tsic <gpio> (default 17) for standalone hardware
    // verification before this is hooked into the UI.
    //
    // Starts its own background thread + registers a pigpio edge callback
    // on gpioPin via gpioSetAlertFuncEx() (DMA-based sampling, µs
    // timestamps, NOT a sysfs GPIO interrupt — see the bugfix explanation
    // in the .cpp for why gpioSetISRFuncEx() is deliberately not used.
    // This is NOT a polling loop like Mcp3426Adc, because ZACwire's ~125µs
    // bit window is too fast for a QTimer polling approach on a non-
    // real-time OS). Also sets pigpio's DMA sample interval to 1µs instead
    // of the default 5µs (see .cpp) — an attempt to reduce measurement
    // noise on the short (tens of µs) low-phase durations; not yet
    // empirically confirmed whether this actually helps.
    void start(int gpioPin);
    void stop();

    // pause()/resume() (03-09-2026): switches ONLY the pigpio edge callback
    // off/on, without releasing the PigpioGuard reference (that remains
    // reserved for start()/stop()) — intended for GpsdoModel's
    // opportunistic sample scheduler: the TSic doesn't need to be read
    // continuously at 10Hz, and ZACwire decoding turns out to be more
    // reliable outside of the FLL/GPS serial-RX bursts (see the project
    // brief for the analysis: 631 parity errors/378 out-of-range in 75s
    // with --fll+--gps active, versus 0 errors in 75s with only
    // --tsic+--bite). By normally staying paused and only briefly
    // listening outside those bursts, the chance of overlapping with a
    // burst is minimized instead of trying to solve it at the scheduling
    // level. resetFrameState() is called on both so a frame interrupted
    // halfway never stays stuck across a pause.
    void pause();
    void resume();

signals:
    // celsius = converted temperature via the TSic-506F-specific formula
    // (see top of this file). rawValue = raw 11-bit value (0..2047) before
    // conversion, handy for debugging.
    //
    // Note: this signal is emitted from the pigpio callback thread (not
    // from m_thread) — that's always safe with Qt's signal/slot mechanism
    // as long as the receiving side has a running event loop (an auto
    // connection then automatically becomes a queued connection).
    void temperatureRead(double celsius, quint16 rawValue);

    // Fires on: a parity error in a received byte, an invalid (>2047) raw
    // value, a pigpio initialization error, or — via pigpio's own watchdog
    // timeout — prolonged silence on the pin (sensor not connected/no
    // power/wrong GPIO).
    void errorOccurred(const QString &message);

    // Diagnostic signal (18-08-2026), added to be able to investigate the
    // remaining error rate without a logic analyzer: fires for EVERY
    // attempt to decode a byte (both successful and failed), with the
    // measured Tstrobe reference (µs) and the raw low-phase duration (µs)
    // of each of the 9 bits in that byte (8 data + 1 parity, in receive
    // order). This makes it immediately visible whether the "0" cluster is
    // really around 2×Tstrobe, how much jitter is on it, and whether the
    // 1.5×Tstrobe threshold (kBitThresholdFactor) was well chosen — instead
    // of blindly tweaking parameters.
    void byteDecoded(quint32 strobeUs, QVector<quint32> bitDurationsUs,
                      quint8 byteValue, bool parityOk);

private:
    static void isrTrampoline(int gpio, int level, quint32 tick, void *userData);
    void handleEdge(int level, quint32 tick);
    void handleLowPulse(quint32 lowDurationUs);
    void onByteComplete(quint8 byteValue, bool parityOk);
    void resetFrameState();

    QThread m_thread;
    int m_gpioPin = -1;
    bool m_pigpioReady = false;

    // --- Bit-level state (only modified from the pigpio callback thread —
    //     see handleEdge/handleLowPulse; deliberately NO mutex needed
    //     because pigpio callbacks for the same GPIO are never called
    //     overlapping). -------------------------------------------------
    enum class BitState { Idle, ReceivingByte };
    BitState m_bitState = BitState::Idle;
    quint32 m_lowPhaseStartTick = 0;
    quint32 m_strobeUs = 0;
    int m_bitsReceived = 0;      // 0..8: number of data/parity bits after the start bit
    QVector<quint32> m_bitDurations; // diagnostic: raw low-phase duration (µs) per bit, see byteDecoded()
    quint8 m_byteValue = 0;
    quint8 m_parityAccum = 0;    // running XOR of the 8 data bits

    // --- Packet-level state (2 bytes per complete measurement) ----------
    int m_packetIndex = 0;       // 0 = waiting for high-bits packet, 1 = waiting for low-bits packet
    quint8 m_highByte = 0;
    quint32 m_packet1StrobeUs = 0; // Tstrobe of packet 1, used to find packet 2's start bit

    // Decision boundary relative to Tstrobe to classify a low phase as
    // "short" (=1)/"long" (=0). Empirically confirmed (18-08-2026, see doc
    // comment above): the two clusters sit at 0.5×Tstrobe and 1.5×Tstrobe,
    // so 1.0×Tstrobe is exactly the midpoint — maximum margin (~30µs) on
    // either side. (Was originally 1.5, which sat right on top of the "0"
    // cluster instead of between them — see the bugfix explanation above.)
    static constexpr double kBitThresholdFactor = 1.0;
    // A low phase longer than this is the pause between two measurements
    // (seen 15-12-2026 on the new PCB: ~97ms low between frames), not a bit.
    static constexpr quint32 kFrameGapUs = 1000;
    // Packet 2's start bit must be within this fraction of packet 1's Tstrobe;
    // other low pulses between the packets (seen: ~133us) are skipped.
    static constexpr double kStartBitTolerance = 0.3;

    // pigpio watchdog: if there's no edge at all on the pin for this long,
    // pigpio calls the callback with level=2 ("timeout") — used to reset
    // stuck/half-interrupted frames and (after the first time) report an
    // errorOccurred that nothing is coming in.
    static constexpr unsigned kWatchdogTimeoutMs = 500; // well above 100ms (10Hz sample interval)
};
