import QtQuick 2.15

// ParameterStepper.qml — reusable row for tuning a single 0x01-0xFF VE2ZAZ
// FLL parameter from the touchscreen (FllSettingsPage.qml): the current
// value as hex, flanked by four tap targets (-0x10/-0x01/+0x01/+0x10)
// instead of a numeric keypad. This project deliberately avoids
// QtQuick.Controls (see main.qml), so there is no ready-made virtual
// keyboard — a stepper needs no text input at all. Two step sizes (fine/
// coarse) because the full 0x01-0xFF range would be tedious to reach one
// step at a time.
//
// Does NOT apply the new value itself — `value` only changes once the
// caller re-reads it from the model (GpsdoModel's setFllXxx() re-requests
// the VE2ZAZ's parameter string ~500ms after every change, since the
// device doesn't ACK/echo these commands). Tapping a button therefore
// doesn't move the displayed number immediately; the flash below gives
// instant feedback that the tap registered while that round-trip is
// still in flight.

Rectangle {
    id: root

    property string label: ""
    property int value: 1          // current value, 1-255 (VE2ZAZ never allows 0x00)
    property real uiScale: 1.0

    property color colTile: "#1b1e29"
    property color colBorder: "#4a5066"
    property color colInk: "#c9cedd"
    property color colInkDim: "#7d8296"
    property color colIce: "#80c8ec"

    signal stepped(int newValue)   // emitted with the clamped target value

    function hex2(v) {
        var s = v.toString(16).toUpperCase()
        return s.length < 2 ? "0" + s : s
    }

    function requestStep(delta) {
        var next = root.value + delta
        if (next < 1) next = 1
        if (next > 255) next = 255
        root.stepped(next)
        flashAnim.restart()
    }

    radius: 14 * uiScale
    color: colTile
    border.width: 1
    border.color: colBorder
    clip: true

    Row {
        anchors.fill: parent
        anchors.margins: 10 * root.uiScale
        spacing: 10 * root.uiScale

        Column {
            id: labelColumn
            width: parent.width * 0.4
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2 * root.uiScale

            Text {
                text: "0x" + root.hex2(root.value)
                color: root.colIce
                font.pixelSize: 20 * root.uiScale
                font.bold: true
            }
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: root.label
                color: root.colInkDim
                font.pixelSize: 10 * root.uiScale
                font.letterSpacing: 1
            }
        }

        Row {
            width: parent.width - labelColumn.width - parent.spacing
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6 * root.uiScale

            Repeater {
                model: [
                    { label: "−0x10", delta: -16 },
                    { label: "−0x01", delta: -1 },
                    { label: "+0x01", delta: 1 },
                    { label: "+0x10", delta: 16 }
                ]
                delegate: Rectangle {
                    width: (parent.width - 3 * parent.spacing) / 4
                    height: 40 * root.uiScale
                    radius: 8 * root.uiScale
                    color: stepArea.pressed ? root.colIce : root.colTile
                    border.width: 2 * root.uiScale
                    border.color: stepArea.pressed ? root.colIce : root.colBorder
                    Behavior on color { ColorAnimation { duration: 80 } }

                    Text {
                        anchors.centerIn: parent
                        text: modelData.label
                        color: stepArea.pressed ? "#06232f" : root.colInk
                        font.pixelSize: 11 * root.uiScale
                        font.bold: true
                    }

                    MouseArea {
                        id: stepArea
                        anchors.fill: parent
                        onClicked: root.requestStep(modelData.delta)
                    }
                }
            }
        }
    }

    // Brief confirmation flash on a tap — same pattern as DataTile.qml's
    // tappable variant (ALARM LATCH): the real value only comes back once
    // the ~500ms re-request round-trip completes, so without this a tap
    // would give no immediate feedback at all.
    Rectangle {
        id: flashOverlay
        anchors.fill: parent
        radius: root.radius
        color: root.colIce
        opacity: 0
    }
    SequentialAnimation {
        id: flashAnim
        NumberAnimation { target: flashOverlay; property: "opacity"; to: 0.35; duration: 80 }
        NumberAnimation { target: flashOverlay; property: "opacity"; to: 0; duration: 250 }
    }
}
