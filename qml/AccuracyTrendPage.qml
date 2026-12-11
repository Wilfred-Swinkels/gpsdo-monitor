import QtQuick 2.15

// AccuracyTrendPage.qml — page 7: accuracy trend (Δf/f), with a readout
// row, a zoom toggle (window in minutes, 0=all), a logarithmic TrendChart
// and a caption explaining the measurement method.
//
// On request, the chart plots the "avg" series from gpsdoModel.accHistory
// (the running average since the start of the current unbroken "L"
// period — same value as the "avg:" panel on the Overview screen)
// instead of the raw instant samples ("v"). That raw series is quantized
// in steps of 6.25e-9 (see GpsdoModel::computeAccuracyValue()) and as a
// result looks like a jagged staircase rather than a trend; the average
// gradually smooths out that quantization step. Points from before the
// first lock (or during Unlocked/Holdover, where there is no average)
// have no "avg" field and are filtered out here — see
// avgHistoryPoints().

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

    property real windowMinutes: 60

    function fmtE(v) {
        if (v === undefined || v === null || isNaN(v)) return "—"
        if (v === 0) return "0.0E+00"
        var av = Math.abs(v)
        var exp = Math.floor(Math.log(av) / Math.LN10)
        var mantissa = v / Math.pow(10, exp)
        var expStr = (exp >= 0 ? "+" : "-") + (Math.abs(exp) < 10 ? "0" : "") + Math.abs(exp)
        return mantissa.toFixed(1) + "E" + expStr
    }

    function avgInWindow(winSeconds) {
        var pts = gpsdoModel.accHistory
        if (!pts || pts.length === 0) return NaN
        var now = Date.now() / 1000
        var from = winSeconds > 0 ? (now - winSeconds) : -1
        var sum = 0, n = 0
        for (var i = 0; i < pts.length; i++) {
            if (pts[i].t >= from) { sum += pts[i].v; n++ }
        }
        return n > 0 ? sum / n : NaN
    }

    function avgSinceLock() {
        if (!gpsdoModel.lockStartEpoch || gpsdoModel.lockStartEpoch <= 0) return NaN
        var pts = gpsdoModel.accHistory
        if (!pts || pts.length === 0) return NaN
        var sum = 0, n = 0
        for (var i = 0; i < pts.length; i++) {
            if (pts[i].t >= gpsdoModel.lockStartEpoch) { sum += pts[i].v; n++ }
        }
        return n > 0 ? sum / n : NaN
    }

    function latestValue() {
        var pts = gpsdoModel.accHistory
        if (!pts || pts.length === 0) return NaN
        return pts[pts.length - 1].v
    }

    // For the chart: only the points that have an "avg" field (see
    // GpsdoModel::pushAccHistoryPoint()), reshaped as {t, v: avg} so that
    // TrendChart (generic, expects {t, v}) can draw them without
    // modification.
    function avgHistoryPoints() {
        var pts = gpsdoModel.accHistory
        if (!pts) return []
        var out = []
        for (var i = 0; i < pts.length; i++) {
            var p = pts[i]
            if (p.avg === undefined || p.avg === null || isNaN(p.avg)) continue
            out.push({ t: p.t, v: p.avg })
        }
        return out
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
                text: "Accuracy — trend"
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
                    label: "NOW (16S)"; value: page.fmtE(page.latestValue())
                }
                DataTile {
                    width: (readoutRow.width - 2 * readoutRow.spacing) / 3
                    height: readoutRow.height
                    valuePixelSize: 16
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "AVG IN WINDOW"; value: page.fmtE(page.avgInWindow(page.windowMinutes * 60))
                }
                DataTile {
                    width: (readoutRow.width - 2 * readoutRow.spacing) / 3
                    height: readoutRow.height
                    valuePixelSize: 16
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "SINCE LOCK"; value: page.fmtE(page.avgSinceLock())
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
                    { label: "30m", value: 30 },
                    { label: "1h", value: 60 },
                    { label: "3h", value: 180 },
                    { label: "6h", value: 360 },
                    { label: "All", value: 0 }
                ]
                selectedValue: page.windowMinutes
                onSelected: (v) => page.windowMinutes = v
            }

            TrendChart {
                id: chart
                width: parent.width
                height: parent.height - 24 * page.uiScale - readoutRow.height - zoom.height - caption.height - 4 * (8 * page.uiScale)
                uiScale: page.uiScale
                points: page.avgHistoryPoints()
                windowSeconds: page.windowMinutes * 60
                yMode: "log"
                yMinLog: 1e-11
                yMaxLog: 1e-8
                lineColor: page.colIce
                fillColor: page.colIce
                signAware: true
                negativeLineColor: page.colGold
                gridColor: "#3a3f52"
                labelColor: page.colInkDim
                valueFormatter: function (v) { return page.fmtE(v) }
            }

            Text {
                id: caption
                width: parent.width
                wrapMode: Text.WordWrap
                text: "Δf/f from the VE2ZAZ freq. readout relative to 0x6800 (field 6) — running average since the last unbroken lock, not the raw sample-by-sample readout. Works fine in the normal M01 steady state; no M02/accumulated-difference is needed for it. Axis shows |Δf/f|: ice blue = positive, orange = negative."
                color: page.colInkDim
                font.pixelSize: 10 * page.uiScale
                font.italic: true
            }
        }
    }
}
