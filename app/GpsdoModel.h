#pragma once
//
// GpsdoModel.h — centraal datamodel dat FllLink en GpsLink samenbrengt tot
// QML-vriendelijke properties voor alle 8 pagina's van de UI. Doet zelf geen
// I/O — puur een "vertaallaag" tussen de twee seriële links en de UI.
//
// Uitgebreid t.o.v. de eerste versie (die alleen Overview voedde) met:
//  - de volledige satellietenlijst (skyplot + GPS-fix-balkjes)
//  - gedetailleerde FLL-velden + de ruwe statusregel (FLL-state-pagina)
//  - een groeiende Δf/f-geschiedenis (nauwkeurigheid-trendpagina)
//  - lamp-/xtal-spanning + een 1x/uur-lampspanning-veroudering-geschiedenis
//    (MCP3426, PCB + bekabeling klaar 18-08-2026, zie attachAdc())
//  - een "Base plate"-temperatuur (TSic 506F, zie attachTsic506())
//  - BITE-lock-detect ("Atomic lock"/"Warm-up", zie attachBiteLock())

#include <QObject>
#include <QString>
#include <QList>
#include <QVariantList>
#include <QVariantMap>
#include <QTimer>

#include "FllLink.h"
#include "GpsLink.h"
#include "Tsic506Driver.h"
#include "Mcp3426Adc.h"
#include "BiteLockDriver.h"

class GpsdoModel : public QObject {
    Q_OBJECT

    // --- VE2ZAZ / FllLink ----------------------------------------------
    Q_PROPERTY(bool hasFllData READ hasFllData NOTIFY fllChanged)
    Q_PROPERTY(QString lockState READ lockState NOTIFY fllChanged)     // "L"/"U"/"H"/"D"/"—"
    Q_PROPERTY(QString lockLabel READ lockLabel NOTIFY fllChanged)     // "Locked"/... /"Geen data"
    Q_PROPERTY(QString lockSubText READ lockSubText NOTIFY fllChanged)
    Q_PROPERTY(QString dacHex READ dacHex NOTIFY fllChanged)
    Q_PROPERTY(QString accuracyText READ accuracyText NOTIFY fllChanged)
    // Langzaam verfijnend gemiddelde van accuracyText's onderliggende
    // Δf/f-waarde, opgebouwd sinds het begin van de HUIDIGE ononderbroken
    // L-periode (reset bij elke Unlocked/Holdover) — middelt de 6,25e-9-
    // kwantisatie van een losse 16s-sample geleidelijk weg. Zie de
    // toelichting bij computeAccuracyAvgValue() in de .cpp.
    Q_PROPERTY(QString accuracyAvgText READ accuracyAvgText NOTIFY fllChanged)

    // Gedetailleerde FLL-velden, voor de FLL-state-pagina (osc-grid + status-tiles).
    Q_PROPERTY(QString freqReadoutHex READ freqReadoutHex NOTIFY fllChanged)
    Q_PROPERTY(QString sampleCounterHex READ sampleCounterHex NOTIFY fllChanged)
    Q_PROPERTY(QString accumDiffHex READ accumDiffHex NOTIFY fllChanged)
    Q_PROPERTY(QString holdoverHex READ holdoverHex NOTIFY fllChanged)
    Q_PROPERTY(QString alarmText READ alarmText NOTIFY fllChanged)
    Q_PROPERTY(QString rawFllLine READ rawFllLine NOTIFY rawFllLineChanged)

    // --- NEO-M8P / GpsLink -------------------------------------------------
    Q_PROPERTY(bool hasGpsData READ hasGpsData NOTIFY gpsChanged)
    Q_PROPERTY(int satsUsed READ satsUsed NOTIFY gpsChanged)
    Q_PROPERTY(int satsVisible READ satsVisible NOTIFY gpsChanged)
    Q_PROPERTY(QString snrAvgText READ snrAvgText NOTIFY gpsChanged)
    Q_PROPERTY(QString fixTypeText READ fixTypeText NOTIFY gpsChanged)
    Q_PROPERTY(QString hdopText READ hdopText NOTIFY gpsChanged)
    // Volledige satellietenlijst als QVariantList van QVariantMap
    // {svid,elevationDeg,azimuthDeg,cno,usedInFix,unhealthy} — voor de
    // skyplot (pagina 2) en het balkjesdiagram op de GPS-fix-pagina (4).
    Q_PROPERTY(QVariantList satellites READ satellites NOTIFY gpsChanged)
    // Waarnemerspositie (NAV-POSLLH), voor de sterrenbeelden-overlay op de
    // skyplot-pagina — RA/Dec -> Alt/Az vereist de echte breedte-/lengtegraad.
    Q_PROPERTY(bool hasGpsPosition READ hasGpsPosition NOTIFY gpsChanged)
    Q_PROPERTY(double gpsLatitude READ gpsLatitude NOTIFY gpsChanged)
    Q_PROPERTY(double gpsLongitude READ gpsLongitude NOTIFY gpsChanged)

