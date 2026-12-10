// GpsdoModel.cpp
//
// Zie GpsdoModel.h voor het waarom van de aanpak. Deze file bevat alleen
// "vertaal"-logica (ruwe FllStatus/GpsFix/GpsSatellite -> weergave-strings
// en -lijsten), geen I/O.

#include "GpsdoModel.h"

#include <QtMath>
#include <QDateTime>
#include <QFile>
#include <QTextStream>
#include <QFileInfo>
#include <QDir>
#include <QDebug>
#include <algorithm>
#include <cmath>

GpsdoModel::GpsdoModel(QObject *parent) : QObject(parent) {
}

void GpsdoModel::attachFllLink(FllLink *link) {
    m_fllLink = link; // zie clearFllAlarm()
    connect(link, &FllLink::statusUpdated, this, &GpsdoModel::onFllStatus);
    connect(link, &FllLink::lockAcquired, this, &GpsdoModel::lockAcquired);
    connect(link, &FllLink::lockLost, this, &GpsdoModel::lockLost);
    connect(link, &FllLink::rawLineReceived, this, &GpsdoModel::onRawFllLine);
}

void GpsdoModel::clearFllAlarm() {
    if (!m_fllLink)
        return;
    // Zie de toelichting bij de declaratie in GpsdoModel.h: "A" wist alleen
    // de weergave-vlag op de VE2ZAZ, geen effect op DAC/regellus.
    m_fllLink->sendCommand(QStringLiteral("A"));
    qInfo().noquote() << "Alarm latch handmatig gewist via UI ('A' naar VE2ZAZ gestuurd).";

    // Optimistische UI-update (24-08-2026, op verzoek van Wilfred: "als je
    // dan netjes het alarm reset, doe dat dan ook op het display"). Zonder
    // dit bleef ALARM LATCH tot de eerstvolgende 16s-statusregel nog de
    // oude waarde tonen — de flash-animatie op DataTile.qml laat al zien
    // dát er getikt is, maar niet dat het alarm ook echt weg is. '.' is
    // dezelfde sentinel die de VE2ZAZ zelf gebruikt voor "geen alarm" (zie
    // alarmText() hieronder), dus dit toont precies dezelfde tekst als een
    // echte "geen alarm"-statusregel zou geven. Puur optimistisch: de
    // eerstvolgende echte statusregel overschrijft dit toch weer met de
    // werkelijke waarde, dus als het alarm onverhoopt blijft staan (bv.
    // een nieuwe fout tussen de tik en die volgende regel) corrigeert het
    // zichzelf vanzelf binnen 16s.
    if (m_fllStatus.valid) {
        m_fllStatus.alarmLatch = QLatin1Char('.');
        emit fllChanged();
    }
}

void GpsdoModel::attachGpsLink(GpsLink *link) {
    connect(link, &GpsLink::fixUpdated, this, &GpsdoModel::onGpsFix);
    connect(link, &GpsLink::satellitesUpdated, this, &GpsdoModel::onGpsSatellites);
    connect(link, &GpsLink::surveyInUpdated, this, &GpsdoModel::onSurveyIn);
}

void GpsdoModel::attachTsic506(Tsic506Driver *driver) {
    m_tsicDriver = driver; // zie de scheduler-toelichting bij m_tsicDriver in de .h
    connect(driver, &Tsic506Driver::temperatureRead, this, &GpsdoModel::onTsicTemperature);

    // GEEN pause() hier: attachTsic506() wordt in main.cpp vóór
    // tsicDriver.start() aangeroepen, dus pause() zou hier nog een no-op
    // zijn (m_pigpioReady staat pas na start() op true) — zie de eerste-
    // tick-afhandeling in onTsicScheduleTick() voor waar het "begin
    // gepauzeerd"-moment daadwerkelijk gebeurt, onafhankelijk van die
    // aanroepvolgorde.
    connect(&m_tsicScheduleTimer, &QTimer::timeout, this, &GpsdoModel::onTsicScheduleTick);
    m_tsicScheduleTimer.start(100);
}

void GpsdoModel::attachAdc(Mcp3426Adc *adc) {
    connect(adc, &Mcp3426Adc::voltageRead, this, &GpsdoModel::onAdcVoltage);
}

void GpsdoModel::attachBiteLock(BiteLockDriver *driver) {
    connect(driver, &BiteLockDriver::lockChanged, this, &GpsdoModel::onBiteLockChanged);
}

