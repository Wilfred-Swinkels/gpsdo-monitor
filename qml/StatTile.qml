import QtQuick 2.15

// StatTile.qml — reusable label+value tile for the 2x3 grids.
//
// The value is deliberately anchored BELOW the label (anchors.top:
// labelText.bottom) instead of being anchored separately to the bottom of
// the tile — with two independently anchored texts (label on top, value
// at the bottom), real hardware testing showed they could still overlap
// once the tile was smaller than expected (see project brief/chat
// history: a photo showed "SATS USED9" and similar). With this chain
// that can no longer happen: the value only starts after the label, no
// matter how small the tile gets. `clip: true` on the tile itself
// prevents the value from visibly running outside the tile edge if the
// tile is really too small.
//
// `uiScale` is passed through via OverviewPage from main.qml (actual
// screen width / 720) — see main.qml for the full explanation.

Rectangle {
    id: tile

    property string label: ""
    property var value: "—"
    property real uiScale: 1.0
    // Value text size (before uiScale). The value shrinks automatically
    // (Text.Fit, down to minimumPixelSize) instead of being cut off if it
    // does not fit the tile width — used by the narrow tiles on the Overview.
    property real valuePixelSize: 30

    property color colTile: "#1b1e29"
    property color colBorder: "#4a5066"
    property color colInkDim: "#7d8296"
    property color colInk: "#c9cedd"

    radius: 6 * uiScale
    color: colTile
    border.width: 1
    border.color: colBorder
    clip: true

    Text {
        id: labelText
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 8 * tile.uiScale
        text: tile.label
        color: tile.colInkDim
        font.pixelSize: 15 * tile.uiScale
        font.letterSpacing: 1
        elide: Text.ElideRight
    }

    Text {
        // Fills the entire space BELOW the label (not just its own text
        // height) and centers the value within that, both horizontally
        // and vertically — hence being anchored to both top AND bottom.
        // The chain (top: labelText.bottom) still holds, so this can
        // still never run over the label.
        anchors.top: labelText.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 6 * tile.uiScale
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        text: tile.value.toString()
        color: tile.colInk
        font.pixelSize: tile.valuePixelSize * tile.uiScale
        fontSizeMode: Text.Fit
        minimumPixelSize: 12 * tile.uiScale
        font.bold: true
        elide: Text.ElideRight
    }
}
