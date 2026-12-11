import QtQuick 2.15

// StarField.qml — faintly twinkling starfield in the background, like the
// HTML mockup's ".starfield". Deliberately a modest number of dots (30
// instead of the 50 in the browser mockup) — each dot is its own
// animation timer, and this runs continuously on a Pi 3B+.

Item {
    id: root
    property int starCount: 30

    Repeater {
        model: root.starCount
        delegate: Rectangle {
            property real sz: 0.6 + Math.random() * 1.6
            x: Math.random() * root.width
            y: Math.random() * root.height
            width: sz
            height: sz
            radius: width / 2
            color: "#dfeefc"
            opacity: 0.15

            SequentialAnimation on opacity {
                loops: Animation.Infinite
                running: true
                PauseAnimation { duration: Math.random() * 4000 }
                NumberAnimation { to: 0.9; duration: 1800 + Math.random() * 1400; easing.type: Easing.InOutQuad }
                NumberAnimation { to: 0.15; duration: 1800 + Math.random() * 1400; easing.type: Easing.InOutQuad }
            }
        }
    }
}