// Zie de toelichting bij de declaratie in GpsdoModel.h. Simpel CSV-formaat
// ("epoch,volt" per regel) i.p.v. iets zwaarders (SQLite/JSON) — bij 1
// punt/uur is dit hooguit een paar honderd KB per jaar, en een platte
// append-only tekstfile is triviaal te inspecteren/plotten met externe
// tools (Excel/gnuplot) mocht dat ooit nuttig zijn.
void GpsdoModel::loadLampHistory(const QString &path) {
    m_lampHistoryFilePath = path;

    QFile file(path);
    if (!file.exists()) {
        // Eerste run, of pad expres nog niet aangemaakt — geen fout, gewoon
        // leeg beginnen. Het bestand wordt vanzelf aangemaakt bij het eerste
        // gepushte punt (zie pushLampHistoryPoint()).
        return;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning().noquote() << QStringLiteral("lampHistory: kon %1 niet openen om te lezen, begin leeg.").arg(path);
        return;
    }

    QTextStream in(&file);
    QVariantList loaded;
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QStringList parts = line.split(QLatin1Char(','));
        if (parts.size() != 2)
            continue; // corrupte/onverwachte regel, gewoon overslaan i.p.v. hele lading te laten falen
        bool tOk = false, vOk = false;
        const double t = parts.at(0).toDouble(&tOk);
        const double v = parts.at(1).toDouble(&vOk);
        if (!tOk || !vOk)
            continue;

        QVariantMap point;
        point.insert(QStringLiteral("t"), t);
        point.insert(QStringLiteral("v"), v);
        loaded.append(point);
    }
    file.close();

    // Zelfde harde cap als pushLampHistoryPoint() — als het bestand ooit
    // groter is dan de cap (bv. handmatig aangevuld), alleen de nieuwste
    // punten behouden.
    while (loaded.size() > 20000)
        loaded.removeFirst();

    m_lampHistory = loaded;

    // Throttle laten doorlopen vanaf het laatst geladen punt i.p.v. na het
    // laden meteen weer een nieuw punt te pushen bij de eerstvolgende ADC-
    // sample (zou een kunstmatig dicht-op-elkaar punt geven t.o.v. de
    // 1x/uur-bedoeling).
    if (!m_lampHistory.isEmpty()) {
        m_lastLampHistoryPushEpoch = m_lampHistory.constLast().toMap().value(QStringLiteral("t")).toDouble();
    }

    qInfo().noquote() << QStringLiteral("lampHistory: %1 bestaand(e) punt(en) geladen uit %2.")
                              .arg(m_lampHistory.size())
                              .arg(path);
}

void GpsdoModel::onFllStatus(const FllStatus &status) {
    m_fllStatus = status;
    emit fllChanged();

    if (status.valid) {
        // Eerste keer dat we "L" zien sinds het starten van de app: dit is
        // het ankerpunt voor de "sinds lock"-uitlezing op de
        // nauwkeurigheid-trendpagina. Geen persistente opslag, dus na een
        // herstart begint dit gewoon opnieuw — eerlijker dan doen alsof we
        // weten wanneer het écht gelockt is (dat kan al veel eerder zijn
        // geweest, vóór deze app draaide).
        if (status.state == QLatin1Char('L') && m_lockStartEpoch == 0.0) {
            m_lockStartEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
        }

        // Lopend gemiddelde, ALLEEN over samples tijdens een ononderbroken
        // "L"-periode — zie computeAccuracyAvgValue()/accuracyAvgText()
        // hieronder voor het waarom (middelt kwantisatieruis weg, maar is
        // zinloos tijdens Unlocked/Holdover, dus dan resetten i.p.v. door-
        // middelen met acquisitie-ruis). Bewust VOOR pushAccHistoryPoint()
        // bijgewerkt, zodat het "avg"-veld van het zo-meteen gepushte punt
        // deze sample al meetelt i.p.v. een sample achterloopt.
        //
        // Bugfix (18-08-2026, gemeld door Wilfred: "spikes van de
        // holdover" in de nauwkeurigheid-trendgrafiek). `pushAccHistoryPoint()`
        // stond hieronder ONVOORWAARDELIJK voor elke geldige statusregel,
        // dus ook tijdens Unlocked/Holdover — die punten kregen dan wel geen
        // "avg"-veld (avgHistoryPoints() in AccuracyTrendPage.qml filtert
        // die er terecht uit voor de grafieklijn zelf), MAAR de rauwe "v"
        // van diezelfde punten werd nog wél meegeteld door de
        // "GEM. IN VENSTER"/"SINDS LOCK"/"NU (16S)"-uitlezingen bovenaan de
        // pagina (`avgInWindow()`/`avgSinceLock()`/`latestValue()` in
        // AccuracyTrendPage.qml lezen gewoon `.v` van ALLE punten in hun
        // venster, zonder op een "avg"-veld te filteren) — vandaar de
        // storende sprongen. Gefixt door hier simpelweg helemaal geen punt
        // meer te pushen buiten een "L"-periode, i.p.v. per-uitlezing te
        // gaan filteren op meerdere plekken in QML.
        if (status.state == QLatin1Char('L')) {
            if (m_avgAccCount == 0)
                m_avgAccWindowStartEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
            m_avgAccSum += computeAccuracyValue();
            ++m_avgAccCount;
            pushAccHistoryPoint();
        } else {
            m_avgAccSum = 0.0;
            m_avgAccCount = 0;
            m_avgAccWindowStartEpoch = 0.0;
        }
    }
}

void GpsdoModel::onGpsFix(const GpsFix &fix) {
    // Tevens de activiteitsreferentie voor de TSic-sample-scheduler (zie
    // m_lastGpsActivityEpoch in de .h) — fixUpdated vuurt aan het eind van
    // elke ~1Hz GPS-NAV-cyclus, dus dit markeert "net een seriële burst
    // gehad" zodat onTsicScheduleTick() daar even bij vandaan blijft.
    m_lastGpsActivityEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    m_gpsFix = fix;
    emit gpsChanged();

    // Positie-deviatie-track (Skyplot-overlay) — alleen zinvol met zowel een
    // ECEF-positie (NAV-SOL) als lat/lon (NAV-POSLLH, nodig als referentie-
    // hoek voor de Oost/Noord-rotatie hieronder).
    if (fix.hasEcef && fix.hasPosition) {
        m_ecefHistory.append({fix.ecefXcm / 100.0, fix.ecefYcm / 100.0, fix.ecefZcm / 100.0});
        while (m_ecefHistory.size() > kPositionDeviationHistoryCap)
            m_ecefHistory.removeFirst();
        updatePositionDeviationTrack(fix.latitudeDeg, fix.longitudeDeg);
    }
}

