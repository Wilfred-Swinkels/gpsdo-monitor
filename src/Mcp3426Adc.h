#pragma once
//
// Mcp3426Adc.h — I2C driver for the MCP3426 16-bit ADC (Microchip), used to
// read the Efratom LPRO-101 J1 lamp voltage (pin 5) and J1 xtal/EFC voltage
// monitor (pin 9), each via an external voltage divider (the internal
// reference is only 2.048V, the LPRO signals run up to ~14V).
//
// Register layout and I2C protocol checked against two independent
// sources (Microchip's own product specifications + the established
// open-source python-MCP342x driver by Steve Marple), not just from
// memory:
//
//  Configuration byte (1 byte, written before each one-shot conversion):
//    bit7    RDY   : write 1 to start a new one-shot conversion;
//                    when read back: 0 = done, 1 = conversion still running
//    bit6-5  C1,C0 : channel select — 00 = channel 1, 01 = channel 2 (the
//                    MCP3426 only has 2 channels; 10/11 don't exist on
//                    this device, only valid on the 4-channel MCP3428)
//    bit4    O/C   : 0 = one-shot, 1 = continuous — we deliberately use
//                    one-shot, so we control the timing/polling cycle
//                    ourselves instead of having to guess whether a
//                    continuous sample is already fresh enough
//    bit3-2  S1,S0 : resolution/sample rate — 00=12-bit/240sps,
//                    01=14-bit/60sps, 10=16-bit/15sps (11=18-bit doesn't
//                    exist on the 3426/27/28 family, only on 3421/3422/3424)
//    bit1-0  G1,G0 : PGA gain — 00=1x, 01=2x, 10=4x, 11=8x. Full scale is
//                    2.048V / gain; we use 1x because the voltage divider
//                    already brings the signal down into a small fraction
//                    of that range anyway (see ChannelConfig::dividerRatio).
//
//  Read protocol: 3 bytes back (2 data bytes MSB-first + the current
//  configuration byte) for 12/14/16-bit mode. The 2 data bytes are already
//  sign-extended two's complement over the full 16 bits by the chip
//  itself, so the same int16 assembly works for all three resolutions —
//  only the 18-bit mode (not available on this device) has an extra data
//  byte.
//
//  I2C address: fixed per part-number suffix — the bare MCP3426 has NO
//  address pins (unlike the MCP3427 with 1 and the MCP3428 with 2 address
//  pins). Base address 0x68 belongs to suffix "A0"; check the actually
//  purchased part number and adjust the address in start() if a different
//  suffix variant is used.
//
// NOT done automatically by this driver, deliberately:
//  - No "guessing" the voltage divider ratio: ChannelConfig::dividerRatio
//    must be determined empirically with a multimeter against the actual
//    LPRO-101 J1 pins, just like the VE2ZAZ's N/L/H/F parameters (see
//    FllLink.h) — hardware-specific calibration doesn't belong in firmware
//    defaults.
//
// Sources: Microchip MCP3426/7/8 product specifications (2.048V ±0.05%
// reference, PGA 1/2/4/8x, 15/60/240 SPS at 16/14/12-bit, 2.7-5.5V supply),
// and the configuration-byte layout as implemented in
// github.com/stevemarple/python-MCP342x (_not_ready_mask/_channel_mask/
// _continuous_mode_mask/_resolution_mask/_gain_mask).

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QString>

class Mcp3426Adc : public QObject {
    Q_OBJECT
public:
    // dividerRatio = (R1+R2)/R2 of the external voltage divider on this
    // channel, such that: actual_voltage = adc_voltage_at_the_pin *
    // dividerRatio. Set to 1.0 if no divider is fitted (yet) (e.g. on the
    // test bench with a smaller test voltage fed directly to the ADC
    // input).
    struct ChannelConfig {
        int channel = 1;            // 1 or 2 (MCP3426 only has these two)
        double dividerRatio = 1.0;  // (R1+R2)/R2 — determine EMPIRICALLY, don't guess
        QString name;               // "lamp" / "xtal", for logging and signals
    };

