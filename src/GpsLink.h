#pragma once
//
// GpsLink.h — serial link + UBX parser for the u-blox NEO-M8P-2 (since
// December 2026, before that a LEA-5T), for the skyplot and the GPS-fix
// page of the UI.
//
// Why UBX and not just NMEA: NMEA GSV only gives ID, elevation, azimuth
// and SNR per satellite, and fix information is spread across multiple
// sentences (GGA/GSA) with limited precision. UBX gives the same and more
// data in a compact binary format directly from a single source per
// message.
//
// NAV-SVINFO (0x01 0x30) and NAV-SOL date from the LEA-5T era. On the M8
// they are deprecated (successors: NAV-SAT/NAV-PVT) but still present; on
// M9/F9/M10 they no longer are.
//
// For fix type/DOP/number of sats we use: NAV-SOL (0x01 0x06, gives
// gpsFix, flags, numSV, pDOP among others) and NAV-DOP (0x01 0x04, gives
// the separate hDOP) instead of the more modern NAV-PVT (only from
// protocol version 15 onward).
//
// The byte layout of the three messages used was, besides the protocol
// spec, checked against a second, independent source: the struct
// definitions in the open-source ROS driver github.com/GAVLab/ublox
// (include/ublox/ublox_structures.h) — matches exactly.
//
//  UBX framing (all UBX messages, regardless of class): 0xB5 0x62 |
//  class(1) | id(1) | length(2, little-endian, payload only) |
//  payload(length bytes) | CK_A(1) | CK_B(1). Checksum = 8-bit Fletcher
//  over class+id+length+payload (so NOT over the sync bytes themselves).
//
//  NAV-SVINFO (0x01 0x30) payload:
//    iTOW(u4) numCh(u1) globalFlags(u1) reserved2(u2)
//    followed by numCh × 12 bytes: chn(u1) svid(u1) flags(u1) quality(u1)
//    cno(u1) elev(i1, degrees) azim(i2, degrees) prRes(i4)
//    flags bits we use: bit0=svUsed (counted in the fix), bit4=unhealthy.
//
//  NAV-SOL (0x01 0x06) payload (52 bytes): iTOW(u4) fTOW(i4) week(i2)
//    gpsFix(u1) flags(u1) ecefX/Y/Z(i4×3) pAcc(u4) ecefVX/VY/VZ(i4×3)
//    sAcc(u4) pDOP(u2) reserved1(u1) numSV(u1) reserved2(u4)
//    gpsFix: 0=no fix, 1=dead-reckoning only, 2=2D, 3=3D,
//    4=GPS+dead-reckoning combined, 5=time only.
//    flags bit0 = GPSfixOK (fix actually usable).
//    pDOP is scaled ×0.01 (raw value / 100 = actual DOP).
//
//  NAV-DOP (0x01 0x04) payload (18 bytes): iTOW(u4) gDOP(u2) pDOP(u2)
//    tDOP(u2) vDOP(u2) hDOP(u2) nDOP(u2) eDOP(u2) — all DOP values ×0.01.
//
//  NAV-POSLLH (0x01 0x02) payload (28 bytes): iTOW(u4) lon(i4) lat(i4)
//    height(i4) hMSL(i4) hAcc(u4) vAcc(u4). lon/lat are ×1e-7 degrees
//    (WGS84), height/hMSL in mm — only lon/lat used here. Added for the
//    constellation overlay on the skyplot page: converting RA/Dec to
//    Alt/Az requires the observer's position, and this is the simplest
//    UBX message that gives that directly (instead of computing
//    ECEF->geodetic ourselves from NAV-SOL's ecefX/Y/Z).
//
// What this driver deliberately does NOT do:
//  - No UBX-CFG-PRT (reconfiguring the UART's own baud rate/protocol):
//    the module accepts UBX input regardless of the output setting
//    anyway, so this isn't needed to turn on NAV-SVINFO/NAV-SOL/NAV-DOP.
//  - No CFG-CFG ("save to BBR/flash"): the CFG-MSG changes below are
//    RAM-only and are sent again on every open() — deliberately the same
//    approach as FllLink, no permanent module settings from this class.
//  - No CFG-TP5: the 1PPS output is not touched.
//
// NMEA is turned off on this port on open() (RAM only), see
// enablePeriodicMessages().
//
// Time Mode / Survey-In / Fixed Mode: this class deliberately does NOT
// send this itself on every open(), because that would reset an ongoing
// Survey-In. TimeModeSupervisor (app/) holds the policy; GpsLink is
// protocol only.
//
//  UBX-CFG-TMODE3 (0x06 0x71), 40 bytes: version(u1) reserved(u1) flags(x2,
//  bits0-7 = mode 0=Disabled/1=Survey-In/2=Fixed, bit8 = lla) ecefX/Y/Z(i4×3,
//  cm) ecefX/Y/Z-HP(i1×3, 0.1 mm) reserved(u1) fixedPosAcc(u4, 0.1 mm)
//  svinMinDur(u4, s) svinAccLimit(u4, 0.1 mm) reserved(u1×8).
//
//  UBX-NAV-SVIN (0x01 0x3B), 40 bytes: version(u1) reserved(u1×3) iTOW(u4)
//  dur(u4, s) meanX/Y/Z(i4×3, cm) meanX/Y/Z-HP(i1×3, 0.1 mm) reserved(u1)
//  meanAcc(u4, 0.1 mm) obs(u4) valid(u1) active(u1) reserved(u1×2).
//
// Source: ublox_msgs (KumarRobotics/ublox) and pyubx2, mutually
// consistent. The LEA-5T used CFG-TMODE (0x1D) and TIM-SVIN; that version
// is in git history.