// Herberekent positionDeviationTrack: elk punt in m_ecefHistory uitgedrukt
// als lokale Oost/Noord-offset (meter) t.o.v. het ALLERLAATSTE punt (dus
// niet t.o.v. een vast gemiddelde) — op verzoek 10-12-2026: "het referentie
// punt is de laatst binnengekomen positie, de rest van het spoor wordt
// steeds verplaatst". Standaard ECEF->lokaal-ENU-rotatie met de breedte-/
// lengtegraad van het referentiepunt zelf (rotatiehoek verandert per
// definitie verwaarloosbaar tussen opeenvolgende fixes op deze schaal, dus
// één rotatiematrix voor de hele buffer volstaat).
void GpsdoModel::updatePositionDeviationTrack(double latDeg, double lonDeg) {
    if (m_ecefHistory.isEmpty()) {
        m_positionDeviationTrack.clear();
        emit positionDeviationTrackChanged();
        return;
    }

    const EcefPointM &ref = m_ecefHistory.constLast();
    const double latRad = qDegreesToRadians(latDeg);
    const double lonRad = qDegreesToRadians(lonDeg);
    const double sinLat = std::sin(latRad), cosLat = std::cos(latRad);
    const double sinLon = std::sin(lonRad), cosLon = std::cos(lonRad);

    QVariantList track;
    track.reserve(m_ecefHistory.size());
    for (const EcefPointM &p : m_ecefHistory) {
        const double dx = p.xm - ref.xm;
        const double dy = p.ym - ref.ym;
        const double dz = p.zm - ref.zm;
        const double east = -sinLon * dx + cosLon * dy;
        const double north = -sinLat * cosLon * dx - sinLat * sinLon * dy + cosLat * dz;
        QVariantMap pt;
        pt.insert(QStringLiteral("e"), east);
        pt.insert(QStringLiteral("n"), north);
        track.append(pt);
    }
    m_positionDeviationTrack = track;
    emit positionDeviationTrackChanged();
}

void GpsdoModel::onGpsSatellites(const QList<GpsSatellite> &satellites) {
    m_satellites = satellites;
    emit gpsChanged();
}

void GpsdoModel::onSurveyIn(const SurveyInStatus &status) {
    const quint32 previousDuration = m_surveyIn.durationSec;
    m_surveyIn = status;
    emit surveyInChanged();

    if (status.durationSec < previousDuration) {
        // De module's eigen duur-teller is teruggevallen -- dit is een
        // NIEUWE Survey-In (bv. na --reset-survey-in of een handmatige
        // herstart), niet een voortzetting. Oude geschiedenis hoort daar
        // niet meer bij: anders toont de grafiek een misleidende sprong
        // tussen twee losse pogingen (bv. een slechte-antenne-periode
        // gevolgd door een verse start met een andere antenne).
        m_surveyInAccHistory.clear();
        m_lastSurveyInHistoryEpoch = 0.0;
        emit surveyInAccHistoryChanged();
    }

    if (status.active || status.valid) {
        const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
        // NAV-SVIN komt ~1x/seconde binnen; dat zou bij een meerdere-uren-
        // tot-dagen-durende Survey-In al snel tienduizenden punten geven.
        // 1 punt per 30s is ruim genoeg voor een trend over uren/dagen.
        if (m_lastSurveyInHistoryEpoch <= 0.0 || epoch - m_lastSurveyInHistoryEpoch >= 30.0) {
            const double accuracyM = std::sqrt(static_cast<double>(status.meanVarMm2)) / 1000.0;
            pushSurveyInAccHistoryPoint(epoch, accuracyM);
            m_lastSurveyInHistoryEpoch = epoch;
        }
    }
}

void GpsdoModel::onRawFllLine(const QByteArray &line) {
    // Activiteitsreferentie voor de TSic-sample-scheduler, zie onGpsFix()
    // hierboven — FLL stuurt maar ~1x/16s, maar diezelfde marge geldt.
    m_lastFllActivityEpoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    m_rawFllLine = QString::fromLatin1(line).trimmed();
    emit rawFllLineChanged();
}

