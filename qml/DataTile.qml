import QtQuick 2.15

// DataTile.qml — reusable tile for the FLL-state/GPS-fix/accuracy pages:
// value ON TOP, label BELOW (".data-tile .v"/".k" in the HTML mockup —
// a different order than StatTile on Overview, deliberately: this
// follows the mockup exactly for these newer pages).
//
// `tappable` (2026-08-18, added for the ALARM LATCH tile's "tap to
// clear" function): defaults to false, so all ~20 existing DataTile
// instances elsewhere (DAC/FREQ/SAMPLE COUNTER/etc.) remain exactly as
// they were — no MouseArea active, no visual change. Only tiles that
// explicitly set `tappable: true` get the ice-blue border + press
// highlight + brief flash, and emit the `tapped()` signal to whoever
// uses it when tapped.

Rectangle {
    id: tile

    property string label: ""
    property var value: "—"
    property real uiScale: 1.0
    property int valuePixelSize: 20
    property bool tappable: false

    property color colTile: "#1b1e29"
    property color colBorder: "#4a5066"
    property color colInkDim: "#7d8296"
    property color colIce: "#80c8ec"

    signal tapped()

    radius: 14 * uiScale
    color: (tile.tappable && tapArea.pressed) ? Qt.lighter(colTile, 1.35) : colTile
    border.width: tile.tappable ? 2 : 1
    border.color: tile.tappable ? colIce : colBorder
    clip: true

    Behavior on color { ColorAnimation { duration: 100 } }

    Column {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.margins: 12 * tile.uiScale
        spacing: 3 * tile.uiScale

        Text {
            width: parent.width
            elide: Text.ElideRight
            text: tile.value.toString()
            color: tile.colIce
            font.pixelSize: tile.valuePixelSize * tile.uiScale
            font.bold: true
        }
        Text {
            width: parent.width
            elide: Text.ElideRight
            text: tile.label
            color: tile.colInkDim
            font.pixelSize: 10 * tile.uiScale
            font.letterSpacing: 1
        }
    }

    // Brief confirmation flash on a tap — the actual value (e.g. "No
    // alarm") only comes back with the next 16s status line, so without
    // this a tap would give no immediate feedback at all.
    Rectangle {
        id: flashOverlay
        anchors.fill: parent
        radius: tile.radius
        color: tile.colIce
        opacity: 0
    }
    SequentialAnimation {
        id: flashAnim
        NumberAnimation { target: flashOverlay; property: "opacity"; to: 0.35; duration: 80 }
        NumberAnimation { target: flashOverlay; property: "opacity"; to: 0; duration: 250 }
    }

    MouseArea {
        id: tapArea
        anchors.fill: parent
        enabled: tile.tappable
        onClicked: {
            flashAnim.restart()
            tile.tapped()
        }
    }
}
