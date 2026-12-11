// GpsLink.cpp
//
// See GpsLink.h for the full source references and byte layout of the
// UBX messages used here (NAV-SVINFO, NAV-SOL, NAV-DOP).

#include "GpsLink.h"

#include <QtEndian>
#include <QDebug>

#include <cmath>
#include <limits>

namespace {
constexpr quint8 kSync1 = 0xB5;
constexpr quint8 kSync2 = 0x62;
constexpr quint8 kClassNav = 0x01;
constexpr quint8 kIdNavSol = 0x06;
constexpr quint8 kIdNavDop = 0x04;
constexpr quint8 kIdNavSvinfo = 0x30;
constexpr quint8 kIdNavPosllh = 0x02;
constexpr quint8 kClassCfg = 0x06;
constexpr quint8 kIdCfgMsg = 0x01;
constexpr quint8 kIdCfgTmode3 = 0x71;
constexpr quint8 kIdNavSvin = 0x3B;
constexpr quint8 kClassNmea = 0xF0; // standard NMEA sentences, for CFG-MSG
constexpr quint8 kClassAck = 0x05;
constexpr quint8 kIdAckNak = 0x00;
constexpr quint8 kIdAckAck = 0x01;
constexpr quint8 kClassMon = 0x0A;
constexpr quint8 kIdMonVer = 0x04;

// Reads a fixed-length, zero-terminated CH[n] field from a payload as a
// QString — MON-VER (and a couple of other UBX messages) uses this
// pattern for text fields instead of length prefixes.
QString readFixedCString(const QByteArray &payload, int offset, int len) {
    const QByteArray raw = payload.mid(offset, len);
    const int nul = raw.indexOf('\0');
    return QString::fromLatin1(nul >= 0 ? raw.left(nul) : raw);
}

// Small helpers to build little-endian 32-bit fields in a CFG payload — the
// rest of this file only does the reverse (reading via qFromLittleEndian);
// this is the first place that has to WRITE a multi-byte field itself
// (CFG-MSG above happens to always use 1-byte fields).
void appendU4(QByteArray &buf, quint32 v) {
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>((v >> 16) & 0xFF));
    buf.append(static_cast<char>((v >> 24) & 0xFF));
}
void appendI4(QByteArray &buf, qint32 v) {
    appendU4(buf, static_cast<quint32>(v));
}

// The rest of the app (TimeModeSupervisor, saved JSON, GpsdoModel) works in
// 3D variance (mm²); the M8P works in direct accuracy (0.1 mm).
quint32 varMm2ToAcc01mm(quint32 varMm2) {
    return static_cast<quint32>(std::lround(std::sqrt(static_cast<double>(varMm2)) * 10.0));
}
quint32 acc01mmToVarMm2(quint32 acc01mm) {
    const double mm = acc01mm / 10.0;
    const double var = mm * mm;
    // Start of a Survey-In: accuracy > 65 m doesn't fit in u4 mm².
    constexpr double kMax = static_cast<double>(std::numeric_limits<quint32>::max());
    return var >= kMax ? std::numeric_limits<quint32>::max() : static_cast<quint32>(std::llround(var));
}

// CFG-TMODE3 payload (40 bytes), position always in ECEF (lla flag = 0).
QByteArray buildTmode3(quint8 mode, qint32 xCm, qint32 yCm, qint32 zCm,
                       quint32 fixedPosAcc01mm, quint32 svinMinDurS, quint32 svinAccLimit01mm) {
    QByteArray p;
    p.append(char(0));                 // version
    p.append(char(0));                 // reserved1
    p.append(static_cast<char>(mode)); // flags, low byte = mode
    p.append(char(0));                 // flags, high byte (bit8 = lla)
    appendI4(p, xCm);
    appendI4(p, yCm);
    appendI4(p, zCm);
    p.append(4, char(0));              // HP parts X/Y/Z + reserved2
    appendU4(p, fixedPosAcc01mm);
    appendU4(p, svinMinDurS);
    appendU4(p, svinAccLimit01mm);
    p.append(8, char(0));              // reserved3
    return p;
}
} // namespace