// TSic-sample-scheduler (03-09-2026): zie de toelichting bij m_tsicDriver
// e.a. in de .h. Draait op een timer i.p.v. continu te luisteren — probeert
// alleen te resume()n als er al kTsicSampleIntervalS verstreken is sinds de
// laatst geaccepteerde meting (of er nog nooit een was) EN het minstens
// kTsicQuietMarginS geleden is sinds de laatste FLL/GPS-seriële-activiteit.
void GpsdoModel::onTsicScheduleTick() {
    if (!m_tsicDriver || m_tsicListening)
        return;

    // Eerste tick ná Tsic506Driver::start(): de driver luistert op dit punt
    // nog continu (start() registreert de callback direct, zie
    // attachTsic506() hierboven voor waarom pause() daar nog niet kon).
    // Pauzeer 'm hier voor het eerst en wacht op de eerstvolgende tick om
    // daadwerkelijk een poging te wagen — voorkomt dat deze tick zowel
    // pauzeert als meteen weer resume()t.
    if (!m_tsicSchedulerPrimed) {
        m_tsicSchedulerPrimed = true;
        m_tsicDriver->pause();
        return;
    }

    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    if (m_hasTsicData && (epoch - m_lastTempAcceptEpoch) < kTsicSampleIntervalS)
        return;
    if ((epoch - m_lastFllActivityEpoch) < kTsicQuietMarginS)
        return;
    if ((epoch - m_lastGpsActivityEpoch) < kTsicQuietMarginS)
        return;

    m_tsicListening = true;
    m_tsicDriver->resume();
    QTimer::singleShot(kTsicListenTimeoutMs, this, &GpsdoModel::onTsicListenTimeout);
}

// Vuurt kTsicListenTimeoutMs na elke resume()-poging. Als er in die tijd
// een geldige meting is geaccepteerd, heeft onTsicTemperature() m_tsic-
// Listening al op false gezet en pause() al aangeroepen — dan is dit een
// no-op. Anders: geef deze poging op (bv. de quiet-window bleek toch niet
// quiet genoeg), pauzeer, en probeer het bij de volgende tick opnieuw.
void GpsdoModel::onTsicListenTimeout() {
    if (!m_tsicListening)
        return;
    m_tsicListening = false;
    if (m_tsicDriver)
        m_tsicDriver->pause();
}

// Bugfix (24-08-2026, gemeld door Wilfred: een uitlezing van -3,5°C, "dat is
// absoluut onmogelijk" op kamertemperatuur). Onderzocht met bronnen erbij
// (IST AG's officiële ZACwire-appnote, en de referentie-implementaties
// grillbaer/python-tsic en lebuni/ZACwire-Library — zie de projectbrief voor
// de volledige vergelijking): de bit-drempel (1,0×Tstrobe, sinds de vorige
// bugfix), de pakket-samenstelling (hoge_byte*256+lage_byte) en de
// TSic-506-formule ((ruw/2047)*70-10) in Tsic506Driver.cpp bleken al exact
// overeen te komen met beide referenties — geen fout gevonden in de
// decodering zelf.
//
// De échte oorzaak: de pariteitscontrole in Tsic506Driver::onByteComplete()
// is een klassieke even-pariteitsbit, en IST AG's eigen appnote zegt daar
// expliciet over: "intended for use ... in a noisy environment" maar vangt
// per definitie alleen een ONEVEN aantal bitfouten in een byte — bij een
// (zeldzame, maar bij een niet-afgeschermde eendraadsverbinding vlak naast
// een 24V/1,7A Rb-fysicapakket beslist niet ondenkbare) storing die een EVEN
// aantal bits omklapt, glipt een compleet verkeerde-maar-toch-pariteits-
// geldige waarde er ongemerkt doorheen. lebuni's ZACwire-Library (een veel-
// gebruikte Arduino-referentie voor dezelfde sensorfamilie) lost exact dit
// probleem daarom NIET met een sterkere checksum op, maar met een
// plausibiliteits-/uitschieterfilter op basis van maximale sprongsnelheid
// (hun `maxChangeRate`, default 10°C/s: bij overschrijding wordt de vorige
// geaccepteerde waarde aangehouden i.p.v. de nieuwe). Dat patroon hier
// overgenomen: een baseplate-temperatuur bij een Rb-oscillator heeft een
// grote thermische massa en kan onmogelijk in een fractie van een seconde
// tientallen graden springen, dus zo'n sprong is zelf al een betrouwbaarder
// "dit frame is corrupt"-signaal dan de pariteitsbit alleen.
void GpsdoModel::onTsicTemperature(double celsius, quint16 /*rawValue*/) {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;

    if (m_hasTsicData) {
        // Ondergrens op dt (zie kMinTempSampleIntervalS in de .h): voorkomt
        // dat gebundeld/vertraagd afgeleverde queued signalen (GUI-thread
        // even bezig met QML-rendering) een kunstmatig piepklein dt geven,
        // wat anders een volkomen normale sprong onterecht zou afkeuren.
        const double dt = std::max(epoch - m_lastTempAcceptEpoch, kMinTempSampleIntervalS);
        const double rate = std::abs(celsius - m_lastTempC) / dt;
        if (rate > kMaxTempChangeRateCPerSec && m_tsicRejectStreak < kMaxTsicRejectStreak) {
            ++m_tsicRejectStreak;
            qWarning().noquote() << QStringLiteral(
                "TSic 506F: implausibele sprong genegeerd (%1°C -> %2°C in "
                "%3s = %4°C/s, grens %5°C/s, %6/%7 op rij) — waarschijnlijk "
                "een ZACwire-framing-fout die de pariteitsbit niet ving. "
                "Laatste geaccepteerde waarde blijft op het display staan.")
                .arg(m_lastTempC, 0, 'f', 2)
                .arg(celsius, 0, 'f', 2)
                .arg(dt, 0, 'f', 3)
                .arg(rate, 0, 'f', 2)
                .arg(kMaxTempChangeRateCPerSec, 0, 'f', 1)
                .arg(m_tsicRejectStreak)
                .arg(kMaxTsicRejectStreak);
            return; // laatste geaccepteerde waarde/tijdstip blijven ongewijzigd
        }
        if (m_tsicRejectStreak >= kMaxTsicRejectStreak) {
            qWarning().noquote() << QStringLiteral(
                "TSic 506F: %1 sprongen op rij genegeerd — baseline was "
                "waarschijnlijk zelf corrupt, %2°C geaccepteerd als nieuwe "
                "referentie ondanks sprongsnelheid.")
                .arg(m_tsicRejectStreak)
                .arg(celsius, 0, 'f', 2);
        }
    }

    m_tsicRejectStreak = 0;
    m_hasTsicData = true;
    m_lastTempC = celsius;
    m_lastTempAcceptEpoch = epoch;
    qInfo().noquote() << QStringLiteral("TSic 506F: %1°C geaccepteerd.").arg(celsius, 0, 'f', 2);
    emit tsicChanged();
    pushTempHistoryPoint(celsius);

    // Scheduler (zie onTsicScheduleTick()): deze poging is geslaagd, meteen
    // weer pauzeren i.p.v. te wachten op de kTsicListenTimeoutMs-watchdog —
    // hoe korter het luistervenster, hoe kleiner de kans om alsnog een
    // FLL-/GPS-burst te raken.
    if (m_tsicListening) {
        m_tsicListening = false;
        if (m_tsicDriver)
            m_tsicDriver->pause();
    }
}

