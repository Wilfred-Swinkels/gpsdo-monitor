import QtQuick 2.15

// OverviewPage.qml — the first real page: lock hero, accuracy strip,
// lamp-aging strip, and a grid with the core figures.
//
// Layout with explicit x/y/width/height instead of Column/GridLayout (see
// main.qml for the rationale: no implicit-height circularity).
//
// The first 6 grid tiles deliberately follow exactly the layout agreed
// earlier in the HTML mockup/project brief (screen 1 "Overview"): lamp
// voltage, xtal voltage, sats used, SNR sats, RB LOCK (BITE lock detect,
// which replaced the original fix-type tile — decided 2026-08-17), DAC
// value. Plus (2026-08-18) a 7th tile "Base plate" (TSic 506F temperature)
// in a 4th row. Since 2026-12-20 that tile is narrow (just wide enough for
// "100.0°C") and the GPS position in degrees/minutes/seconds sits next to it.
//
// `uiScale` comes from main.qml (actual screen width / 720) — all
// dimensions below are multiplied by it so the page still looks
// proportionally right if the screen turns out not to be exactly
// 720x720. See main.qml for the full explanation.
//
// Colors are passed in from main.qml instead of being hardcoded here, so
// there's only one place to adjust the palette later.

Item {
    id: page

    property real uiScale: 1.0

    // Decimal degrees -> "52°22′12.3″N". `pos`/`neg` are the hemisphere
    // letters for positive/negative values (N/S for latitude, E/W for
    // longitude). Seconds are rounded to 0.1″ with the carry handled, so
    // we never show "60.0″".
    function dms(deg, pos, neg) {
        var hemi = deg < 0 ? neg : pos
        var tenths = Math.round(Math.abs(deg) * 36000)   // units of 0.1″
        var d = Math.floor(tenths / 36000)
        var m = Math.floor((tenths % 36000) / 600)
        var s = (tenths % 600) / 10
        return d + "°" + (m < 10 ? "0" : "") + m + "′"
               + (s < 10 ? "0" : "") + s.toFixed(1) + "″" + hemi
    }

    // Colors, passed in from main.qml.
    property color colBg: "#000000"
    property color colTile: "#1b1e29"
    property color colTile2: "#242838"
    property color colBorder: "#4a5066"
    property color colInk: "#c9cedd"
    property color colInkDim: "#7d8296"
    property color colGold: "#f3714f"
    property color colIce: "#80c8ec"
    // Function state("L"/"U"/"H"/"D"/...) -> color, passed in from main.qml.
    property var stateColorFn: function (state) { return colInkDim }

    // Deep, near-black tint per state for the ::after fade at the bottom of
    // the lock hero (".lock-hero::after"/"--hero-fade-rgb" in the HTML
    // mockup) — NOT the same color as stateColorFn (that is the full,
    // bright tint used for the background fill); this one is deliberately
    // made extra dark so the white shine sweep stands out well against it.
    // Only needed here, so kept local instead of adding yet another prop
    // on main.qml.
    function stateFadeColor(state) {
        switch (state) {
        case "L": return Qt.rgba(1 / 255, 10 / 255, 7 / 255, 1)
        case "H": return Qt.rgba(42 / 255, 15 / 255, 4 / 255, 1)
        case "U": return Qt.rgba(42 / 255, 39 / 255, 8 / 255, 1)
        case "D": return Qt.rgba(42 / 255, 7 / 255, 5 / 255, 1)
        default:  return Qt.rgba(0, 0, 0, 1)
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "transparent"

        // --- Lock hero — state only, no DAC value here anymore -----------
        // The DAC value lives (as agreed) in the 6-tile grid below, not
        // also separately in the hero — that was duplicated.
        Rectangle {
            id: lockHero
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 10 * page.uiScale
            height: 118 * page.uiScale
            radius: 8 * page.uiScale
            // Full, bright state color as background fill — this IS the
            // "solid green area" from the mockup (".lock-hero{background:
            // var(--blue)}"), no border — the earlier version had this
            // accidentally reversed (dark tile + colored border; that
            // border was something I made up myself, it's not in the
            // mockup).
            color: page.stateColorFn(gpsdoModel.lockState)
            clip: true

            // --- "Star Trek" brightness fade + shine sweep (".lock-hero::after"
            // and ".shine" from the HTML mockup) — decorative, underneath the
            // text. The fade is a dark tint of the state color, going from
            // opaque at the bottom to transparent on the upper half — gives
            // the fill depth instead of a flat block.
            Rectangle {
                id: heroFade
                anchors.fill: parent
                radius: parent.radius
                gradient: Gradient {
                    GradientStop { position: 0.0;  color: "transparent" }
                    GradientStop { position: 0.5;  color: "transparent" }
                    GradientStop { position: 0.66; color: Qt.rgba(page.stateFadeColor(gpsdoModel.lockState).r, page.stateFadeColor(gpsdoModel.lockState).g, page.stateFadeColor(gpsdoModel.lockState).b, 0.2) }
                    GradientStop { position: 0.82; color: Qt.rgba(page.stateFadeColor(gpsdoModel.lockState).r, page.stateFadeColor(gpsdoModel.lockState).g, page.stateFadeColor(gpsdoModel.lockState).b, 0.45) }
                    GradientStop { position: 1.0;  color: Qt.rgba(page.stateFadeColor(gpsdoModel.lockState).r, page.stateFadeColor(gpsdoModel.lockState).g, page.stateFadeColor(gpsdoModel.lockState).b, 0.65) }
                }
            }

            Item {
                id: shineMask
                anchors.fill: parent
                clip: true

                Rectangle {
                    id: shine
                    width: lockHero.width * 0.3
                    height: lockHero.height * 2.4
                    y: -lockHero.height * 0.7
                    x: -width
                    rotation: 18
                    transformOrigin: Item.Center
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: "transparent" }
                        GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0.42) }
                        GradientStop { position: 1.0; color: "transparent" }
                    }

                    SequentialAnimation on x {
                        loops: Animation.Infinite
                        NumberAnimation { from: -shine.width; to: lockHero.width + shine.width; duration: 4500; easing.type: Easing.InOutQuad }
                        PauseAnimation { duration: 2500 }
                    }
                }
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 20 * page.uiScale
                anchors.right: parent.right
                anchors.rightMargin: 20 * page.uiScale
                anchors.verticalCenter: parent.verticalCenter
                spacing: 16 * page.uiScale

                Text {
                    // Large glyph character (".glyph" — the same state
                    // glyph as on the status tiles on the FLL-state page).
                    text: gpsdoModel.lockState
                    color: "#ffffff"
                    font.pixelSize: 58 * page.uiScale
                    font.bold: true
                }

                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 58 * page.uiScale - 16 * page.uiScale
                    spacing: 3 * page.uiScale

                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: gpsdoModel.lockLabel
                        color: "#ffffff"
                        font.pixelSize: 21 * page.uiScale
                        font.bold: true
                        font.letterSpacing: 1 * page.uiScale
                    }

                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: gpsdoModel.lockSubText
                        color: "#ffffff"
                        opacity: 0.85
                        font.pixelSize: 13 * page.uiScale
                        font.family: "monospace"
                    }
                }
            }
        }

        // --- Accuracy strip (Δf/f) — double height, larger text ----------
        Rectangle {
            id: accStrip1
            anchors.top: lockHero.bottom
            anchors.topMargin: 8 * page.uiScale
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 10 * page.uiScale
            height: 88 * page.uiScale
            radius: 6 * page.uiScale
            color: page.colTile2

            // By request: the "Δf/f" label is gone (the value below speaks
            // for itself) and the instantaneous Δf/f value (which used to
            // be here, colGold/28px) has been replaced by the slowly
            // refining average. "gem:" was renamed to "avg:" and is now a
            // separate label all the way on the left of the tile; the
            // value itself (from GpsdoModel::accuracyAvgText(), which no
            // longer includes the "gem./avg" prefix itself) sits
            // horizontally/vertically centered in the tile. Software-only,
            // does not touch the FLL mode.
            Text {
                id: accAvgLabel
                anchors.left: parent.left
                anchors.leftMargin: 16 * page.uiScale
                anchors.verticalCenter: parent.verticalCenter
                text: "avg:"
                color: page.colInkDim
                font.family: "monospace"
                font.pixelSize: 19 * page.uiScale
            }
            Text {
                anchors.centerIn: parent
                text: gpsdoModel.accuracyAvgText
                color: page.colGold
                font.family: "monospace"
                font.pixelSize: 28 * page.uiScale
                font.bold: true
            }
        }

        // --- Grid: lamp voltage, xtal voltage, sats used, SNR sats, ---
        //     fix type, DAC value (fixed order, see above) + a 7th,
        //     full-width tile "Base plate" (TSic 506F temperature, added
        //     2026-08-18) at the bottom. 4 rows instead of 3 to make room
        //     for this — each tile therefore gets slightly shorter, but
        //     StatTile stays legible thanks to the label/value stack (see
        //     StatTile.qml).
        //
        // Bugfix (2026-08-24, at Wilfred's request): the lamp-voltage
        // aging strip that used to be here has been removed (it was still
        // always showing the "—" placeholder — the sparkline/trend figure
        // were never built, see "Next step"). The grid now sits directly
        // below accStrip1 instead of below the removed strip; tileHeight
        // above is a calculation (`(height - 3*tileSpacing) / 4`), so the
        // 7 remaining tiles automatically become proportionally taller —
        // no fixed values to adjust.
        Item {
            id: grid
            anchors.top: accStrip1.bottom
            anchors.topMargin: 8 * page.uiScale
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 10 * page.uiScale

            property real tileSpacing: 8 * page.uiScale
            property real tileWidth: (width - tileSpacing) / 2
            property real tileHeight: (height - 3 * tileSpacing) / 4

            StatTile {
                x: 0
                y: 0
                width: grid.tileWidth
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "LAMP"
                value: gpsdoModel.lampVoltageText
            }
            StatTile {
                x: grid.tileWidth + grid.tileSpacing
                y: 0
                width: grid.tileWidth
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "XTAL"
                value: gpsdoModel.xtalVoltageText
            }
            StatTile {
                x: 0
                y: grid.tileHeight + grid.tileSpacing
                width: grid.tileWidth
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "SATS USED"
                value: gpsdoModel.hasGpsData ? gpsdoModel.satsUsed : "—"
            }
            StatTile {
                x: grid.tileWidth + grid.tileSpacing
                y: grid.tileHeight + grid.tileSpacing
                width: grid.tileWidth
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "SNR SATS"
                value: gpsdoModel.snrAvgText
            }
            // Decided 2026-08-17, wired up 2026-08-18: replaces the
            // previous fix-type tile with the BITE lock-detect signal from
            // the LPRO-101 (J1 pin 6, via GPIO27) — fix type itself stays
            // on the GPS-fix page (4) as before, only this Overview tile
            // changed. The value already comes back translated from
            // GpsdoModel::biteLockText() ("Atomic lock"/"Warm-up").
            StatTile {
                x: 0
                y: 2 * (grid.tileHeight + grid.tileSpacing)
                width: grid.tileWidth
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "RB LOCK"
                value: gpsdoModel.biteLockText
            }
            StatTile {
                x: grid.tileWidth + grid.tileSpacing
                y: 2 * (grid.tileHeight + grid.tileSpacing)
                width: grid.tileWidth
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "DAC"
                value: gpsdoModel.dacHex
            }

            // --- "Base plate" temperature (TSic 506F, GPIO17) ------------------
            // Own row at the bottom of the grid, but only as wide as needed
            // (2026-12-20, was full width): room for "100.0°C" (3 digits, the
            // decimal point, degree sign and C) at the normal value size;
            // StatTile shrinks the text further if it ever would not fit.
            // Title explicitly in English ("Base plate"), value including
            // the degree symbol + "C", exactly as agreed 2026-08-18.
            // gpsdoModel.tempText() already contains the "°C" formatting
            // (see GpsdoModel::tempText()), so just pass it through here.
            StatTile {
                id: tempTile
                x: 0
                y: 3 * (grid.tileHeight + grid.tileSpacing)
                width: 175 * page.uiScale
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "Base plate"
                value: gpsdoModel.tempText
            }

            // --- GPS position, degrees/minutes/seconds (2026-12-20) ----------
            // Next to the base-plate tile, filling the rest of the row, on
            // one line: 52°22′12.3″N  4°53′30.1″E. "—" until the module
            // reports a position (NAV-POSLLH).
            StatTile {
                x: tempTile.width + grid.tileSpacing
                y: 3 * (grid.tileHeight + grid.tileSpacing)
                width: grid.width - tempTile.width - grid.tileSpacing
                height: grid.tileHeight
                uiScale: page.uiScale
                colTile: page.colTile
                colBorder: page.colBorder
                colInkDim: page.colInkDim
                colInk: page.colInk
                label: "POSITION"
                valuePixelSize: 26
                value: gpsdoModel.hasGpsPosition
                       ? page.dms(gpsdoModel.gpsLatitude, "N", "S") + "  "
                         + page.dms(gpsdoModel.gpsLongitude, "E", "W")
                       : "—"
            }
        }
    }
}