#include <QObject>
#include <QSerialPort>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QList>

struct GpsSatellite {
    quint8 channel = 0;
    quint8 svid = 0;
    quint8 cno = 0;             // carrier-to-noise, dBHz (signal strength)
    qint8  elevationDeg = 0;    // degrees, 0-90
    qint16 azimuthDeg = 0;      // degrees, 0-360
    bool   usedInFix = false;
    bool   unhealthy = false;
};

struct GpsFix {
    quint8 fixType = 0;         // 0=none,1=DR,2=2D,3=3D,4=GPS+DR,5=time only
    bool   fixOk = false;       // NAV-SOL flags bit0 (GPSfixOK)
    quint8 numSatellites = 0;
    double hdop = 0.0;          // from NAV-DOP
    double pdop = 0.0;          // from NAV-SOL
    bool   valid = false;       // at least 1 valid message received

    // Position from NAV-POSLLH — needed for the constellation overlay on
    // the skyplot page (RA/Dec -> Alt/Az requires the observer's
    // position). Separate fields instead of reusing the ECEF XYZ in
    // NAV-SOL: NAV-POSLLH gives latitude/longitude directly, no separate
    // ECEF->geodetic conversion needed.
    double latitudeDeg = 0.0;
    double longitudeDeg = 0.0;
    bool   hasPosition = false;

    // ECEF position from NAV-SOL (ecefX/Y/Z, cm) — separate from
    // latitudeDeg/longitudeDeg above, because CFG-TMODE3/NAV-SVIN
    // themselves also work in ECEF (cm). Needed for TimeModeSupervisor's
    // "has the antenna moved" comparison: this way no separate
    // geodetic<->ECEF conversion is needed (and hence no separate error
    // source) to compare a fresh position against the previously saved
    // fixed ECEF position.
    qint32 ecefXcm = 0;
    qint32 ecefYcm = 0;
    qint32 ecefZcm = 0;
    bool   hasEcef = false;
};