// channelName is "lamp" of "xtal" — zie de ChannelConfig::name-toewijzing
// in main.cpp (attachAdc()-aanroeper), analoog aan hoe main_test_cli.cpp
// dat al langer standalone deed.
void GpsdoModel::onAdcVoltage(const QString &channelName, double voltage, qint16 /*rawCode*/) {
    if (channelName == QLatin1String("lamp")) {
        m_hasLampData = true;
        m_lampVoltage = voltage;
        pushLampHistoryPoint(voltage);
    } else if (channelName == QLatin1String("xtal")) {
        m_hasXtalData = true;
        m_xtalVoltage = voltage;
    }
    emit adcChanged();
}

void GpsdoModel::onBiteLockChanged(bool locked) {
    m_hasBiteLockData = true;
    m_biteLocked = locked;
    emit biteLockChanged();
}

// --- VE2ZAZ / FllLink -------------------------------------------------

QString GpsdoModel::lockState() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QString(m_fllStatus.state);
}

QString GpsdoModel::lockLabel() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("GEEN DATA");
    switch (m_fllStatus.state.toLatin1()) {
    case 'L': return QStringLiteral("LOCKED");
    case 'U': return QStringLiteral("UNLOCKED");
    case 'H': return QStringLiteral("HOLDOVER");
    case 'D': return QStringLiteral("DISABLED");
    default:  return QStringLiteral("ONBEKEND");
    }
}

QString GpsdoModel::lockSubText() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("Wachten op verbinding met VE2ZAZ...");
    switch (m_fllStatus.state.toLatin1()) {
    case 'L': return QStringLiteral("Frequentie gestabiliseerd op GPS-referentie");
    case 'U': return QStringLiteral("Acquisitie bezig — nog geen lock");
    case 'H': return QStringLiteral("GPS-signaal verloren — houdt laatste DAC-waarde vast");
    case 'D': return QStringLiteral("FLL-regeling uitgeschakeld");
    default:  return QStringLiteral("Onbekende status");
    }
}

QString GpsdoModel::dacHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.dacValue, 4, 16, QLatin1Char('0')).toUpper();
}

double GpsdoModel::computeAccuracyValue() const {
    if (!m_fllStatus.valid)
        return 0.0;
    // freqReadout is nominaal 0x6800 (=160.000.000 pulsen/16s bij 10MHz).
    // Verschil t.o.v. dat nulpunt, als signed 16-bit interpreteren i.v.m.
    // wraparound rond de nominale waarde.
    const qint16 raw = static_cast<qint16>(static_cast<quint16>(m_fllStatus.freqReadout - 0x6800));
    const double deltaFHz = raw / 16.0;      // 1 LSB = 1/16 Hz
    return deltaFHz / 1.0e7;                 // f_nominaal = 10 MHz
}

QString GpsdoModel::accuracyText() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    const double deltaFOverF = computeAccuracyValue();
    const double deltaFHz = deltaFOverF * 1.0e7;
    return QStringLiteral("%1%2 (%3 Hz)")
        .arg(deltaFOverF >= 0 ? QStringLiteral("+") : QString())
        .arg(deltaFOverF, 0, 'e', 2)
        .arg(deltaFHz, 0, 'f', 3);
}

double GpsdoModel::computeAccuracyAvgValue() const {
    if (m_avgAccCount == 0)
        return 0.0;
    return m_avgAccSum / static_cast<double>(m_avgAccCount);
}

