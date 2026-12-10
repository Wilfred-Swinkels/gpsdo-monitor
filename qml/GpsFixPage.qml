import QtQuick 2.15

// GpsFixPage.qml — pagina 4: fix type / nauwkeurigheid / sats gebruikt als
// 3 tiles, gevolgd door een verticaal staafdiagram (op verzoek 10-12-2026,
// i.p.v. de vorige horizontale top-8-balkjes) met ALLE zichtbare
// satellieten, gesorteerd op SVID (stabiele volgorde — anders springen de
// kolommen steeds om bij elke CN0-wijziging) i.p.v. beperkt tot de top 8.

Item {
    id: page

    property real uiScale: 1.0
    property color colBg: "#000000"
    property color colTile: "#1b1e29"
    property color colSurface: "#0d0f14"
    property color colBorder: "#4a5066"
    property color colInk: "#c9cedd"
    property color colInkDim: "#7d8296"
    property color colGold: "#f3714f"
    property color colIce: "#80c8ec"

    property var allSats: []

    function cn0Color(cn0) {
        var stops = ["#0d1f28", "#164a5c", "#1f7a93", "#3fa8c4", "#80c8ec"]
        var idx = Math.min(stops.length - 1, Math.floor((cn0 / 50) * stops.length))
        return stops[Math.max(0, idx)]
    }

    function updateAllSats() {
        var sats = (gpsdoModel.satellites || []).slice()
        sats.sort(function (a, b) { return a.svid - b.svid })
        page.allSats = sats
    }

    Connections {
        target: gpsdoModel
        function onGpsChanged() { page.updateAllSats() }
    }
    Component.onCompleted: page.updateAllSats()

    Rectangle {
        anchors.fill: parent
        color: "transparent"

        Column {
            anchors.fill: parent
            anchors.margins: 14 * page.uiScale
            spacing: 10 * page.uiScale

            PageTitle {
                width: parent.width
                uiScale: page.uiScale
                colIce: page.colIce
                colGold: page.colGold
                text: "GPS fix — u-blox NEO-M8P"
            }

            // --- 3 tiles -------------------------------------------------
            Row {
                id: tilesRow
                width: parent.width
                height: 62 * page.uiScale
                spacing: 8 * page.uiScale

                DataTile {
                    width: (tilesRow.width - 2 * tilesRow.spacing) / 3
                    height: tilesRow.height
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "FIX TYPE"; value: gpsdoModel.hasGpsData ? gpsdoModel.fixTypeText : "—"
                }
                DataTile {
                    width: (tilesRow.width - 2 * tilesRow.spacing) / 3
                    height: tilesRow.height
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    // Survey-In-nauwkeurigheid i.p.v. HDOP (op verzoek,
                    // 10-12-2026) -- zelfde waarde als in de Survey-In-
                    // statusregel hieronder, hier als snel-afleesbare tegel.
                    label: "NAUWKEURIGHEID"; value: gpsdoModel.surveyInAccuracyText
                }
                DataTile {
                    width: (tilesRow.width - 2 * tilesRow.spacing) / 3
                    height: tilesRow.height
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "SATS GEBRUIKT"; value: gpsdoModel.hasGpsData ? gpsdoModel.satsUsed : "—"
                }
            }

            // --- Time Mode Survey-In-status (UBX-NAV-SVIN) -----------------
            // Altijd zichtbaar (i.p.v. conditioneel verborgen) zodat de
            // barChart-hoogte hieronder een vaste, eenvoudige aftrek kan
            // blijven — zelfde "—" bij geen data-conventie als de rest van
            // de app. GPS Time Mode start automatisch zodra --gps opgegeven
            // is (geen aparte CLI-vlag meer nodig), zie main.cpp/
            // TimeModeSupervisor.h. Op verzoek fors groter dan de rest van
            // de kleine label-tekst op deze pagina — dit is de enige regel
            // die in één oogopslag leesbaar moet zijn vanaf een afstandje.
            Text {
                id: surveyInStatus
                width: parent.width
                elide: Text.ElideRight
                text: "Survey-In: " + (gpsdoModel.surveyInActive
                          ? "bezig — " + gpsdoModel.surveyInDurationText + ", " + gpsdoModel.surveyInObservations
                            + "x, huidig " + gpsdoModel.surveyInAccuracyText
                          : (gpsdoModel.surveyInValid
                              ? "voltooid (Fixed Mode) — " + gpsdoModel.surveyInDurationText + ", "
                                + gpsdoModel.surveyInAccuracyText
                              : "niet actief"))
                color: page.colInk
                font.pixelSize: 24 * page.uiScale
                font.bold: true
                font.family: "monospace"
            }

            // --- verticaal staafdiagram, alle satellieten -------------------
            Item {
                id: barChart
                width: parent.width
                height: parent.height - 24 * page.uiScale - tilesRow.height - surveyInStatus.height - 3 * (10 * page.uiScale)

                Row {
                    anchors.fill: parent
                    spacing: 2 * page.uiScale

                    Repeater {
                        model: page.allSats
                        delegate: Column {
                            width: (barChart.width - (Math.max(1, page.allSats.length) - 1) * 2 * page.uiScale)
                                   / Math.max(1, page.allSats.length)
                            height: barChart.height
                            spacing: 2 * page.uiScale

                            Item {
                                width: parent.width
                                height: parent.height - label.height - parent.spacing

                                Rectangle {
                                    anchors.fill: parent
                                    color: page.colSurface
                                    border.width: 1
                                    border.color: page.colBorder
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: Math.max(1, parent.width - 2)
                                    height: Math.max(2, (parent.height - 2) * Math.min(1, modelData.cno / 50))
                                    // Actief in de fix -> felle rand, net als
                                    // de felgele markering op de Skyplot-
                                    // pagina — in één oogopslag te zien welke
                                    // kolommen daadwerkelijk meetellen.
                                    color: page.cn0Color(modelData.cno)
                                    border.width: modelData.usedInFix ? 1.5 : 0
                                    border.color: page.colIce
                                }
                            }

                            Text {
                                id: label
                                width: parent.width
                                horizontalAlignment: Text.AlignHCenter
                                text: modelData.svid
                                color: modelData.usedInFix ? page.colIce : page.colInkDim
                                font.family: "monospace"
                                font.pixelSize: 8 * page.uiScale
                            }
                        }
                    }
                }

                Text {
                    visible: page.allSats.length === 0
                    anchors.centerIn: parent
                    text: "geen satellietdata"
                    color: page.colInkDim
                    font.pixelSize: 12 * page.uiScale
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }
}