// Progress of an ongoing (or just-finished) Survey-In — from UBX-NAV-SVIN.
// See the top of GpsLink.h for the source of the byte layout.
struct SurveyInStatus {
    quint32 durationSec = 0;    // dur — elapsed observation time
    qint32  meanXcm = 0;        // meanX — ECEF, cm
    qint32  meanYcm = 0;        // meanY — ECEF, cm
    qint32  meanZcm = 0;        // meanZ — ECEF, cm
    quint32 meanVarMm2 = 0;     // converted from meanAcc to 3D variance, mm²
    quint32 observations = 0;   // obs — number of measurements used
    bool    valid = false;      // valid — position valid
    bool    active = false;     // active — Survey-In still running
};

class GpsLink : public QObject {
    Q_OBJECT
public:
    explicit GpsLink(QObject *parent = nullptr);

    // 9600 8N1, the factory setting of the NEO-M8P. After opening, sends
    // the CFG-MSG commands that periodically enable NAV-SVINFO/NAV-SOL/
    // NAV-DOP/NAV-POSLLH/NAV-SVIN and disable NMEA.
    bool open(const QString &portName);
    void close();

    // Start Time Mode Survey-In (CFG-TMODE3, timeMode=1) — see the
    // explanation at the top of this file. UNCONDITIONAL: always sends the
    // command, regardless of the current state. That's why main.cpp
    // doesn't call this directly, but via requestAutoSurveyIn() below —
    // only use this function when you deliberately want to overwrite an
    // ongoing/completed Survey-In (e.g. after disableTimeMode(), see
    // below).
    // minDurationSeconds: minimum Survey-In duration, regardless of how
    // quickly the requested accuracy is already reached (prevents an
    // accidental too-early "got lucky" result on a small number of
    // fixes).
    // varLimitMm2: required 3D position variance (mm²) to stop — i.e. the
    // square of the desired standard deviation in mm.
    bool startSurveyIn(quint32 minDurationSeconds, quint32 varLimitMm2);

    // Sets Time Mode back to Disabled (timeMode=0). Meant for the
    // "the antenna has moved" situation: call this first, then
    // requestAutoSurveyIn() (or startSurveyIn() directly) to start a fresh
    // measurement — see main.cpp, --reset-survey-in.
    bool disableTimeMode();

    // Idempotent, "safe" variant: FIRST asks the module for its current
    // Time Mode status (CFG-TMODE3 poll request) and ONLY starts Survey-In
    // if it's still Disabled. If a Survey-In is already running
    // (timeMode=1) or the module is already Fixed (timeMode=2), nothing
    // happens — that existing result is left alone.
    //
    // Why this is needed: the module remembers its own Time Mode state in
    // RAM as long as it keeps power — a restart of gpsdo_app (without the
    // module itself having lost power) doesn't change that. By always
    // CHECKING first here instead of blindly sending, it's safe to just
    // run this automatically on every app start (see
    // TimeModeSupervisor::begin(), called by main.cpp as soon as --gps is
    // given): an already-running or already-completed measurement is
    // never accidentally reset by a simple app restart.
    //
    // What THIS function (by itself) does not do: detect that the antenna
    // has physically moved while the module is already in Fixed Mode —
    // this hardware/Time Mode generation no longer computes an
    // independent position to compare against in Fixed Mode, so GpsLink
    // can't see that by itself here. That detection lives one layer up,
    // in `TimeModeSupervisor` (app/TimeModeSupervisor.h): IF
    // requestAutoSurveyIn() here reports an already-Fixed status, that
    // itself calls disableTimeMode() to force a fresh 3D fix and compare
    // it against the saved position. Can also be done manually: see
    // disableTimeMode() above and main.cpp, --reset-survey-in.
    bool requestAutoSurveyIn(quint32 minDurationSeconds, quint32 varLimitMm2);

    // Withdraws the pending "start Survey-In if still Disabled" from
    // requestAutoSurveyIn(). Call it from a (direct) slot on
    // timeModeReported(), which is emitted before that decision is taken —
    // TimeModeSupervisor does this when it restores a saved position
    // instead.
    void cancelAutoSurveyIn() { m_autoSurveyInPending = false; }

