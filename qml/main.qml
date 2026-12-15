import QtQuick 2.15
import QtQuick.Window 2.15

// main.qml — LCARS-style frame (header/rail/footer + swipeable pages)
// around the 10 pages of the UI. Deliberately a plain Window instead of
// ApplicationWindow, and anchors instead of Column/Layout (no implicit-
// height circularity), and no QtQuick.Controls (page navigation below is
// built with a bare ListView instead of SwipeView) — see the project
// brief for the full rationale.
//
// Colors/fonts carried over 1-to-1 from the existing HTML mockup
// (gpsdo_lcars_720.html). TODO: Antonio/Oswald/Ubuntu Mono are not yet
// bundled locally for the Pi — using system fonts for now.
//
// IMPORTANT — scaling: the design was drawn at 720x720, but under eglfs
// (fullscreen KMS) Qt usually ignores the width/height given here anyway
// and makes the window exactly as big as the screen the Pi detects.
// `uiScale` (= actual width / 720) compensates for that: all dimensions
// in this file and in the separate page files are multiplied by it. See
// earlier versions of this file / the project brief for the full history
// (clipped title, overlapping tiles, an accidentally invented vertical
// bar on the left — all caused and fixed by this, among other things).
//
// Page navigation: each page is a separate .qml file, loaded here via a
// Component + Loader per ListView delegate (instead of always fully
// instantiating all 8 pages) — the non-visible pages therefore only come
// into existence once you swipe past them. The footer dots at the bottom
// follow/control the current page, exactly like the HTML mockup did with
// .dot/.dot.active.

