#pragma once
//
// FllLink.h — bit-bang-seriële link + snel-lock-strategie voor de VE2ZAZ
// GPS Std FLL-controller (op Wilfreds HAT: een PIC18F2220 die de VE2ZAZ-
// firmware draait, bereikt via GPIO i.p.v. een USB-TTL-adapter — de oude
// QSerialPort/USB-route is verwijderd nu de definitieve HAT-versie in
// aanbouw is, zie PROJECT_NOTES.md "Future plans -> HAT migration -> FLL").
//
// Gebaseerd op VE2ZAZ's "GPS-Derived 10MHz Frequency Standard — USER MANUAL v1.1"
// (GPS_Std_UserMan_v1.1.pdf), secties 4.3, 4.4.2, 4.4.3, 4.4.4, 4.4.5, 5 en 6.
//
// Transport: 4800 8N1, via pigpio's bit-bang-seriëel (gpioWaveAddSerial voor
// TX, gpioSerialReadOpen/gpioSerialRead voor RX, RX gepolld via een QTimer)
// — dit is GEEN hardware-UART, dus QSerialPort is hier nooit toepasbaar.
// Empirisch gevalideerd met het losse gpsdo_fll_gpio_test-programma vóór dit
// hier kwam, inclusief de pigpio-valkuil dat de TX-GPIO EXPLICIET op
// output-mode gezet moet worden (anders blijft de pin elektrisch input/
// high-Z, ook al meldt pigpio verder geen fout). Root nodig (pigpio praat
// rechtstreeks met /dev/gpiomem), deelt de proces-brede PigpioGuard met
// Tsic506Driver/BiteLockDriver.
//
// Strategie in het kort (bronnen: zie .cpp):
//  - Bij het openen wordt eerst afgewacht welke staat het apparaat al heeft
//    (het start toch al vanzelf, zie sectie 4.3) — pas op basis van de EERSTE
//    ontvangen statusregel wordt besloten:
//      - nog niet gelockt (U/H/D): forceer M02 (Sample Summing) + kleine S
//        (0x000A = 10 samples) zodat de eerste lock zo snel mogelijk komt.
//      - al gelockt (L): niet verstoren met de acquisitiefase — meteen als
//        bevestigd beschouwen en naar steady-state schakelen.
//  - Vanuit de acquisitiefase: zodra de FLL een aantal opeenvolgende cycli
//    achter elkaar "L" (Locked) rapporteert, schakel over naar M01 (Sample
//    Voting) + grote S (0x0200 = 512 samples), de instelling die de
//    handleiding zelf aanraadt voor de beste langetermijnnauwkeurigheid.
//  - N/L/H/F (negate/lock-limit/holdover-limit/coarse-fine-threshold) worden
//    NIET aangeraakt: de handleiding zegt expliciet dat dit per GPS/VCXO-
//    combinatie empirisch afgesteld moet worden (sectie 4.4.4) — dat is iets
//    om straks op de bank te doen met de echte hardware, niet iets om hier te
//    verzinnen.
//
#include <QObject>
#include <QByteArray>
#include <QChar>
#include <QList>
#include <QTimer>

// Eén geparste FLL-statusregel (handleiding sectie 5.1).
// Voorbeeld ruwe string: L | U | 01FF6 | + | F | 67FC | 0120 | FFFD | 007D | 03
struct FllStatus {
    QChar   state;              // L=Locked, U=Unlocked, H=Holdover, D=Disabled
    QChar   alarmLatch;         // U/B/T/H/.  (latched sinds laatste 'A' commando)
    quint16 dacValue = 0;       // 0x0000-0x3FFF, VCXO-afstemspanning
    QChar   freqAdjSign;        // +/-/=/.
    QChar   freqAdjSize;        // C=coarse (stap 16), F=fine (stap 1), .
    quint16 freqReadout = 0;    // nominaal 0x6800 (=160.000.000 pulsen/16s)
    quint16 sampleCounter = 0;  // huidige teller binnen de averaging-cyclus
    qint16  accumFreqDiff = 0;  // two's complement, betekenis hangt af van M01/M02
    quint16 timestamp = 0;      // vrij lopende 16-bit teller, +1 per 16s
    quint16 holdoverCounter = 0;
    bool    valid = false;
};