GpsLink::GpsLink(QObject *parent) : QObject(parent) {
    connect(&m_port, &QSerialPort::readyRead, this, &GpsLink::onReadyRead);
}

bool GpsLink::open(const QString &portName) {
    m_port.setPortName(portName);
    m_port.setBaudRate(9600);
    m_port.setDataBits(QSerialPort::Data8);
    m_port.setParity(QSerialPort::NoParity);
    m_port.setStopBits(QSerialPort::OneStop);
    m_port.setFlowControl(QSerialPort::NoFlowControl);

    if (!m_port.open(QIODevice::ReadWrite)) {
        qWarning() << "GpsLink: could not open" << portName << ":" << m_port.errorString();
        return false;
    }

    m_rxBuffer.clear();
    m_lastFix = GpsFix{};
    enablePeriodicMessages();

    // Purely informational, one-shot: request the software/hardware version
    // (MON-VER, 0x0A 0x04, empty-payload Poll Request just like CFG-TMODE
    // above). Not a configuration change, so zero risk — added so we can
    // verify whether this module identifies itself as timing-capable, see
    // versionInfoReceived() in the header.
    m_port.write(buildFrame(kClassMon, kIdMonVer, QByteArray()));

    return true;
}

void GpsLink::close() {
    m_port.close();
}

bool GpsLink::startSurveyIn(quint32 minDurationSeconds, quint32 varLimitMm2) {
    if (!m_port.isOpen())
        return false;
    m_port.write(buildFrame(kClassCfg, kIdCfgTmode3,
                            buildTmode3(1, 0, 0, 0, 0, minDurationSeconds, varMm2ToAcc01mm(varLimitMm2))));
    return true;
}

bool GpsLink::disableTimeMode() {
    if (!m_port.isOpen())
        return false;
    m_port.write(buildFrame(kClassCfg, kIdCfgTmode3, buildTmode3(0, 0, 0, 0, 0, 0, 0)));
    return true;
}

bool GpsLink::setFixedPosition(qint32 ecefXcm, qint32 ecefYcm, qint32 ecefZcm, quint32 posVarMm2) {
    if (!m_port.isOpen())
        return false;
    m_port.write(buildFrame(kClassCfg, kIdCfgTmode3,
                            buildTmode3(2, ecefXcm, ecefYcm, ecefZcm, varMm2ToAcc01mm(posVarMm2), 0, 0)));
    return true;
}

bool GpsLink::requestAutoSurveyIn(quint32 minDurationSeconds, quint32 varLimitMm2) {
    if (!m_port.isOpen())
        return false;
    m_autoSurveyInPending = true;
    m_autoSurveyMinDurationSeconds = minDurationSeconds;
    m_autoSurveyVarLimitMm2 = varLimitMm2;
    // Empty payload = poll: the module replies with its CURRENT setting,
    // see handleCfgTmode3Response().
    m_port.write(buildFrame(kClassCfg, kIdCfgTmode3, QByteArray()));
    return true;
}

void GpsLink::enablePeriodicMessages() {
    // CFG-MSG with a 3-byte payload (class, id, rate) sets the output rate
    // of that message on the port the command arrives on — so UART1 here.
    // rate=1 means: once per navigation epoch (1Hz by default on this
    // module). RAM-only, not written to flash/BBR — see the explanation in
    // GpsLink.h.
    //
    // First turn OFF the standard NMEA sentences on this port (GGA, GLL,
    // GSA, GSV, RMC, VTG): this app doesn't use them, and together with
    // NAV-SVINFO for GPS+GLONASS they don't reliably fit in 9600 baud
    // (~960 bytes/s).
    for (quint8 nmeaId = 0x00; nmeaId <= 0x05; ++nmeaId) {
        QByteArray payload;
        payload.append(static_cast<char>(kClassNmea));
        payload.append(static_cast<char>(nmeaId));
        payload.append(char(0)); // rate 0 = off
        m_port.write(buildFrame(kClassCfg, kIdCfgMsg, payload));
    }

    const QList<QPair<quint8, quint8>> toEnable = {
        {kClassNav, kIdNavSvinfo},
        {kClassNav, kIdNavSol},
        {kClassNav, kIdNavDop},
        {kClassNav, kIdNavPosllh},
        {kClassNav, kIdNavSvin},
    };
    for (const auto &msg : toEnable) {
        QByteArray payload;
        payload.append(static_cast<char>(msg.first));
        payload.append(static_cast<char>(msg.second));
        payload.append(static_cast<char>(1)); // rate
        m_port.write(buildFrame(kClassCfg, kIdCfgMsg, payload));
    }
}