    // Positie-deviatie-track (Skyplot-pagina, op verzoek 10-12-2026): de
    // laatste kPositionDeviationHistoryCap ECEF-posities, uitgedrukt als
    // lokale Oost/Noord-offset in METER t.o.v. de MEEST RECENTE positie —
    // dus geen vast referentiepunt (zoals het Survey-In-gemiddelde), het
    // spoor "schuift" bij elke nieuwe fix opnieuw mee t.o.v. dat nieuwste
    // punt. Lijst van {e, n} (beide double, meter), oudste eerst. QML bepaalt
    // zelf de auto-schaal (grootste afstand in de lijst, met een
    // praktische ondergrens) — zie updatePositionDeviationTrack() in de .cpp
    // en SkyplotPage.qml voor de rendering.
    Q_PROPERTY(QVariantList positionDeviationTrack READ positionDeviationTrack NOTIFY positionDeviationTrackChanged)

    // Time Mode Survey-In-voortgang (UBX-NAV-SVIN) — start automatisch
    // zodra --gps opgegeven is (zie main.cpp/TimeModeSupervisor.h). Blijft
    // op de "geen data"-staat staan zolang er nog geen Survey-In geweest is.
    Q_PROPERTY(bool surveyInActive READ surveyInActive NOTIFY surveyInChanged)
    Q_PROPERTY(bool surveyInValid READ surveyInValid NOTIFY surveyInChanged)
    Q_PROPERTY(QString surveyInDurationText READ surveyInDurationText NOTIFY surveyInChanged)
    Q_PROPERTY(QString surveyInAccuracyText READ surveyInAccuracyText NOTIFY surveyInChanged)
    Q_PROPERTY(int surveyInObservations READ surveyInObservations NOTIFY surveyInChanged)
    // Geschiedenis van de Survey-In-nauwkeurigheid (meter) voor de
    // trendpagina — {t, v}, zelfde vorm als accHistory/tempHistory. Gepusht
    // met een throttle (zie pushSurveyInAccHistoryPoint() in de .cpp) omdat
    // NAV-SVIN met ~1Hz binnenkomt en een Survey-In uren tot dagen duurt.
    // Wordt geleegd zodra de module's eigen duur-teller terugvalt (nieuwe
    // Survey-In gestart, bv. na --reset-survey-in of handmatig opnieuw
    // beginnen) — anders toont de grafiek een misleidende sprong tussen twee
    // losse pogingen.
    Q_PROPERTY(QVariantList surveyInAccHistory READ surveyInAccHistory NOTIFY surveyInAccHistoryChanged)

    // --- MCP3426 / lamp-/xtal-spanning — bekabeld en gekoppeld 18-08-2026 ---
    // CH1 = LAMP VOLTS (J1-pin 5), CH2 = CRYSTAL VOLTS MONITOR (J1-pin 9),
    // besloten 17-08-2026, zie de "Spanningsdelers"-sectie in de project-
    // brief. lampVoltageText()/xtalVoltageText() geven "—" terug totdat de
    // eerste voltageRead() binnen is (zie onAdcVoltage()).
    Q_PROPERTY(bool hasAdcData READ hasAdcData NOTIFY adcChanged)
    Q_PROPERTY(QString lampVoltageText READ lampVoltageText NOTIFY adcChanged)
    Q_PROPERTY(QString xtalVoltageText READ xtalVoltageText NOTIFY adcChanged)
    // Lange-termijn-veroudering-geschiedenis van de lampspanning, {t, v}
    // net als accHistory/tempHistory — maar bewust MAAR 1 punt/uur (zie
    // pushLampHistoryPoint()), want dit dient de trage lamp-veroudering-
    // trend (LampAgingPage.qml, zoombaar t/m 30 dagen/"Alles"), niet de
    // live spanning. Daarom ook GEEN 24u-tijd-cutoff zoals accHistory/
    // tempHistory (die zou de 30d/Alles-zoom-opties zinloos maken) — alleen
    // een ruime harde punten-cap.
    Q_PROPERTY(QVariantList lampHistory READ lampHistory NOTIFY adcChanged)