Window {
    id: root
    width: 720
    height: 720
    visible: true
    title: "GPSDO Monitor"
    color: colBg

    readonly property real uiScale: width / 720

    // --- LCARS colors, carried over from the existing HTML mockup ----------
    readonly property color colBg: "#000000"
    readonly property color colSurface: "#0d0f14"
    readonly property color colTile: "#1b1e29"
    readonly property color colTile2: "#242838"
    readonly property color colBorder: "#4a5066"
    readonly property color colInk: "#c9cedd"
    // Lightened 12-12-2026 (was #7d8296) at Wilfred's request — the dim
    // label text (tile labels, page captions, zoom-toggle text, etc.) was
    // hard to read against the dark tiles. Not changed to colInk's near-
    // white or pure white: that would erase the two-tier text hierarchy
    // this UI relies on everywhere (bright value text in colInk/colIce,
    // dimmer label text in colInkDim) — this is a middle ground, markedly
    // brighter than before while still visibly secondary.
    readonly property color colInkDim: "#a8aec2"
    readonly property color colGold: "#f3714f"
    readonly property color colIce: "#80c8ec"
    readonly property color colLocked: "#22c25e"
    readonly property color colUnlocked: "#c9c15a"
    readonly property color colHoldover: "#d5623b"
    readonly property color colDisabled: "#ea3323"

    function stateColor(state) {
        switch (state) {
        case "L": return colLocked
        case "U": return colUnlocked
        case "H": return colHoldover
        case "D": return colDisabled
        default:  return colInkDim
        }
    }

    // --- Live clock (header) — UTC, with the date underneath, like the
    // mockup's #clockTime/#clockDate (which explicitly use getUTCHours()
    // etc., not the Pi's local system time).
    function pad2(n) { return (n < 10 ? "0" : "") + n }
    property date headerNow: new Date()
    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: root.headerNow = new Date()
    }
    readonly property string clockTimeText:
        root.pad2(root.headerNow.getUTCHours()) + ":" + root.pad2(root.headerNow.getUTCMinutes()) + ":" + root.pad2(root.headerNow.getUTCSeconds())
    readonly property string clockDateText:
        root.headerNow.getUTCFullYear() + "-" + root.pad2(root.headerNow.getUTCMonth() + 1) + "-" + root.pad2(root.headerNow.getUTCDate()) + " UTC"

    // --- content: all visible UI, in one Item so the screen can be mounted
    // rotated 180° (physical mounting orientation, 2026-08-18 at Wilfred's
    // request). `Window` itself is not an Item and therefore can't rotate —
    // hence this wrapper instead of applying `rotation` directly to `root`.
    // Qt Quick also applies an Item's transform to hit-testing of
    // touch/mouse events, so swipes/taps on the ListView below and all
    // MouseAreas keep working correctly relative to what you see on the
    // (now upright-mounted) screen — no separate touch-coordinate
    // transform needed at the OS level.
    Item {
        id: content
        anchors.fill: parent
        rotation: 180

    // --- Background: corner glow + fine technical grid + starfield -------
    // Same "dual-direction gradient" trick as the HTML mockup: amber glow
    // top-left, ice-blue glow top-right/bottom-right/bottom-left, plus a
    // faint 40px grid. Drawn statically (no continuous animation), so
    // cheap for the Pi.
    BackgroundGlow {
        anchors.fill: parent
        colGold: root.colGold
        colIce: root.colIce
    }
    StarField {
        anchors.fill: parent
        starCount: 30
    }

    // --- Header ------------------------------------------------------------
    // Rebuilt to match the ACTUAL mockup layout (".hdr"/".hdr-elbow"/
    // ".hdr-title"/".hdr-clock") — this was previously, mistakenly, a
    // solid gold bar with dark text; the mockup is actually a DARK bar
    // (surface color) with a small dark "elbow" block with a gold accent,
    // and a two-color title (GPSDO in gold, MONITOR in ice blue).
    //
    // Note: CSS's "border-radius:32px 0 0 0" only rounds the top-left
    // corner; QML's Rectangle.radius has no per-corner variants without
    // using a newer Qt6 minor-version API (deliberately avoided, see
    // project brief) — hence a modest radius on all 4 corners of the
    // elbow block instead of exactly 1 corner. Also: the mockup's "SIM
    // data" blinking indicator is a demo-only indicator (fake data is
    // simulated there) and is therefore deliberately omitted — this app
    // talks to real hardware.
    Rectangle {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 58 * root.uiScale
        color: colSurface
        z: 1

        // --- elbow: small dark block with a gold->ice accent bar ---
        Rectangle {
            id: hdrElbow
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: 52 * root.uiScale
            radius: 16 * root.uiScale
            color: colTile
            border.width: 2 * root.uiScale
            border.color: colBorder

            Rectangle {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.topMargin: 8 * root.uiScale
                anchors.bottomMargin: 8 * root.uiScale
                width: 3 * root.uiScale
                gradient: Gradient {
                    GradientStop { position: 0.0; color: colGold }
                    GradientStop { position: 1.0; color: colIce }
                }
            }
        }

        // --- title: "GPSDO" (gold) + "MONITOR" (ice blue) --------------------
        Row {
            id: titleRow
            anchors.left: hdrElbow.right
            anchors.leftMargin: 20 * root.uiScale
            anchors.right: hdrClock.left
            anchors.rightMargin: 12 * root.uiScale
            anchors.verticalCenter: parent.verticalCenter
            clip: true

            Text {
                text: "GPSDO"
                color: colGold
                font.pixelSize: 22 * root.uiScale
                font.bold: true
                font.letterSpacing: 1 * root.uiScale
            }
            Text {
                text: "MONITOR"
                color: colIce
                font.pixelSize: 22 * root.uiScale
                font.bold: true
                font.letterSpacing: 1 * root.uiScale
            }
        }

        // --- clock: UTC time + date, right side, own dark panel ---------------
        Rectangle {
            id: hdrClock
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: 150 * root.uiScale
            color: colTile
            border.width: 2 * root.uiScale
            border.color: colBorder

            Column {
                anchors.right: parent.right
                anchors.rightMargin: 14 * root.uiScale
                anchors.verticalCenter: parent.verticalCenter
                spacing: 1 * root.uiScale

                Text {
                    anchors.right: parent.right
                    text: root.clockTimeText
                    color: colIce
                    font.family: "monospace"
                    font.bold: true
                    font.pixelSize: 18 * root.uiScale
                }
                Text {
                    anchors.right: parent.right
                    text: root.clockDateText
                    color: colInkDim
                    font.family: "monospace"
                    font.pixelSize: 11 * root.uiScale
                }
            }
        }
    }

    // --- Header rail: thin horizontal gradient line below the header -----
    Rectangle {
        id: headerRail
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: 3 * root.uiScale
        z: 1
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0;  color: colGold }
            GradientStop { position: 0.55; color: colIce }
            GradientStop { position: 1.0;  color: colBorder }
        }
    }

    // --- Footer: page dots ------------------------------------------------
    Rectangle {
        id: footer
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 32 * root.uiScale
        color: colSurface
        z: 1

        Row {
            anchors.centerIn: parent
            spacing: 10 * root.uiScale

            Repeater {
                model: pagesList.count
                delegate: Rectangle {
                    required property int index
                    width: (index === pagesList.currentIndex ? 13 : 9) * root.uiScale
                    height: width
                    radius: width / 2
                    color: index === pagesList.currentIndex ? root.colIce : root.colTile2
                    border.width: 1
                    border.color: index === pagesList.currentIndex ? root.colIce : root.colBorder
                    Behavior on width { NumberAnimation { duration: 150 } }

                    MouseArea {
                        anchors.margins: -8
                        anchors.fill: parent
                        onClicked: pagesList.currentIndex = index
                    }
                }
            }
        }
    }

    // --- Swipeable pages --------------------------------------------
    ListView {
        id: pagesList
        objectName: "pagesList"
        anchors.top: headerRail.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: footer.top
        z: 1
        orientation: ListView.Horizontal
        snapMode: ListView.SnapOneItem
        highlightRangeMode: ListView.StrictlyEnforceRange
        highlightMoveDuration: 200
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        model: 10
        delegate: Item {
            required property int index
            width: pagesList.width
            height: pagesList.height

            Loader {
                anchors.fill: parent
                sourceComponent: root.pageComponents[index]
            }
        }
    }
    } // end of content wrapper (180° rotation)

    // Each page as a separate Component (lazy — only built once you swipe
    // past it), with the same colors/uiScale props as the tiles.
    property var pageComponents: [
        overviewComp, skyplotComp, fllStateComp, gpsFixComp,
        chronoAnalogComp, chronoDigitalComp, accTrendComp, lampAgingComp,
        tempTrendComp, fllSettingsComp
    ]

    Component {
        id: overviewComp
        OverviewPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colTile2: root.colTile2
            colBorder: root.colBorder; colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
            stateColorFn: root.stateColor
        }
    }
    Component {
        id: skyplotComp
        SkyplotPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: fllStateComp
        FllStatePage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colSurface: root.colSurface
            colBorder: root.colBorder; colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
            colLocked: root.colLocked; colUnlocked: root.colUnlocked
            colHoldover: root.colHoldover; colDisabled: root.colDisabled
        }
    }
    Component {
        id: gpsFixComp
        GpsFixPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colSurface: root.colSurface
            colBorder: root.colBorder; colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: chronoAnalogComp
        ChronoAnalogPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: chronoDigitalComp
        ChronoDigitalPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: accTrendComp
        AccuracyTrendPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: lampAgingComp
        LampAgingPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: tempTrendComp
        TemperatureTrendPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
    Component {
        id: fllSettingsComp
        FllSettingsPage {
            uiScale: root.uiScale
            colBg: root.colBg; colTile: root.colTile; colBorder: root.colBorder
            colInk: root.colInk; colInkDim: root.colInkDim
            colGold: root.colGold; colIce: root.colIce
        }
    }
}