    // Sets Time Mode directly to Fixed (timeMode=2) with EXPLICIT ECEF
    // coordinates — for TimeModeSupervisor's "position verified, just
    // restore the already-known, saved position" path, without having to
    // run a new, hours-to-days-long Survey-In for that. posVarMm2: assumed
    // 3D variance of this position (mm²) — use the variance the original
    // Survey-In produced (SurveyInStatus::meanVarMm2), not just 0.
    bool setFixedPosition(qint32 ecefXcm, qint32 ecefYcm, qint32 ecefZcm, quint32 posVarMm2);

signals:
    void satellitesUpdated(const QList<GpsSatellite> &satellites);
    void fixUpdated(const GpsFix &fix);
    void surveyInUpdated(const SurveyInStatus &status);
    // Response to the CFG-TMODE3 poll request from requestAutoSurveyIn()
    // (or any possible future manual poll) — the raw timeMode field
    // (0=Disabled/1=Survey-In/2=Fixed), for diagnostics/logging.
    void timeModeReported(quint8 timeMode);
    // UBX-ACK-ACK/ACK-NAK (0x05 0x01 / 0x05 0x00) — the module confirms or
    // rejects every CFG message WE send (see spec: "Any messages in
    // Class CFG sent to the receiver are acknowledged... or rejected...").
    // Added specifically to be able to diagnose CFG-TMODE3: if the module
    // doesn't support Time Mode or rejects the command for whatever
    // reason, that arrives here as acked=false instead of silently
    // disappearing. msgClass/msgId are from the confirmed/rejected message
    // (so e.g. 0x06/0x71 for a CFG-TMODE3 command), not from this ACK/NAK
    // itself.
    void ackReceived(quint8 msgClass, quint8 msgId, bool acked);
    // Response to the MON-VER poll that open() sends automatically (purely
    // informational, no configuration change) — software/hardware version
    // string plus the "extension" lines the module itself reports. Added
    // to be able to VERIFY whether this specific module identifies itself
    // as timing-capable, after CFG-TMODE3 produced a NAK in practice on
    // real hardware — see main.cpp.
    void versionInfoReceived(const QString &swVersion, const QString &hwVersion,
                              const QStringList &extensions);
    void errorOccurred(const QString &message);

private slots:
    void onReadyRead();

private:
    void enablePeriodicMessages();
    static QByteArray buildFrame(quint8 msgClass, quint8 msgId, const QByteArray &payload);

    void processBuffer();
    void dispatch(quint8 msgClass, quint8 msgId, const QByteArray &payload);
    void handleNavSvinfo(const QByteArray &payload);
    void handleNavSol(const QByteArray &payload);
    void handleNavDop(const QByteArray &payload);
    void handleNavPosllh(const QByteArray &payload);
    void handleNavSvin(const QByteArray &payload);
    void handleCfgTmode3Response(const QByteArray &payload);
    void handleAck(const QByteArray &payload, bool acked);
    void handleMonVer(const QByteArray &payload);

    QSerialPort m_port;
    QByteArray  m_rxBuffer;
    GpsFix      m_lastFix; // NAV-SOL, NAV-DOP and NAV-POSLLH each fill in part; merged here

    // State for requestAutoSurveyIn(): which parameters to use IF the
    // response to the poll shows timeMode is still Disabled. Purely
    // one-shot — reset after the next CFG-TMODE3 response, so an
    // incidental later poll (would never come from here, but defensively)
    // doesn't trigger it again.
    bool    m_autoSurveyInPending = false;
    quint32 m_autoSurveyMinDurationSeconds = 0;
    quint32 m_autoSurveyVarLimitMm2 = 0;

    // Upper bound for a plausible payload length — purely defensive, so
    // that an accidentally misdetected sync doesn't lead to waiting
    // forever for data that never comes. The largest message we expect is
    // NAV-SVINFO with many channels (well under 500 bytes).
    static constexpr int kMaxPlausiblePayload = 2000;
};
