import QtQuick 2.15

// SurveyAccuracyTrendPage.qml — pagina 10: trend van de Survey-In-3D-
// nauwkeurigheid (meter) over tijd, uit gpsdoModel.surveyInAccHistory
// ({t, v}, 1 punt/30s, zie GpsdoModel::pushSurveyInAccHistoryPoint()).
// Lineaire auto-scaled TrendChart, net als LampAgingPage.qml — in
// tegenstelling tot de Δf/f-trend (pagina 7) is hier geen logaritmische as
// nodig, de waarden lopen gewoon van tientallen meters naar het doel in
// meters. Geschiedenis wordt geleegd zodra de module een NIEUWE Survey-In
// start (duur-teller valt terug) — zie onSurveyIn() in GpsdoModel.cpp —
// zodat een eerdere, losstaande poging (bv. met een andere/slechtere
// antenne) niet als misleidende sprong in de grafiek blijft staan.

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

    property real windowHours: 24

    function fmtM(v) {
        if (v === undefined || v === null || isNaN(v)) return "—"
        return "±" + v.toFixed(2) + " m"
    }

    function pointsInWindow(winSeconds) {
        var pts = gpsdoModel.surveyInAccHistory
        if (!pts || pts.length === 0) return []
        var now = Date.now() / 1000
        var from = winSeconds > 0 ? (now - winSeconds) : -1
        var out = []
        for (var i = 0; i < pts.length; i++) if (pts[i].t >= from) out.push(pts[i])
        return out
    }

    function avgInWindow(winSeconds) {
        var pts = page.pointsInWindow(winSeconds)
        if (pts.length === 0) return NaN
        var sum = 0
        for (var i = 0; i < pts.length; i++) sum += pts[i].v
        return sum / pts.length
    }

    function latestValue() {
        var pts = gpsdoModel.surveyInAccHistory
        if (!pts || pts.length === 0) return NaN
        return pts[pts.length - 1].v
    }

    function rangeText(winSeconds) {
        var pts = page.pointsInWindow(winSeconds)
        if (pts.length === 0) return "—"
        var vMin = Infinity, vMax = -Infinity
        for (var i = 0; i < pts.length; i++) {
            if (pts[i].v < vMin) vMin = pts[i].v
            if (pts[i].v > vMax) vMax = pts[i].v
        }
        return vMin.toFixed(2) + "–" + vMax.toFixed(2) + " m"
    }

    Rectangle {
        anchors.fill: parent
        color: "transparent"

        Column {
            anchors.fill: parent
            anchors.margins: 14 * page.uiScale
            spacing: 8 * page.uiScale

            PageTitle {
                width: parent.width
                uiScale: page.uiScale
                colIce: page.colIce
                colGold: page.colGold
                text: "Survey-In nauwkeurigheid — trend"
            }

            Row {
                id: readoutRow
                width: parent.width
                height: 54 * page.uiScale
                spacing: 8 * page.uiScale

                DataTile {
                    width: (readoutRow.width - 2 * readoutRow.spacing) / 3
                    height: readoutRow.height
                    valuePixelSize: 16
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "NU"; value: page.fmtM(page.latestValue())
                }
                DataTile {
                    width: (readoutRow.width - 2 * readoutRow.spacing) / 3
                    height: readoutRow.height
                    valuePixelSize: 16
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "GEM. IN VENSTER"; value: page.fmtM(page.avgInWindow(page.windowHours * 3600))
                }
                DataTile {
                    width: (readoutRow.width - 2 * readoutRow.spacing) / 3
                    height: readoutRow.height
                    valuePixelSize: 14
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "BEREIK"; value: page.rangeText(page.windowHours * 3600)
                }
            }

            ZoomToggle {
                id: zoom
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colIce: page.colIce
                colInkDim: page.colInkDim
                options: [
                    { label: "1u", value: 1 },
                    { label: "6u", value: 6 },
                    { label: "24u", value: 24 },
                    { label: "Alles", value: 0 }
                ]
                selectedValue: page.windowHours
                onSelected: (v) => page.windowHours = v
            }

            TrendChart {
                id: chart
                width: parent.width
                height: parent.height - 24 * page.uiScale - readoutRow.height - zoom.height - caption.height - 4 * (8 * page.uiScale)
                uiScale: page.uiScale
                points: gpsdoModel.surveyInAccHistory
                windowSeconds: page.windowHours * 3600
                yMode: "linear"
                lineColor: page.colIce
                fillColor: page.colIce
                gridColor: "#3a3f52"
                labelColor: page.colInkDim
                // 2 decimalen i.p.v. 1: de nauwkeurigheid hangt vaak dicht
                // bij elkaar (bv. 1,12-1,13m), met 1 decimaal zou elke
                // rasterlijn hetzelfde afgeronde label tonen.
                valueFormatter: function (v) { return v.toFixed(2) }
                timeFormatter: function (t) {
                    var d = new Date(t * 1000)
                    return Qt.formatTime(d, "hh:mm")
                }
            }

            Text {
                id: caption
                width: parent.width
                wrapMode: Text.WordWrap
                text: "3D-nauwkeurigheid (stddev) uit UBX-NAV-SVIN tijdens de lopende Survey-In, 1 punt/30s. Begint opnieuw bij elke verse Survey-In-start (bv. na --reset-survey-in of een antennewissel)."
                color: page.colInkDim
                font.pixelSize: 10 * page.uiScale
                font.italic: true
            }
        }
    }
}
