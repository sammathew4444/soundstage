import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One band of the equalizer: its gain above, a vertical slider filled from
// 0 dB to where it sits, its frequency below. A double click sets it back
// to 0 dB.
ColumnLayout {
    id: root

    required property int band
    required property real frequency
    // Formatted by the window, which follows the language.
    property string gainText: ""
    property string frequencyText: ""
    property bool active: true
    readonly property real gain: Number(backend.settings.eq[band])

    spacing: 4
    opacity: active ? 1 : 0.45

    // A layout is only as wide as its widest stretchy child allows; this one
    // lets the band take its full share of the row.
    Item {
        Layout.fillWidth: true
        Layout.preferredHeight: 0
    }

    Label {
        objectName: "band" + root.band + "Gain"
        Layout.alignment: Qt.AlignHCenter
        text: root.gainText
        color: root.gain === 0 ? Oma.dim : theme.foreground
        font.pixelSize: Oma.caption
        font.bold: root.gain !== 0
    }

    Slider {
        id: slider
        objectName: "band" + root.band
        Layout.alignment: Qt.AlignHCenter
        Layout.fillHeight: true
        Layout.minimumHeight: 80
        Layout.preferredWidth: 28
        orientation: Qt.Vertical
        from: -12
        to: 12
        stepSize: 0.5
        value: root.gain
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        topPadding: 8
        bottomPadding: 8
        onMoved: backend.setBand(root.band, value)
        onPressedChanged: if (!pressed) backend.commit()

        background: Item {
            x: slider.leftPadding + slider.availableWidth / 2 - width / 2
            y: slider.topPadding
            width: 4
            height: slider.availableHeight

            Rectangle {
                anchors.fill: parent
                radius: width / 2
                color: Oma.selectedFill
            }
            // The 0 dB mark, and the fill from it to the knob.
            Rectangle {
                x: -4
                y: parent.height / 2
                width: 12
                height: 1
                color: Oma.normalBorder
            }
            Rectangle {
                readonly property real knobY: slider.visualPosition * parent.height
                y: Math.min(knobY, parent.height / 2)
                width: parent.width
                height: Math.abs(knobY - parent.height / 2)
                radius: width / 2
                color: theme.foreground
            }
        }

        handle: Rectangle {
            x: slider.leftPadding + slider.availableWidth / 2 - width / 2
            y: slider.topPadding + slider.visualPosition * slider.availableHeight - height / 2
            width: 14
            height: 14
            radius: 7
            color: theme.foreground
            border.width: 2
            border.color: theme.background
            scale: slider.hovered || slider.pressed ? 1.15 : 1
            Behavior on scale { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
        }

        TapHandler {
            onDoubleTapped: {
                backend.setBand(root.band, 0)
                backend.commit()
            }
        }
    }

    Label {
        Layout.alignment: Qt.AlignHCenter
        text: root.frequencyText
        color: Oma.dim
        font.pixelSize: Oma.caption
    }
}
