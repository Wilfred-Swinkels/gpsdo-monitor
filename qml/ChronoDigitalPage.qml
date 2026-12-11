import QtQuick 2.15

// ChronoDigitalPage.qml — page 6: two equally sized digi-groups STACKED
// vertically (not side by side — see ".digi-hero{flex-direction:column}" in
// the mockup): local time (gold) at the top, UTC (ice blue) at the bottom,
// each with H/M/S in bordered blocks and blinking ':' separators, plus a
// date line per side and a shared stardate line at the bottom.
//
// The digit blocks were made 3x larger on request (54->162px @ uiScale 1)
// compared to the previous version — still comfortably fits within the
// 720px width (2 stacks on top of each other instead of side by side
// already leaves plenty of room for that). Label/date text is deliberately
// scaled up less aggressively (not literally 3x) — those aren't "clock
// text" digits, just rescaled a bit for balance.
//
// BUGFIX (Wilfred, 2026-08-16): the UTC group accidentally used
// getHours()/getMinutes()/getSeconds() (= JS Date getters in the Pi's
// LOCAL system timezone) instead of getUTCHours()/getUTCMinutes()/
// getUTCSeconds() — so the "UTC" label simply showed local time
// underneath it. See main.qml's header clock (clockTimeText/clockDateText),
// which always did this correctly with the UTC getters; the same approach
// has now been applied here. At the same time, the "local time" group did
// the OPPOSITE: it took page.now (already local system time via the
// regular getters) and, via localDate(), added another hardcoded 2 hours
// (CEST) on top of that — so 2 hours too late/early, and wrong in winter
// (CET = UTC+1, not +2). localDate() has been removed; the local group now
// simply uses page.now directly and relies on the Pi's own timezone
// setting (e.g. via `timedatectl set-timezone Europe/Amsterdam`) — that
// already handles the CET/CEST switch automatically, this QML doesn't need
// to do it itself.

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

    property date now: new Date()
    property bool blinkOn: true

    Timer { interval: 1000; running: true; repeat: true; onTriggered: page.now = new Date() }
    Timer { interval: 500; running: true; repeat: true; onTriggered: page.blinkOn = !page.blinkOn }

    function pad2(n) { return (n < 10 ? "0" : "") + n }

    function stardateFor(d) {
        var dayStart = new Date(d.getFullYear(), d.getMonth(), d.getDate())
        var dayFrac = (d.getTime() - dayStart.getTime()) / 86400000
        return 40000 + dayFrac * 30
    }

    property var dayNames: ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"]

    function dateLine(d) {
        return page.dayNames[d.getDay()] + " " + pad2(d.getDate()) + "-" + pad2(d.getMonth() + 1) + "-" + d.getFullYear()
    }

    // UTC variant of dateLine() above — uses the UTC getters instead of
    // the local ones, for the UTC group at the bottom.
    function dateLineUtc(d) {
        return page.dayNames[d.getUTCDay()] + " " + pad2(d.getUTCDate()) + "-" + pad2(d.getUTCMonth() + 1) + "-" + d.getUTCFullYear()
    }

    // Background deliberately transparent — the shared starfield/corner-
    // glow background is already behind the swipeable pages in main.qml;
    // an opaque background of our own here would paint over it.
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
                text: "Chronometer — digital"
            }

            // --- two groups STACKED vertically (not side by side) ------------
            Column {
                id: groupsColumn
                width: parent.width
                height: parent.height - 24 * page.uiScale - stardateFooter.height - 2 * (8 * page.uiScale)
                spacing: 10 * page.uiScale

                // --- local time ----------------------------------------------
                Rectangle {
                    width: parent.width
                    height: (groupsColumn.height - groupsColumn.spacing) / 2
                    radius: 18 * page.uiScale
                    color: "transparent"
                    border.width: 1
                    border.color: page.colBorder

                    Column {
                        anchors.centerIn: parent
                        spacing: 14 * page.uiScale

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: "LOCAL"
                            color: page.colGold
                            font.pixelSize: 20 * page.uiScale
                            font.letterSpacing: 1
                            font.bold: true
                        }

                        Row {
                            anchors.horizontalCenter: parent.horizontalCenter
                            spacing: 8 * page.uiScale

                            Repeater {
                                model: [ page.pad2(page.now.getHours()),
                                         page.pad2(page.now.getMinutes()),
                                         page.pad2(page.now.getSeconds()) ]
                                delegate: Row {
                                    spacing: 8 * page.uiScale
                                    Rectangle {
                                        width: 162 * page.uiScale
                                        height: 162 * page.uiScale
                                        radius: 22 * page.uiScale
                                        color: "transparent"
                                        border.width: 4 * page.uiScale
                                        border.color: page.colGold
                                        Text {
                                            anchors.centerIn: parent
                                            text: modelData
                                            color: page.colGold
                                            font.family: "monospace"
                                            font.bold: true
                                            font.pixelSize: 78 * page.uiScale
                                        }
                                    }
                                    Text {
                                        visible: index < 2
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: ":"
                                        color: page.colGold
                                        opacity: page.blinkOn ? 1.0 : 0.15
                                        font.bold: true
                                        font.pixelSize: 84 * page.uiScale
                                    }
                                }
                            }
                        }

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: page.dateLine(page.now)
                            color: page.colInkDim
                            font.pixelSize: 15 * page.uiScale
                            font.family: "monospace"
                        }
                    }
                }

                // --- UTC --------------------------------------------------
                Rectangle {
                    width: parent.width
                    height: (groupsColumn.height - groupsColumn.spacing) / 2
                    radius: 18 * page.uiScale
                    color: "transparent"
                    border.width: 1
                    border.color: page.colBorder

                    Column {
                        anchors.centerIn: parent
                        spacing: 14 * page.uiScale

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: "UTC"
                            color: page.colIce
                            font.pixelSize: 20 * page.uiScale
                            font.letterSpacing: 1
                            font.bold: true
                        }

                        Row {
                            anchors.horizontalCenter: parent.horizontalCenter
                            spacing: 8 * page.uiScale

                            Repeater {
                                model: [ page.pad2(page.now.getUTCHours()),
                                         page.pad2(page.now.getUTCMinutes()),
                                         page.pad2(page.now.getUTCSeconds()) ]
                                delegate: Row {
                                    spacing: 8 * page.uiScale
                                    Rectangle {
                                        width: 162 * page.uiScale
                                        height: 162 * page.uiScale
                                        radius: 22 * page.uiScale
                                        color: "transparent"
                                        border.width: 4 * page.uiScale
                                        border.color: page.colIce
                                        Text {
                                            anchors.centerIn: parent
                                            text: modelData
                                            color: page.colIce
                                            font.family: "monospace"
                                            font.bold: true
                                            font.pixelSize: 78 * page.uiScale
                                        }
                                    }
                                    Text {
                                        visible: index < 2
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: ":"
                                        color: page.colIce
                                        opacity: page.blinkOn ? 1.0 : 0.15
                                        font.bold: true
                                        font.pixelSize: 84 * page.uiScale
                                    }
                                }
                            }
                        }

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: page.dateLineUtc(page.now)
                            color: page.colInkDim
                            font.pixelSize: 15 * page.uiScale
                            font.family: "monospace"
                        }
                    }
                }
            }

            Row {
                id: stardateFooter
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 6 * page.uiScale

                Text {
                    text: "STARDATE"
                    color: page.colGold
                    font.pixelSize: 11 * page.uiScale
                    font.letterSpacing: 1
                    font.bold: true
                }
                Text {
                    text: page.stardateFor(page.now).toFixed(2)
                    color: page.colInk
                    font.family: "monospace"
                    font.pixelSize: 12 * page.uiScale
                }
            }
        }
    }
}
