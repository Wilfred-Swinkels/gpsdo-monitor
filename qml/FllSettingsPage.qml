import QtQuick 2.15

// FllSettingsPage.qml — page 10: on-screen tuning for the VE2ZAZ's N/L/H/W/F
// parameters (negate/lock-limit/holdover-limit/holdover-wait/coarse-fine) —
// exactly the ones the manual says need empirical per-GPS/VCXO bench
// tuning (section 4.4.4) and that FllLink's automatic acquisition logic
// deliberately never touches on its own (see FllLink.h). Added 12-12-2026
// at Wilfred's request, as an alternative to porting VE2ZAZ's own Windows
// MonTrol tool to Linux — this reuses the protocol support FllLink already
// has (sendCommand()) instead of reimplementing a whole separate GUI
// application from scratch.
//
// Stepper buttons instead of a numeric keypad (see ParameterStepper.qml):
// this project deliberately avoids QtQuick.Controls, so there's no ready-
// made virtual keyboard — a four-button ±0x01/±0x10 stepper needs no text
// input at all.
//
// The VE2ZAZ doesn't ACK/echo these commands, and doesn't report them in
// the periodic 16s status line either — only a fresh "P" parameter-string
// request shows the current values. So: request once when the page becomes
// visible (Component.onCompleted), and GpsdoModel automatically re-requests
// ~500ms after every change (see setFllXxx() there) so the displayed value
// updates without a manual refresh action.

Item {
    id: page

    property real uiScale: 1.0
    property color colBg: "#000000"
    property color colTile: "#1b1e29"
    property color colBorder: "#4a5066"
    property color colInk: "#c9cedd"
    property color colInkDim: "#7d8296"
    property color colGold: "#f3714f"
    property color colIce: "#80c8ec"

    Component.onCompleted: gpsdoModel.requestFllParameters()

    Rectangle {
        anchors.fill: parent
        color: "transparent"

        Column {
            anchors.fill: parent
            anchors.margins: 10 * page.uiScale
            spacing: 6 * page.uiScale

            PageTitle {
                width: parent.width
                uiScale: page.uiScale
                colIce: page.colIce
                colGold: page.colGold
                text: "FLL settings — VE2ZAZ"
            }

            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: gpsdoModel.hasFllParameters
                      ? "Bench-tuning parameters (manual 4.4.4) — change only on the bench with the real GPS/VCXO."
                      : "Requesting current parameters from the VE2ZAZ..."
                color: page.colInkDim
                font.pixelSize: 13 * page.uiScale
            }

            ParameterStepper {
                width: parent.width
                height: 100 * page.uiScale
                uiScale: page.uiScale
                colTile: page.colTile; colBorder: page.colBorder
                colInk: page.colInk; colInkDim: page.colInkDim; colIce: page.colIce
                label: "NEGATE THRESHOLD (N)"
                value: gpsdoModel.fllNegateThreshold
                onStepped: gpsdoModel.setFllNegateThreshold(newValue)
            }
            ParameterStepper {
                width: parent.width
                height: 100 * page.uiScale
                uiScale: page.uiScale
                colTile: page.colTile; colBorder: page.colBorder
                colInk: page.colInk; colInkDim: page.colInkDim; colIce: page.colIce
                label: "LOCK-LIMIT THRESHOLD (L)"
                value: gpsdoModel.fllLockLimitThreshold
                onStepped: gpsdoModel.setFllLockLimitThreshold(newValue)
            }
            ParameterStepper {
                width: parent.width
                height: 100 * page.uiScale
                uiScale: page.uiScale
                colTile: page.colTile; colBorder: page.colBorder
                colInk: page.colInk; colInkDim: page.colInkDim; colIce: page.colIce
                label: "HOLDOVER THRESHOLD (H)"
                value: gpsdoModel.fllHoldoverThreshold
                onStepped: gpsdoModel.setFllHoldoverThreshold(newValue)
            }
            ParameterStepper {
                width: parent.width
                height: 100 * page.uiScale
                uiScale: page.uiScale
                colTile: page.colTile; colBorder: page.colBorder
                colInk: page.colInk; colInkDim: page.colInkDim; colIce: page.colIce
                label: "HOLDOVER WAIT (W)"
                value: gpsdoModel.fllHoldoverWait
                onStepped: gpsdoModel.setFllHoldoverWait(newValue)
            }
            ParameterStepper {
                width: parent.width
                height: 100 * page.uiScale
                uiScale: page.uiScale
                colTile: page.colTile; colBorder: page.colBorder
                colInk: page.colInk; colInkDim: page.colInkDim; colIce: page.colIce
                label: "FINE/COARSE THRESHOLD (F)"
                value: gpsdoModel.fllFineCoarseThreshold
                onStepped: gpsdoModel.setFllFineCoarseThreshold(newValue)
            }
        }
    }
}
