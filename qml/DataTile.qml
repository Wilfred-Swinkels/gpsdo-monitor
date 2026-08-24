import QtQuick 2.15

// DataTile.qml — herbruikbare tegel voor de FLL-state/GPS-fix/nauwkeurig-
// heid-pagina's: waarde BOVEN, label ONDER (".data-tile .v"/".k" in de
// HTML-mockup — andere volgorde dan StatTile op Overview, met opzet: dit
// volgt de mockup exact voor deze nieuwe pagina's).
//
// `tappable` (18-08-2026, toegevoegd voor de ALARM LATCH-tegel z'n
// "tik om te wissen"-functie): standaard false, dus alle ~20 bestaande
// DataTile-instanties elders (DAC/FREQ/SAMPLE-TELLER/etc.) blijven
// precies zoals ze waren — geen MouseArea actief, geen visuele wijziging.
// Alleen tegels die expliciet `tappable: true` zetten krijgen de ijsblauwe
// rand + druk-highlight + korte flash, en sturen bij een tik het `tapped()`-
// signaal naar wie 'm gebruikt.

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

    // Korte bevestigingsflits bij een tik — de eigenlijke waarde (bv.
    // "Geen alarm") komt pas terug met de eerstvolgende 16s-statusregel,
    // dus zonder dit zou een tik geen enkele directe feedback geven.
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