class FllLink : public QObject {
    Q_OBJECT
public:
    explicit FllLink(QObject *parent = nullptr);

    // Opent de bit-bang-seriële link naar de PIC18F2220 (VE2ZAZ-firmware) op
    // Wilfreds HAT. txGpio/rxGpio zijn BCM-GPIO-nummers (huidige bedrading:
    // TX=5 (Pi -> PIC-RX), RX=6 (PIC-TX -> Pi) — zie de toelichting
    // bovenaan dit bestand).
    bool open(int txGpio, int rxGpio);
    void close();

    enum class Phase { Acquisition, SteadyState };
    Phase phase() const { return m_phase; }

    // Publiek gemaakt (18-08-2026) voor GpsdoModel::clearFllAlarm(): stuurt
    // een los VE2ZAZ-commando (bv. "A" om de alarm-latch te wissen). Was al
    // intern in gebruik door beginAcquisitionPhase() ("E"/"A"); dit is de
    // eerste keer dat iets buiten FllLink zelf een commando stuurt.
    void sendCommand(const QString &cmd);

signals:
    void statusUpdated(const FllStatus &status);
    void lockAcquired();   // vuurt precies één keer: de EERSTE bevestigde lock
    void lockLost();       // vuurt als een eerder bevestigde lock wegvalt

    // Diagnostisch: vuurt voor ELKE volledige regel die binnenkomt, nog vóór
    // het parsen — dus ook voor menu-/versietekst en de parameterstring
    // (sectie 5.2). Toegevoegd na een debug-sessie waarin er geen zichtbaar
    // onderscheid was tussen "er komt niets binnen" (bekabeling/baudrate) en
    // "er komt iets binnen maar het parseert niet" (verkeerd formaat) — met
    // dit signaal is dat in de CLI/logs meteen te zien.
    void rawLineReceived(const QByteArray &line);

    // Vuurt wanneer een regel NIET als de 10-velden-statusstring te parsen
    // is (verkeerd aantal velden, of een veld dat geen geldige hex-waarde is).
    void parseError(const QByteArray &line, const QString &reason);

private slots:
    void pollGpioRx();

private:
    void beginAcquisitionPhase();
    void switchToSteadyStatePhase();
    void handleLine(const QByteArray &line);
    static bool parseStatus(const QByteArray &line, FllStatus &out, QString &errorOut);

    void processIncomingBytes(const QByteArray &bytes);
    void sendGpioBytes(const QByteArray &bytes);

    QByteArray m_rxBuffer;

    // --- GPIO-bit-bang-transport ------------------------------------------
    int    m_txGpio = -1;
    int    m_rxGpio = -1;
    bool   m_pigpioReady = false;
    QTimer m_gpioPollTimer;

    Phase m_phase = Phase::Acquisition;
    int   m_consecutiveLocked = 0;
    bool  m_haveAcquiredLock = false;
    bool  m_haveSeenFirstStatus = false; // bepaalt of open() de acquisitiefase start

    // --- Instellingen die de acquisitiesnelheid bepalen -----------------------
    // S = averaging cycle size (aantal 16s-samples per DAC-update).
    // M = averaging mode (01=Voting, 02=Summing).
    static constexpr const char *kAcquisitionMode  = "M02";   // Summing: sneller lock bij kleine S (4.4.3.1)
    static constexpr const char *kAcquisitionCycle = "S000A"; // 10 samples = 160s/cyclus (handleiding's eigen aanbeveling, 4.4.5)
    static constexpr const char *kSteadyStateMode  = "M01";   // Voting: beste nauwkeurigheid bij grote S (4.4.3.2)
    static constexpr const char *kSteadyStateCycle = "S0200"; // 512 samples (handleiding's eigen voorbeeldwaarde, 4.4.5)
    static constexpr int kLockConfirmCycles = 5;               // pas vertrouwen na 5 opeenvolgende "L"-cycli (~80s in acquisitiefase)
};