    // --- TSic 506F / "Base plate"-temperatuur -------------------------------
    // Empirisch gevalideerd op GPIO17 (18-08-2026, zie Tsic506Driver.h voor
    // de volledige bugfix-geschiedenis). tempText() geeft de kant-en-klare
    // weergavetekst terug (bv. "22.0°C", inclusief gradensymbool+C, zoals
    // afgesproken) i.p.v. een los double-property + QML-formattering, naar
    // analogie van lampVoltageText()/xtalVoltageText() hierboven.
    Q_PROPERTY(bool hasTsicData READ hasTsicData NOTIFY tsicChanged)
    Q_PROPERTY(QString tempText READ tempText NOTIFY tsicChanged)
    // Geschiedenis voor de temperatuur-trendpagina — zelfde {t, v}-vorm als
    // accHistory/lampHistory, maar bewust NIET op elke 10Hz-sample van de
    // sensor gepusht (dat zou de 24u/8000-punten-begrenzing binnen enkele
    // minuten vollopen) — zie pushTempHistoryPoint() in de .cpp voor de
    // throttle.
    Q_PROPERTY(QVariantList tempHistory READ tempHistory NOTIFY tempHistoryChanged)

    // --- BITE-lock-detect (LPRO-101 J1-pin 6) op GPIO27 ---------------------
    // Besloten 17-08-2026, bekabeld en gekoppeld 18-08-2026 (zie
    // BiteLockDriver.h). Vervangt de fix-type-tegel op het Overview-scherm
    // (fix-type blijft gewoon staan op de GPS-fix-pagina). biteLockText()
    // geeft de al-vertaalde UI-tekst terug — "Atomic lock" (LOW/locked) of
    // "Warm-up" (HIGH/unlocked), beide bevestigd door Wilfred 17-08-2026 —
    // zodat QML niet zelf hoeft te vertalen.
    Q_PROPERTY(bool hasBiteLockData READ hasBiteLockData NOTIFY biteLockChanged)
    Q_PROPERTY(QString biteLockText READ biteLockText NOTIFY biteLockChanged)

    // --- Nauwkeurigheid-geschiedenis (trendpagina 7) ------------------------
    // Lijst van {t: seconden-sinds-epoch (double), v: instantane Δf/f
    // (double), avg: lopend gemiddelde Δf/f sinds het begin van de huidige
    // ononderbroken "L"-periode (double, alleen aanwezig als er op dat
    // moment al een gemiddelde is — zie computeAccuracyAvgValue())}, gevuld
    // zodra er FLL-statusregels binnenkomen. Groeit vanaf het moment dat de
    // app start (geen persistente opslag — dus bij herstart begint de
    // geschiedenis opnieuw), begrensd op de laatste 24 uur. AccuracyTrend-
    // Page.qml plot de "avg"-reeks (niet "v") — die is niet gekwantiseerd
    // in stappen van 6,25e-9 zoals de rauwe instant-waarde, zie
    // computeAccuracyAvgValue() hieronder voor het waarom.
    Q_PROPERTY(QVariantList accHistory READ accHistory NOTIFY accHistoryChanged)
    Q_PROPERTY(double lockStartEpoch READ lockStartEpoch NOTIFY accHistoryChanged)

public:
    explicit GpsdoModel(QObject *parent = nullptr);

    void attachFllLink(FllLink *link);
    void attachGpsLink(GpsLink *link);
    void attachTsic506(Tsic506Driver *driver);
    void attachAdc(Mcp3426Adc *adc);
    void attachBiteLock(BiteLockDriver *driver);

    // Handmatig de alarm-latch wissen vanuit de UI (18-08-2026, op verzoek
    // van Wilfred — tik-functie op de ALARM LATCH-tegel, FLL-statuspagina).
    // Stuurt gewoon "A" naar de VE2ZAZ, exact hetzelfde commando dat
    // FllLink::beginAcquisitionPhase() ook al automatisch stuurt bij het
    // starten van de acquisitiefase (zie FllLink.cpp) — bevestigd tegen de
    // handleiding: "A" wist alleen de weergave-vlag, heeft geen effect op
    // de DAC/regellus zelf, dus dit is een puur cosmetische/informatieve
    // actie, geen risico voor de lock. Q_INVOKABLE zodat QML 'm rechtstreeks
    // kan aanroepen als gpsdoModel.clearFllAlarm(). Geen-op als er nog geen
    // FllLink gekoppeld is (bv. --fll niet opgegeven).
    Q_INVOKABLE void clearFllAlarm();