// Softwarematig lopend gemiddelde van dezelfde Δf/f-waarde als
// accuracyText(), opgebouwd sinds het begin van de huidige ononderbroken
// "L"-periode. Doel: computeAccuracyValue() is gekwantiseerd in stappen van
// 6,25e-9 (1 LSB van de 16-bit freq.-teller over 16s) — een enkele sample
// kan dus nooit fijner tonen dan dat, en pendelt vaak gewoon tussen 0 en
// ±1 LSB. Door veel van die samples te middelen (klassieke oversampling,
// zelfde principe als een gedithered ADC) verdwijnt die kwantisatiestap
// geleidelijk uit het gemiddelde, en kan de uitlezing na lang genoeg
// middelen (orde grootte uren) dieper dan 1e-9/1e-10 gaan — begrensd door
// de werkelijke ruis van de Rb-bron zelf, niet meer door deze rekenkundige
// vloer. Bewust GEEN wijziging aan de FLL-averaging-mode (M01/M02) — dat
// zou de acquisitie/lock-strategie raken (zie FllLink), dit is puur een
// weergave-berekening op de al binnenkomende statuslijnen.
QString GpsdoModel::accuracyAvgText() const {
    if (m_avgAccCount == 0)
        return QStringLiteral("wacht op ononderbroken lock");

    const double avg = computeAccuracyAvgValue();
    const double windowSec = QDateTime::currentMSecsSinceEpoch() / 1000.0 - m_avgAccWindowStartEpoch;

    QString windowText;
    if (windowSec < 90.0) {
        windowText = QStringLiteral("%1s").arg(qRound(windowSec));
    } else if (windowSec < 3600.0) {
        windowText = QStringLiteral("%1m").arg(qRound(windowSec / 60.0));
    } else {
        const int hours = static_cast<int>(windowSec / 3600.0);
        const int mins = qRound(std::fmod(windowSec, 3600.0) / 60.0);
        windowText = QStringLiteral("%1u%2m").arg(hours).arg(mins, 2, 10, QLatin1Char('0'));
    }

    return QStringLiteral("%1 (%2x): %3%4")
        .arg(windowText)
        .arg(m_avgAccCount)
        .arg(avg >= 0 ? QStringLiteral("+") : QString())
        .arg(avg, 0, 'e', 3);
}

QString GpsdoModel::freqReadoutHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.freqReadout, 4, 16, QLatin1Char('0')).toUpper();
}

QString GpsdoModel::sampleCounterHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.sampleCounter, 4, 16, QLatin1Char('0')).toUpper();
}

QString GpsdoModel::accumDiffHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    const qint16 v = m_fllStatus.accumFreqDiff;
    const quint16 mag = static_cast<quint16>(v < 0 ? -v : v);
    const QString sign = v < 0 ? QStringLiteral("-") : QStringLiteral("+");
    const QString hex = QStringLiteral("%1").arg(mag, 4, 16, QLatin1Char('0')).toUpper();
    return sign + QStringLiteral("0x") + hex;
}

QString GpsdoModel::holdoverHex() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    return QStringLiteral("0x%1").arg(m_fllStatus.holdoverCounter, 4, 16, QLatin1Char('0')).toUpper();
}

QString GpsdoModel::alarmText() const {
    if (!m_fllStatus.valid)
        return QStringLiteral("—");
    if (m_fllStatus.alarmLatch == QLatin1Char('.'))
        return QStringLiteral("Geen alarm");
    return QString(m_fllStatus.alarmLatch);
}

void GpsdoModel::pushAccHistoryPoint() {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;

    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), computeAccuracyValue());
    // Lopend gemiddelde op dit moment (zie computeAccuracyAvgValue()) —
    // alleen aanwezig tijdens een ononderbroken "L"-periode, want buiten
    // lock is er geen zinnig gemiddelde. AccuracyTrendPage.qml plot deze
    // reeks i.p.v. de rauwe/gekwantiseerde "v"-reeks hierboven.
    //
    // Bugfix (24-08-2026, gemeld door Wilfred: een exact "0.00" gemiddelde
    // "ziet er ook uit als spikes"). AccuracyTrendPage.qml's TrendChart
    // tekent op een logaritmische Y-as (yFracLog() in TrendChart.qml) en
    // klemt |v| daarvoor altijd op z'n minimum yMinLog (1e-11) — logisch,
    // want log(0) bestaat niet. Voor een écht 0,0 gemiddelde (met name
    // vroeg in een lock-periode heel gewoon: bij weinig samples is de kans
    // groot dat de som van de gekwantiseerde instant-waarden toevallig
    // precies op nul uitkomt) betekent dat: het punt wordt op de bodem van
    // de grafiek getekend, wat middenin een verder vloeiend dalende reeks
    // als een storende duik/piek oogt — hetzelfde symptoom als de eerdere
    // holdover-spikes, alleen nu veroorzaakt door de log-schaal zelf i.p.v.
    // door niet-gelockte data. Gefixt door zo'n exact nul gemiddelde
    // simpelweg niet als "avg"-veld mee te geven — avgHistoryPoints() in
    // AccuracyTrendPage.qml filtert punten zonder "avg" toch al weg (zelfde
    // mechanisme als de vorige bugfix), dus de grafieklijn springt dan
    // gewoon over dit punt heen i.p.v. naar de bodem te duiken. Het lopend
    // gemiddelde zelf (m_avgAccSum/m_avgAccCount hierboven) blijft gewoon
    // meetellen — dit raakt alleen wat er in de grafiek terechtkomt.
    if (m_avgAccCount > 0) {
        const double avg = computeAccuracyAvgValue();
        if (avg != 0.0) {
            point.insert(QStringLiteral("avg"), avg);
        }
    }
    m_accHistory.append(point);

    // Begrens op de laatste 24 uur, met een harde backstop op het aantal
    // punten (defensief, mocht de systeemklok bv. door een NTP-sprong raar
    // springen).
    const double cutoff = epoch - 24.0 * 3600.0;
    while (!m_accHistory.isEmpty() &&
           m_accHistory.constFirst().toMap().value(QStringLiteral("t")).toDouble() < cutoff) {
        m_accHistory.removeFirst();
    }
    while (m_accHistory.size() > 8000) {
        m_accHistory.removeFirst();
    }

    emit accHistoryChanged();
}