QByteArray GpsLink::buildFrame(quint8 msgClass, quint8 msgId, const QByteArray &payload) {
    QByteArray frame;
    frame.append(static_cast<char>(kSync1));
    frame.append(static_cast<char>(kSync2));
    frame.append(static_cast<char>(msgClass));
    frame.append(static_cast<char>(msgId));
    const quint16 len = static_cast<quint16>(payload.size());
    frame.append(static_cast<char>(len & 0xFF));
    frame.append(static_cast<char>((len >> 8) & 0xFF));
    frame.append(payload);

    // Checksum over everything AFTER the 2 sync bytes (so class through payload).
    quint8 ckA = 0, ckB = 0;
    for (int i = 2; i < frame.size(); ++i) {
        ckA = static_cast<quint8>(ckA + static_cast<quint8>(frame[i]));
        ckB = static_cast<quint8>(ckB + ckA);
    }
    frame.append(static_cast<char>(ckA));
    frame.append(static_cast<char>(ckB));
    return frame;
}

void GpsLink::onReadyRead() {
    m_rxBuffer += m_port.readAll();
    processBuffer();
}

void GpsLink::processBuffer() {
    while (true) {
        const int syncIdx = m_rxBuffer.indexOf(QByteArray("\xB5\x62", 2));
        if (syncIdx < 0) {
            // No full sync found. Keep at most the last byte, in case a
            // lone 0xB5 is the start of a sync that completes on the next
            // read (NMEA text is 7-bit ASCII and can never contain 0xB5
            // anyway, so this is always either a genuine upcoming sync or
            // noise).
            if (!m_rxBuffer.isEmpty() && static_cast<quint8>(m_rxBuffer.back()) == kSync1)
                m_rxBuffer = m_rxBuffer.right(1);
            else
                m_rxBuffer.clear();
            return;
        }
        if (syncIdx > 0)
            m_rxBuffer.remove(0, syncIdx);

        if (m_rxBuffer.size() < 6)
            return; // waiting for class/id/length

        const quint8 msgClass = static_cast<quint8>(m_rxBuffer[2]);
        const quint8 msgId = static_cast<quint8>(m_rxBuffer[3]);
        const quint16 payloadLen = qFromLittleEndian<quint16>(
            reinterpret_cast<const uchar *>(m_rxBuffer.constData() + 4));

        if (payloadLen > kMaxPlausiblePayload) {
            // Implausibly large length: probably a coincidental 0xB5 0x62
            // byte pair inside a payload rather than a genuine sync. Skip
            // only these 2 sync bytes and keep searching, instead of
            // waiting forever for data that will never arrive.
            m_rxBuffer.remove(0, 2);
            continue;
        }

        const int frameLen = 6 + payloadLen + 2;
        if (m_rxBuffer.size() < frameLen)
            return; // waiting for the rest of this message

        quint8 ckA = 0, ckB = 0;
        for (int i = 2; i < 6 + payloadLen; ++i) {
            ckA = static_cast<quint8>(ckA + static_cast<quint8>(m_rxBuffer[i]));
            ckB = static_cast<quint8>(ckB + ckA);
        }
        const quint8 gotCkA = static_cast<quint8>(m_rxBuffer[6 + payloadLen]);
        const quint8 gotCkB = static_cast<quint8>(m_rxBuffer[6 + payloadLen + 1]);

        if (ckA == gotCkA && ckB == gotCkB) {
            dispatch(msgClass, msgId, m_rxBuffer.mid(6, payloadLen));
        } else {
            emit errorOccurred(QStringLiteral("UBX checksum error (class=0x%1 id=0x%2) — message discarded")
                                    .arg(msgClass, 2, 16, QLatin1Char('0'))
                                    .arg(msgId, 2, 16, QLatin1Char('0')));
        }

        m_rxBuffer.remove(0, frameLen);
        // Keep looping: there may already be another full message in the buffer.
    }
}