    // Persistentie voor lampHistory (18-08-2026, n.a.v. Wilfreds terechte
    // opmerking: 1 sample/uur heeft alleen zin als de geschiedenis een
    // herstart overleeft — anders fragmenteert de veroudering-trend bij
    // elke reboot/service-restart). Laadt bestaande punten uit een simpel
    // "epoch,volt"-CSV-bestand (indien aanwezig) in m_lampHistory, en zet
    // m_lastLampHistoryPushEpoch op het laatste geladen punt zodat de
    // 1x/uur-throttle gewoon doorloopt vanaf waar hij gebleven was i.p.v.
    // meteen een nieuw punt te pushen na het laden. Aanroepen VOOR
    // attachAdc()/adc.start(), zie main.cpp. Ontbrekend bestand is geen
    // fout — gewoon leeg beginnen (eerste run).
    void loadLampHistory(const QString &path);

    bool hasFllData() const { return m_fllStatus.valid; }
    QString lockState() const;
    QString lockLabel() const;
    QString lockSubText() const;
    QString dacHex() const;
    QString accuracyText() const;
    QString accuracyAvgText() const;
    QString freqReadoutHex() const;
    QString sampleCounterHex() const;
    QString accumDiffHex() const;
    QString holdoverHex() const;
    QString alarmText() const;
    QString rawFllLine() const { return m_rawFllLine; }

    bool hasGpsData() const { return m_gpsFix.valid; }
    int satsUsed() const { return m_gpsFix.numSatellites; }
    int satsVisible() const { return m_satellites.size(); }
    QString snrAvgText() const;
    QString fixTypeText() const;
    QString hdopText() const;
    QVariantList satellites() const;
    bool hasGpsPosition() const { return m_gpsFix.hasPosition; }
    double gpsLatitude() const { return m_gpsFix.latitudeDeg; }
    double gpsLongitude() const { return m_gpsFix.longitudeDeg; }
    QVariantList positionDeviationTrack() const { return m_positionDeviationTrack; }

    bool surveyInActive() const { return m_surveyIn.active; }
    bool surveyInValid() const { return m_surveyIn.valid; }
    QString surveyInDurationText() const;
    QString surveyInAccuracyText() const;
    int surveyInObservations() const { return static_cast<int>(m_surveyIn.observations); }
    QVariantList surveyInAccHistory() const { return m_surveyInAccHistory; }

    bool hasAdcData() const { return m_hasLampData || m_hasXtalData; }
    QString lampVoltageText() const;
    QString xtalVoltageText() const;
    QVariantList lampHistory() const { return m_lampHistory; }

    QVariantList accHistory() const { return m_accHistory; }
    double lockStartEpoch() const { return m_lockStartEpoch; }

    bool hasTsicData() const { return m_hasTsicData; }
    QString tempText() const;
    QVariantList tempHistory() const { return m_tempHistory; }

    bool hasBiteLockData() const { return m_hasBiteLockData; }
    QString biteLockText() const;

signals:
    void fllChanged();
    void gpsChanged();
    void surveyInChanged();
    void surveyInAccHistoryChanged();
    void positionDeviationTrackChanged();
    void adcChanged();
    void lockAcquired();
    void lockLost();
    void rawFllLineChanged();
    void accHistoryChanged();
    void tsicChanged();
    void tempHistoryChanged();
    void biteLockChanged();

private slots:
    void onFllStatus(const FllStatus &status);
    void onGpsFix(const GpsFix &fix);
    void onGpsSatellites(const QList<GpsSatellite> &satellites);
    void onSurveyIn(const SurveyInStatus &status);
    void onRawFllLine(const QByteArray &line);
    void onTsicTemperature(double celsius, quint16 rawValue);
    void onAdcVoltage(const QString &channelName, double voltage, qint16 rawCode);
    void onBiteLockChanged(bool locked);
    void onTsicScheduleTick();
    void onTsicListenTimeout();

private:
    double computeAccuracyValue() const; // Δf/f als kommagetal, uit m_fllStatus
    double computeAccuracyAvgValue() const; // lopend gemiddelde sinds huidige L-periode
    void pushAccHistoryPoint();
    void pushSurveyInAccHistoryPoint(double epoch, double accuracyM);
    void updatePositionDeviationTrack(double latDeg, double lonDeg);
    void pushTempHistoryPoint(double celsius);
    void pushLampHistoryPoint(double voltage);