void GpsdoModel::pushSurveyInAccHistoryPoint(double epoch, double accuracyM) {
    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), accuracyM);
    m_surveyInAccHistory.append(point);

    // Geen 24u-tijd-cutoff zoals accHistory (een Survey-In duurt zelf vaak
    // al rond de 24u of langer) -- de 30s-sample-afstand hierboven houdt
    // dit sowieso al klein (max. ~2880 punten per 24u), een harde cap is
    // alleen een defensieve backstop.
    while (m_surveyInAccHistory.size() > 8000)
        m_surveyInAccHistory.removeFirst();

    emit surveyInAccHistoryChanged();
}

// --- NEO-M8P / GpsLink ------------------------------------------------

QString GpsdoModel::snrAvgText() const {
    if (m_satellites.isEmpty())
        return QStringLiteral("—");

    int sum = 0;
    int count = 0;
    for (const auto &sat : m_satellites) {
        if (sat.usedInFix) {
            sum += sat.cno;
            ++count;
        }
    }
    if (count == 0)
        return QStringLiteral("—");

    const double avg = static_cast<double>(sum) / count;
    return QStringLiteral("%1 dBHz").arg(avg, 0, 'f', 0);
}

QString GpsdoModel::fixTypeText() const {
    if (!m_gpsFix.valid)
        return QStringLiteral("Geen data");
    if (!m_gpsFix.fixOk)
        return QStringLiteral("Geen fix");
    switch (m_gpsFix.fixType) {
    case 0: return QStringLiteral("Geen fix");
    case 1: return QStringLiteral("Dead-reckoning");
    case 2: return QStringLiteral("2D fix");
    case 3: return QStringLiteral("3D fix");
    case 4: return QStringLiteral("GPS + DR");
    case 5: return QStringLiteral("Alleen tijd");
    default: return QStringLiteral("Onbekend");
    }
}

QString GpsdoModel::hdopText() const {
    if (!m_gpsFix.valid)
        return QStringLiteral("—");
    return QString::number(m_gpsFix.hdop, 'f', 2);
}

QString GpsdoModel::surveyInDurationText() const {
    if (!m_surveyIn.active && !m_surveyIn.valid && m_surveyIn.observations == 0)
        return QStringLiteral("— (survey-in niet actief)");
    const quint32 s = m_surveyIn.durationSec;
    if (s < 3600)
        return QStringLiteral("%1m").arg(s / 60);
    const quint32 hours = s / 3600;
    const quint32 mins = (s % 3600) / 60;
    if (hours < 24)
        return QStringLiteral("%1u%2m").arg(hours).arg(mins, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1d %2u").arg(hours / 24).arg(hours % 24);
}

QString GpsdoModel::surveyInAccuracyText() const {
    if (!m_surveyIn.active && !m_surveyIn.valid && m_surveyIn.observations == 0)
        return QStringLiteral("—");
    // meanVarMm2 is een 3D-variantie in mm² -> stddev in mm is de
    // vierkantswortel, gedeeld door 1000 voor meters.
    const double stddevM = std::sqrt(static_cast<double>(m_surveyIn.meanVarMm2)) / 1000.0;
    return QStringLiteral("±%1 m").arg(stddevM, 0, 'f', 2);
}

// --- TSic 506F / "Base plate"-temperatuur -----------------------------

// Kant-en-klare weergavetekst, inclusief gradensymbool + "C" — op verzoek
// (18-08-2026): "er moet een graden symbool en een C achter de temperatuur
// staan". Eén decimaal, aansluitend bij de gespecificeerde sensor-
// nauwkeurigheid (±0,1K over het 5..45°C-bereik, zie Tsic506Driver.h) —
// meer decimalen tonen zou een precisie suggereren die de sensor niet
// waarmaakt.
QString GpsdoModel::tempText() const {
    if (!m_hasTsicData)
        return QStringLiteral("—");
    return QStringLiteral("%1°C").arg(m_lastTempC, 0, 'f', 1);
}

// Throttled t.o.v. de 10Hz-sample-rate van de sensor (zie Tsic506Driver.h)
// — elke sample pushen zou de 24u-geschiedenis/8000-puntenlimiet (zelfde
// begrenzing als pushAccHistoryPoint()) binnen enkele minuten vollopen.
// Eén punt per ~10s is ruim voldoende voor een temperatuur-trend (die uit
// zijn aard traag verandert) en past ruim binnen de 8000-puntenlimiet over
// 24 uur (24*3600/10 = 8640, dus de tijd-cutoff snoeit iets eerder dan de
// hard-limit hieronder ooit bereikt wordt).
void GpsdoModel::pushTempHistoryPoint(double celsius) {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    if (m_lastTempHistoryPushEpoch != 0.0 && (epoch - m_lastTempHistoryPushEpoch) < 10.0)
        return;
    m_lastTempHistoryPushEpoch = epoch;

    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), celsius);
    m_tempHistory.append(point);

    const double cutoff = epoch - 24.0 * 3600.0;
    while (!m_tempHistory.isEmpty() &&
           m_tempHistory.constFirst().toMap().value(QStringLiteral("t")).toDouble() < cutoff) {
        m_tempHistory.removeFirst();
    }
    while (m_tempHistory.size() > 8000) {
        m_tempHistory.removeFirst();
    }

    emit tempHistoryChanged();
}