void GpsLink::dispatch(quint8 msgClass, quint8 msgId, const QByteArray &payload) {
    if (msgClass == kClassNav && msgId == kIdNavSvinfo) {
        handleNavSvinfo(payload);
    } else if (msgClass == kClassNav && msgId == kIdNavSol) {
        handleNavSol(payload);
    } else if (msgClass == kClassNav && msgId == kIdNavDop) {
        handleNavDop(payload);
    } else if (msgClass == kClassNav && msgId == kIdNavPosllh) {
        handleNavPosllh(payload);
    } else if (msgClass == kClassNav && msgId == kIdNavSvin) {
        handleNavSvin(payload);
    } else if (msgClass == kClassCfg && msgId == kIdCfgTmode3) {
        // Only arrives here as a reply to our own poll request from
        // requestAutoSurveyIn() -- the module doesn't send this unsolicited.
        handleCfgTmode3Response(payload);
    } else if (msgClass == kClassAck && msgId == kIdAckAck) {
        handleAck(payload, true);
    } else if (msgClass == kClassAck && msgId == kIdAckNak) {
        handleAck(payload, false);
    } else if (msgClass == kClassMon && msgId == kIdMonVer) {
        handleMonVer(payload);
    }
    // Other class/id combinations (e.g. ACK-ACK for our CFG-MSG commands)
    // are deliberately ignored — this is not a generic UBX library, just
    // what this project needs.
}

void GpsLink::handleNavSvinfo(const QByteArray &payload) {
    if (payload.size() < 8)
        return;
    const quint8 numCh = static_cast<quint8>(payload[4]);
    const int expected = 8 + static_cast<int>(numCh) * 12;
    if (payload.size() < expected)
        return;

    QList<GpsSatellite> sats;
    sats.reserve(numCh);
    for (int i = 0; i < numCh; ++i) {
        const int off = 8 + i * 12;
        GpsSatellite sat;
        sat.channel = static_cast<quint8>(payload[off + 0]);
        sat.svid = static_cast<quint8>(payload[off + 1]);
        const quint8 flags = static_cast<quint8>(payload[off + 2]);
        sat.usedInFix = (flags & 0x01) != 0;
        sat.unhealthy = (flags & 0x10) != 0;
        sat.cno = static_cast<quint8>(payload[off + 4]);
        sat.elevationDeg = static_cast<qint8>(payload[off + 5]);
        sat.azimuthDeg = qFromLittleEndian<qint16>(
            reinterpret_cast<const uchar *>(payload.constData() + off + 6));
        sats.append(sat);
    }
    emit satellitesUpdated(sats);
}

void GpsLink::handleNavSol(const QByteArray &payload) {
    if (payload.size() < 52)
        return;

    GpsFix fix = m_lastFix; // hdop comes from NAV-DOP, preserved here
    fix.fixType = static_cast<quint8>(payload[10]);
    const quint8 flags = static_cast<quint8>(payload[11]);
    fix.fixOk = (flags & 0x01) != 0;
    fix.ecefXcm = qFromLittleEndian<qint32>(
        reinterpret_cast<const uchar *>(payload.constData() + 12));
    fix.ecefYcm = qFromLittleEndian<qint32>(
        reinterpret_cast<const uchar *>(payload.constData() + 16));
    fix.ecefZcm = qFromLittleEndian<qint32>(
        reinterpret_cast<const uchar *>(payload.constData() + 20));
    fix.hasEcef = true;
    fix.pdop = qFromLittleEndian<quint16>(
                   reinterpret_cast<const uchar *>(payload.constData() + 44)) / 100.0;
    fix.numSatellites = static_cast<quint8>(payload[47]);
    fix.valid = true;

    m_lastFix = fix;
    emit fixUpdated(m_lastFix);
}