    // Alleen bewaard om clearFllAlarm() de "A"-opdracht te kunnen laten
    // sturen — geen eigendom (GpsdoModel bezit deze pointer niet), en verder
    // puur read-only/vertaal-gebruik zoals de rest van deze klasse.
    FllLink *m_fllLink = nullptr;

    // Opportunistische TSic-sample-scheduler (03-09-2026, Wilfreds voorstel
    // n.a.v. de projectbrief-analyse: 631 pariteitsfouten/378-buiten-bereik
    // in 75s ZACwire-decodering met --fll+--gps actief, tegen 0 fouten in
    // 75s met alleen --tsic+--bite — de FLL-/GPS-seriële-RX-bursts zijn de
    // aannemelijke oorzaak, niet de sensor/bekabeling zelf). In plaats van
    // continu (10Hz) te luisteren en corrupte frames achteraf te filteren,
    // blijft Tsic506Driver normaal gepauzeerd (zie pause()/resume() in
    // Tsic506Driver.h) en probeert onTsicScheduleTick() alleen een meting
    // wanneer het al minstens kTsicQuietMarginS geleden is sinds de laatste
    // FLL- (rawLineReceived, ~1x/16s) of GPS-activiteit (fixUpdated, ~1Hz).
    // Wilfred noemde zelf dat 10Hz toch niet nodig is (grote thermische
    // massa bij de Rb-bron) — kTsicSampleIntervalS houdt de pogingen
    // sowieso al schaars, los van de quiet-check.
    Tsic506Driver *m_tsicDriver = nullptr; // geen eigendom, zie m_fllLink hierboven
    QTimer m_tsicScheduleTimer;
    bool m_tsicListening = false;
    // true zodra onTsicScheduleTick() de driver voor het eerst gepauzeerd
    // heeft — kan pas ná Tsic506Driver::start() (zie attachTsic506() in de
    // .cpp voor waarom dat niet meteen bij het koppelen kan gebeuren).
    bool m_tsicSchedulerPrimed = false;
    double m_lastFllActivityEpoch = 0.0;
    double m_lastGpsActivityEpoch = 0.0;
    static constexpr double kTsicSampleIntervalS = 2.0;   // hoe vaak een poging starten
    static constexpr double kTsicQuietMarginS = 0.15;     // rust vereist sinds laatste FLL/GPS-activiteit
    static constexpr int kTsicListenTimeoutMs = 400;       // opgeven en later opnieuw proberen als dit verstrijkt zonder geldige meting

    FllStatus m_fllStatus;
    GpsFix m_gpsFix;
    QList<GpsSatellite> m_satellites;

    // Ringbuffer van ECEF-posities (meter, omgerekend uit GpsFix::ecefXcm/
    // Ycm/Zcm) voor de positie-deviatie-track, oudste eerst. Zie
    // positionDeviationTrack()/updatePositionDeviationTrack() hierboven/
    // in de .cpp.
    struct EcefPointM { double xm, ym, zm; };
    QList<EcefPointM> m_ecefHistory;
    QVariantList m_positionDeviationTrack;
    static constexpr int kPositionDeviationHistoryCap = 200;
    SurveyInStatus m_surveyIn;
    QVariantList m_surveyInAccHistory;
    // Epoch (seconden) van het laatst gepushte surveyInAccHistory-punt —
    // throttle, zie pushSurveyInAccHistoryPoint() in de .cpp. 0 = nog nooit
    // gepusht.
    double m_lastSurveyInHistoryEpoch = 0.0;
    QString m_rawFllLine;

    // Lopend gemiddelde van computeAccuracyValue(), alleen opgebouwd tijdens
    // een ononderbroken "L"-periode (reset bij elke Unlocked/Holdover — zie
    // GpsdoModel.cpp voor het waarom). Puur software-matig, raakt de
    // FLL-averaging-mode (M01/M02) niet aan.
    double m_avgAccSum = 0.0;
    qint64 m_avgAccCount = 0;
    double m_avgAccWindowStartEpoch = 0.0;

    QVariantList m_accHistory;
    double m_lockStartEpoch = 0.0; // 0 = nog nooit gelockt sinds app-start

