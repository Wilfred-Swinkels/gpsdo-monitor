import QtQuick 2.15

// GpsFixPage.qml — page 4: fix type / accuracy / sats used as
// 3 tiles, followed by a vertical bar chart (at user request 2026-12-10,
// replacing the previous horizontal top-8 bars) showing ALL visible
// satellites, sorted by SVID (stable order — otherwise the columns
// keep swapping around on every CN0 change) instead of being limited to the top 8.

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
                    // Survey-In accuracy instead of HDOP (at user request,
                    // 2026-12-10) -- same value as in the Survey-In
                    // status line below, here as a quick-glance tile.
                    label: "ACCURACY"; value: gpsdoModel.surveyInAccuracyText
                }
                DataTile {
                    width: (tilesRow.width - 2 * tilesRow.spacing) / 3
                    height: tilesRow.height
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "SATS USED"; value: gpsdoModel.hasGpsData ? gpsdoModel.satsUsed : "—"
                }
            }

            // --- Time Mode Survey-In status (UBX-NAV-SVIN) -----------------
            // Always visible (instead of conditionally hidden) so that the
            // barChart height below can remain a fixed, simple subtraction —
            // same "—" for no-data convention as the rest of
            // the app. GPS Time Mode starts automatically as soon as --gps is
            // given (no separate CLI flag needed anymore), see main.cpp/
            // TimeModeSupervisor.h. Deliberately made much larger than the rest of
            // the small label text on this page — this is the only line
            // that needs to be readable at a glance from a distance.
            Text {
                id: surveyInStatus
                width: parent.width
                elide: Text.ElideRight
                text: "Survey-In: " + (gpsdoModel.surveyInActive
                          ? "in progress — " + gpsdoModel.surveyInDurationText + ", " + gpsdoModel.surveyInObservations
                            + "x, current " + gpsdoModel.surveyInAccuracyText
                          : (gpsdoModel.surveyInValid
                              ? "completed (Fixed Mode) — " + gpsdoModel.surveyInDurationText + ", "
                                + gpsdoModel.surveyInAccuracyText
                              : "not active"))
                color: page.colInk
                font.pixelSize: 24 * page.uiScale
                font.bold: true
                font.family: "monospace"
            }

            // --- vertical bar chart, all satellites -------------------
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
                                    // Active in the fix -> bright border, just like
                                    // the bright yellow marker on the Skyplot
                                    // page — shows at a glance which
                                    // columns actually count toward the fix.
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
                                font.pixelSize: 10 * page.uiScale
                            }
                        }
                    }
                }

                Text {
                    visible: page.allSats.length === 0
                    anchors.centerIn: parent
                    text: "no satellite data"
                    color: page.colInkDim
                    font.pixelSize: 14 * page.uiScale
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }
}
