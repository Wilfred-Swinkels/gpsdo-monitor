import QtQuick 2.15

// FllStatePage.qml — page 3: the four status tiles (Locked/Unlocked/
// Holdover/Disabled, with the current state highlighted), a 2x3 grid with
// the detailed FLL fields, and the raw VE2ZAZ status line at the bottom.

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
    property color colLocked: "#22c25e"
    property color colUnlocked: "#c9c15a"
    property color colHoldover: "#d5623b"
    property color colDisabled: "#ea3323"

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
                text: "FLL state — VE2ZAZ"
            }

            // --- 4 status tiles ---------------------------------------------
            Row {
                id: statusRow
                width: parent.width
                height: 62 * page.uiScale
                spacing: 6 * page.uiScale

                Repeater {
                    model: [
                        { state: "L", label: "Locked",   color: page.colLocked,   textOn: "#06251b" },
                        { state: "U", label: "Unlocked", color: page.colUnlocked, textOn: "#2a2708" },
                        { state: "H", label: "Holdover", color: page.colHoldover, textOn: "#2a0f04" },
                        { state: "D", label: "Disabled", color: page.colDisabled, textOn: "#2a0705" }
                    ]
                    delegate: Rectangle {
                        property bool on: gpsdoModel.lockState === modelData.state
                        width: (statusRow.width - 3 * statusRow.spacing) / 4
                        height: statusRow.height
                        radius: 12 * page.uiScale
                        color: on ? modelData.color : page.colTile
                        border.width: 2 * page.uiScale
                        border.color: modelData.color
                        opacity: on ? 1.0 : 0.4
                        Behavior on opacity { NumberAnimation { duration: 250 } }
                        Behavior on color { ColorAnimation { duration: 250 } }

                        Column {
                            anchors.centerIn: parent
                            spacing: 2 * page.uiScale
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: modelData.state
                                color: on ? modelData.textOn : page.colInk
                                font.pixelSize: 18 * page.uiScale
                                font.bold: true
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: modelData.label
                                color: on ? modelData.textOn : page.colInkDim
                                font.pixelSize: 11 * page.uiScale
                                font.letterSpacing: 1
                            }
                        }
                    }
                }
            }

            // --- 2x3 osc grid ------------------------------------------------
            Item {
                id: oscGrid
                width: parent.width
                // 24*uiScale = PageTitle's fixed height (see PageTitle.qml) —
                // used directly as a constant instead of adding a hidden
                // second PageTitle instance just for this.
                //
                // Bugfix (2026-08-18, reported by Wilfred: "no space
                // between that little panel and the panels above it"): the
                // Column above has 4 children (PageTitle/statusRow/
                // oscGrid/rawStrip) so 3 gaps, but this said
                // "4 *" instead of "3 *" — oscGrid was therefore calculated
                // one spacing too short. Separately, tileHeight below was
                // calculated with only 1× tileSpacing instead of 2× for 3 tile
                // rows (2 gaps needed) — the third row (HOLDOVER
                // COUNTER/ALARM LATCH) ended up too tall and overran
                // oscGrid's own bottom edge (Item doesn't clip by
                // default), straight into the Column gap that was meant
                // afterward for rawStrip. That's why the raw status line
                // appeared "too high"/with no space against the tiles above it.
                // Both are now fixed.
                height: parent.height - 24 * page.uiScale - statusRow.height - rawStrip.height - 3 * (10 * page.uiScale)

                property real tileSpacing: 10 * page.uiScale
                property real tileWidth: (width - tileSpacing) / 2
                property real tileHeight: (height - 2 * tileSpacing) / 3

                DataTile {
                    x: 0; y: 0
                    width: oscGrid.tileWidth; height: oscGrid.tileHeight
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "DAC VALUE"; value: gpsdoModel.dacHex
                }
                DataTile {
                    x: oscGrid.tileWidth + oscGrid.tileSpacing; y: 0
                    width: oscGrid.tileWidth; height: oscGrid.tileHeight
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "FREQ. READOUT"; value: gpsdoModel.freqReadoutHex
                }
                DataTile {
                    x: 0; y: oscGrid.tileHeight + oscGrid.tileSpacing
                    width: oscGrid.tileWidth; height: oscGrid.tileHeight
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "SAMPLE COUNTER"; value: gpsdoModel.sampleCounterHex
                }
                DataTile {
                    x: oscGrid.tileWidth + oscGrid.tileSpacing; y: oscGrid.tileHeight + oscGrid.tileSpacing
                    width: oscGrid.tileWidth; height: oscGrid.tileHeight
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "Δ FREQ (ACC.)"; value: gpsdoModel.accumDiffHex
                }
                DataTile {
                    x: 0; y: 2 * (oscGrid.tileHeight + oscGrid.tileSpacing)
                    width: oscGrid.tileWidth; height: oscGrid.tileHeight
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "HOLDOVER COUNTER"; value: gpsdoModel.holdoverHex
                }
                // Made tappable (2026-08-18, at Wilfred's request): a
                // tap sends "A" to the VE2ZAZ (GpsdoModel::clearFllAlarm())
                // to clear the alarm latch — purely the display flag, no
                // effect on the DAC/control loop (confirmed against the manual, see
                // project brief "DAC railing / C-field range"). The ice-blue
                // border + press-highlight/flash on DataTile.qml make it visible
                // that this is a button, unlike the other (read-only) tiles
                // above. The value itself ("No alarm") only comes back with
                // the next 16s status line, so not immediately after the tap.
                DataTile {
                    x: oscGrid.tileWidth + oscGrid.tileSpacing; y: 2 * (oscGrid.tileHeight + oscGrid.tileSpacing)
                    width: oscGrid.tileWidth; height: oscGrid.tileHeight
                    uiScale: page.uiScale; colTile: page.colTile; colBorder: page.colBorder
                    colInkDim: page.colInkDim; colIce: page.colIce
                    label: "ALARM LATCH (TAP=CLEAR)"; value: gpsdoModel.alarmText
                    tappable: true
                    onTapped: gpsdoModel.clearFllAlarm()
                }
            }

            // --- raw status line --------------------------------------------
            Rectangle {
                id: rawStrip
                width: parent.width
                height: 36 * page.uiScale
                radius: 10 * page.uiScale
                color: page.colSurface
                border.width: 1
                border.color: page.colBorder

                Text {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 12 * page.uiScale
                    elide: Text.ElideRight
                    text: gpsdoModel.rawFllLine.length > 0 ? gpsdoModel.rawFllLine : "—"
                    color: page.colIce
                    font.family: "monospace"
                    font.pixelSize: 13 * page.uiScale
                }
            }
        }
    }

}