    bool m_hasLampData = false;
    double m_lampVoltage = 0.0;
    bool m_hasXtalData = false;
    double m_xtalVoltage = 0.0;
    QVariantList m_lampHistory;
    // Epoch (seconden) van het laatst GEPUSHTE lampHistory-punt — throttle
    // voor pushLampHistoryPoint() (1x/uur, zie .cpp). 0 = nog nooit gepusht.
    double m_lastLampHistoryPushEpoch = 0.0;
    // Bestandspad voor lampHistory-persistentie, gezet door loadLampHistory().
    // Leeg = geen persistentie (bv. als loadLampHistory() nooit aangeroepen
    // is) — pushLampHistoryPoint() slaat het wegschrijven dan gewoon over.
    QString m_lampHistoryFilePath;

    // Plausibiliteitsfilter tegen ZACwire-framing-fouten die de pariteitsbit
    // niet vangt (zie onTsicTemperature() in de .cpp voor de volledige
    // toelichting/bronnen). Ruim boven wat de "Base plate"-temperatuur
    // (thermische massa: de LPRO-101-behuizing) in werkelijkheid ooit zou
    // kunnen doen, dus raakt normale, langzame drift niet.
    static constexpr double kMaxTempChangeRateCPerSec = 3.0;

    // Ondergrens voor dt in de sprong-snelheidsberekening (zie
    // onTsicTemperature() in de .cpp): temperatureRead() komt binnen via
    // een queued cross-thread-verbinding (pigpio-callbackthread -> GUI-
    // thread). Als de GUI-thread even vastzit (bv. door QML-rendering),
    // worden meerdere al lang geleden verzonden signalen gebundeld
    // afgeleverd — met maar een paar ms tussen de slot-aanroepen, terwijl
    // de onderliggende metingen in werkelijkheid ~100ms (10Hz) uit elkaar
    // lagen. Zonder ondergrens levert dat een kunstmatig piepklein dt op,
    // wat een volkomen normale sprong toch over kMaxTempChangeRateCPerSec
    // heen duwt — empirisch waargenomen (03-09-2026): een sprong van
    // 24.88°C naar 24.91°C werd afgekeurd omdat dt maar 0.002s was. Ruim
    // onder de nominale 100ms-sample-interval, zodat echte back-to-back
    // metingen niet geraakt worden.
    static constexpr double kMinTempSampleIntervalS = 0.05;

    // Noodrem tegen een permanent vastzittende foute baseline (zie
    // onTsicTemperature() in de .cpp): als m_lastTempC ooit zelf een
    // corrupte-maar-toevallig-pariteitsgeldige waarde was (bv. tijdens een
    // EMI-uitbarsting), wordt elke daaropvolgende ECHTE meting tot in
    // lengte van dagen afgewezen — de sprong terug naar de werkelijke
    // temperatuur is zelf ook "te snel". Waargenomen op echte hardware
    // (03-09-2026): display bleef op -10°C hangen tot een herstart. Na dit
    // aantal opeenvolgende afwijzingen wordt de eerstvolgende meting
    // ongeacht sprongsnelheid geaccepteerd als nieuwe baseline, zodat een
    // herstart niet meer de enige uitweg is.
    static constexpr int kMaxTsicRejectStreak = 5;

    bool m_hasTsicData = false;
    // Aantal opeenvolgende door het plausibiliteitsfilter afgewezen
    // metingen sinds de laatst geaccepteerde — zie kMaxTsicRejectStreak.
    int m_tsicRejectStreak = 0;
    // m_lastTempC is per constructie altijd de laatst GEACCEPTEERDE waarde
    // (zie onTsicTemperature()'s plausibiliteitsfilter in de .cpp) — een
    // verworpen sample overschrijft 'm nooit, dus dit dient meteen ook als
    // referentiewaarde voor de volgende sprong-check, zonder apart veld.
    double m_lastTempC = 0.0;
    // Epoch (seconden) van de laatst GEACCEPTEERDE temperatuursample —
    // referentie-tijdstip voor de sprong-snelheid (°C/s) in het
    // plausibiliteitsfilter, zie onTsicTemperature() in de .cpp.
    // 0 = nog geen enkele sample geaccepteerd.
    double m_lastTempAcceptEpoch = 0.0;
    QVariantList m_tempHistory;
    // Epoch (seconden) van de laatst GEPUSHTE tempHistory-punt — throttle
    // voor pushTempHistoryPoint(), zie .cpp. 0 = nog nooit gepusht.
    double m_lastTempHistoryPushEpoch = 0.0;

    bool m_hasBiteLockData = false;
    bool m_biteLocked = false; // true = LOW = locked ("Atomic lock"), false = HIGH = "Warm-up"
};