void GpsLink::handleNavDop(const QByteArray &payload) {
    if (payload.size() < 18)
        return;

    GpsFix fix = m_lastFix; // fixType/numSatellites/pdop come from NAV-SOL
    fix.hdop = qFromLittleEndian<quint16>(
                   reinterpret_cast<const uchar *>(payload.constData() + 12)) / 100.0;
    fix.valid = true;

    m_lastFix = fix;
    emit fixUpdated(m_lastFix);
}

void GpsLink::handleNavPosllh(const QByteArray &payload) {
    if (payload.size() < 28)
        return;

    GpsFix fix = m_lastFix; // fixType/hdop/etc. come from NAV-SOL/NAV-DOP
    const qint32 lon = qFromLittleEndian<qint32>(
        reinterpret_cast<const uchar *>(payload.constData() + 4));
    const qint32 lat = qFromLittleEndian<qint32>(
        reinterpret_cast<const uchar *>(payload.constData() + 8));
    fix.longitudeDeg = lon / 1.0e7;
    fix.latitudeDeg = lat / 1.0e7;
    fix.hasPosition = true;
    fix.valid = true;

    m_lastFix = fix;
    emit fixUpdated(m_lastFix);
}

void GpsLink::handleNavSvin(const QByteArray &payload) {
    if (payload.size() < 40)
        return;
    const uchar *p = reinterpret_cast<const uchar *>(payload.constData());

    SurveyInStatus s;
    s.durationSec = qFromLittleEndian<quint32>(p + 8);
    s.meanXcm = qFromLittleEndian<qint32>(p + 12);
    s.meanYcm = qFromLittleEndian<qint32>(p + 16);
    s.meanZcm = qFromLittleEndian<qint32>(p + 20);
    // p+24..26: sub-cm parts, not relevant here.
    s.meanVarMm2 = acc01mmToVarMm2(qFromLittleEndian<quint32>(p + 28));
    s.observations = qFromLittleEndian<quint32>(p + 32);
    s.valid = p[36] != 0;
    s.active = p[37] != 0;

    emit surveyInUpdated(s);
}

void GpsLink::handleCfgTmode3Response(const QByteArray &payload) {
    if (payload.size() < 40)
        return;

    const quint8 timeMode = static_cast<quint8>(payload[2]); // flags, bits 0-7
    emit timeModeReported(timeMode);

    if (!m_autoSurveyInPending)
        return;
    m_autoSurveyInPending = false; // one-shot -- see header explanation

    if (timeMode == 0) {
        // Still Disabled: this is the first time for this module (or the
        // module has been power-cycled since last time) -- now actually
        // start Survey-In.
        startSurveyIn(m_autoSurveyMinDurationSeconds, m_autoSurveyVarLimitMm2);
    }
    // timeMode == 1 (Survey-In already running) or == 2 (already Fixed):
    // deliberately do NOTHING -- leave that existing result alone. See
    // GpsLink.h for why this does not do "has the antenna moved?" detection.
}

void GpsLink::handleAck(const QByteArray &payload, bool acked) {
    if (payload.size() < 2)
        return;
    const quint8 ackedClass = static_cast<quint8>(payload[0]);
    const quint8 ackedId = static_cast<quint8>(payload[1]);
    emit ackReceived(ackedClass, ackedId, acked);
}

void GpsLink::handleMonVer(const QByteArray &payload) {
    // 40 + 30*Num bytes: swVersion(CH[30]) hwVersion(CH[10]) followed by
    // Num × extension(CH[30]) — see GpsLink.h / spec reference at
    // versionInfoReceived().
    if (payload.size() < 40)
        return;
    const QString sw = readFixedCString(payload, 0, 30);
    const QString hw = readFixedCString(payload, 30, 10);

    QStringList extensions;
    for (int off = 40; off + 30 <= payload.size(); off += 30) {
        const QString ext = readFixedCString(payload, off, 30);
        if (!ext.isEmpty())
            extensions.append(ext);
    }

    emit versionInfoReceived(sw, hw, extensions);
}