    explicit Mcp3426Adc(QObject *parent = nullptr);
    ~Mcp3426Adc() override;

    // i2cDevice e.g. "/dev/i2c-1" (main I2C bus on the Pi 3B+ GPIO header).
    // i2cAddress: 0x68 for the "A0" suffix variant — adjust if needed.
    // pollIntervalMs = time between two full rounds (both channels). Must
    // stay comfortably above the conversion time: at 16-bit/15sps a single
    // conversion is ~67ms, so both channels together are ~135ms minimum.
    // For these slow DC signals (lamp voltage/xtal voltage) 1000ms is a
    // generous, comfortable margin and more than fast enough.
    //
    // Starts its own background thread (I2C is a blocking system call;
    // this must not touch the QML/UI thread). Voltage/error messages come
    // via the signals below, which Qt automatically forwards safely to the
    // receiving thread (queued connection) — no extra locking needed on
    // the caller's side.
    void start(const QString &i2cDevice, quint8 i2cAddress,
               const ChannelConfig &ch1, const ChannelConfig &ch2,
               int pollIntervalMs = 1000);
    void stop();

signals:
    // voltage = actual voltage after applying dividerRatio (Volts).
    // rawCode = unprocessed 16-bit two's-complement ADC reading (at the ADC
    // pin, before the dividerRatio multiplication), handy for debug/calibration.
    void voltageRead(const QString &channelName, double voltage, qint16 rawCode);

    // Fires on an open()/ioctl()/read() error, or if a conversion still
    // isn't done after kMaxPollAttempts (hardware hung, wrong address,
    // cable loose, etc.). This is exactly the kind of stale-data detection
    // that was missing in the old BASCOM firmware (see project brief,
    // "Review of old BASCOM firmware") — built in from the start here.
    void errorOccurred(const QString &message);

private slots:
    void init();      // runs on m_thread right after start()
    void pollOnce();  // runs on m_thread, once per pollIntervalMs

private:
    bool writeConfig(quint8 configByte);
    bool readResult(quint8 &configByteOut, qint16 &rawCodeOut);
    bool readChannel(const ChannelConfig &cfg, qint16 &rawCodeOut);

    QThread m_thread;
    QTimer *m_timer = nullptr;

    QString m_i2cDevice;
    quint8  m_i2cAddress = 0x68;
    int     m_pollIntervalMs = 1000;
    int     m_fd = -1;

    ChannelConfig m_ch1;
    ChannelConfig m_ch2;

    // --- Configuration-byte building blocks (see explanation at the top of
    //     this file) --------------------------------------------------------
    static constexpr quint8 kStartConversion = 0x80; // bit7 RDY=1: start one-shot
    static constexpr quint8 kChannel1Bits     = 0x00; // C1C0 = 00
    static constexpr quint8 kChannel2Bits     = 0x20; // C1C0 = 01
    static constexpr quint8 kOneShotMode      = 0x00; // O/C = 0
    static constexpr quint8 kResolution16Bit  = 0x08; // S1S0 = 10 (16-bit/15sps)
    static constexpr quint8 kGain1x           = 0x00; // G1G0 = 00 (PGA 1x)
    static constexpr quint8 kNotReadyMask     = 0x80; // same as kStartConversion,
                                                        // but used here as a read mask

    // 16-bit/15sps => 1 conversion takes ~66.7ms. Wait that long first
    // before polling at all, then a few more times with short intervals as
    // margin (slow bus, scheduling jitter, etc.).
    static constexpr int kConversionTimeMs   = 70;
    static constexpr int kPollRetryDelayMs   = 10;
    static constexpr int kMaxPollAttempts    = 20; // 70 + 20*10 = 270ms total margin

    static constexpr double kVref = 2.048; // Volts, internally fixed, at PGA=1x
};