// --- MCP3426 / lamp-/xtal-spanning -------------------------------------

QString GpsdoModel::lampVoltageText() const {
    if (!m_hasLampData)
        return QStringLiteral("—");
    return QStringLiteral("%1 V").arg(m_lampVoltage, 0, 'f', 2);
}

QString GpsdoModel::xtalVoltageText() const {
    if (!m_hasXtalData)
        return QStringLiteral("—");
    return QStringLiteral("%1 V").arg(m_xtalVoltage, 0, 'f', 2);
}

// 1 punt per uur (LPRO-101-veroudering is een trage trend over dagen/weken,
// zie de "Lampspanning — veroudering vs. lock-zoek-jitter"-sectie in de
// projectbrief) — bewust NIET de live/instant spanning, die staat al apart
// in lampVoltageText()/de Overview-tegel. Geen tijd-cutoff (in tegenstelling
// tot pushTempHistoryPoint()/pushAccHistoryPoint()): LampAgingPage.qml biedt
// een "30d"/"Alles"-zoomoptie aan, dus een 24u-cutoff zou die zinloos maken.
// Alleen een ruime harde punten-cap als backstop (20.000 punten bij 1/uur =
// >2 jaar geschiedenis, ruim genoeg om nooit in de praktijk geraakt te
// worden, maar voorkomt onbegrensde groei mocht de app maandenlang
// doordraaien zonder herstart).
void GpsdoModel::pushLampHistoryPoint(double voltage) {
    const double epoch = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    if (m_lastLampHistoryPushEpoch != 0.0 && (epoch - m_lastLampHistoryPushEpoch) < 3600.0)
        return;
    m_lastLampHistoryPushEpoch = epoch;

    QVariantMap point;
    point.insert(QStringLiteral("t"), epoch);
    point.insert(QStringLiteral("v"), voltage);
    m_lampHistory.append(point);

    while (m_lampHistory.size() > 20000) {
        m_lampHistory.removeFirst();
    }

    // Persistentie (18-08-2026): append-only, zodat een crash/stroomuitval
    // hooguit het allerlaatste punt kost i.p.v. de hele geschiedenis (in
    // tegenstelling tot elke keer het complete bestand herschrijven). Leeg
    // pad = loadLampHistory() nooit aangeroepen (bv. oude test-cli-paden) —
    // dan gewoon alleen in-memory blijven, zoals voorheen.
    if (!m_lampHistoryFilePath.isEmpty()) {
        QFile file(m_lampHistoryFilePath);
        if (file.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream out(&file);
            out << QString::number(epoch, 'f', 3) << ',' << QString::number(voltage, 'f', 6) << '\n';
        } else {
            qWarning().noquote() << QStringLiteral("lampHistory: kon %1 niet openen om te schrijven — punt alleen in-memory bewaard.")
                                         .arg(m_lampHistoryFilePath);
        }
    }

    // adcChanged() (al ge-emit door onAdcVoltage() vóór deze aanroep) dekt
    // lampVoltageText()/xtalVoltageText() al — lampHistory heeft z'n eigen
    // NOTIFY nodig omdat LampAgingPage.qml alleen naar adcChanged luistert
    // via dezelfde property-groep, dus dit is bewust dezelfde emit als de
    // rest van de ADC-properties i.p.v. een apart signaal (geen aparte
    // lampHistoryChanged() nodig, in tegenstelling tot tempHistoryChanged()
    // — dat volgt een ANDER Q_PROPERTY-cluster met een eigen NOTIFY).
}

// --- BITE-lock-detect (LPRO-101 J1-pin 6) op GPIO27 --------------------

// Vertaalt de rauwe boolean naar de UI-teksten die Wilfred bevestigd heeft
// (17-08-2026): LOW (locked) -> "Atomic lock", HIGH (unlocked/opwarmen) ->
// "Warm-up". Vervangt de fix-type-tegel op het Overview-scherm.
QString GpsdoModel::biteLockText() const {
    if (!m_hasBiteLockData)
        return QStringLiteral("—");
    return m_biteLocked ? QStringLiteral("Atomic lock") : QStringLiteral("Warm-up");
}

QVariantList GpsdoModel::satellites() const {
    QVariantList list;
    list.reserve(m_satellites.size());
    for (const auto &s : m_satellites) {
        QVariantMap m;
        m.insert(QStringLiteral("svid"), s.svid);
        m.insert(QStringLiteral("elevationDeg"), s.elevationDeg);
        m.insert(QStringLiteral("azimuthDeg"), s.azimuthDeg);
        m.insert(QStringLiteral("cno"), s.cno);
        m.insert(QStringLiteral("usedInFix"), s.usedInFix);
        m.insert(QStringLiteral("unhealthy"), s.unhealthy);
        list.append(m);
    }
    return list;
}
