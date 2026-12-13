import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One band of the equalizer: its gain above, a vertical slider, its
// frequency below. A double click sets it back to 0 dB.
ColumnLayout {
    id: root

    required property int band
    required property real frequency
    // Formatted by the window, which follows the language.
    property string gainText: ""
    property string frequencyText: ""
    property bool active: true
    readonly property real gain: Number(backend.settings.eq[band])

    spacing: 2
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
        color: root.gain === 0 ? theme.colors.muted : theme.foreground
        font.pixelSize: 12
    }

    Slider {
        id: slider
        objectName: "band" + root.band
        Layout.alignment: Qt.AlignHCenter
        Layout.fillHeight: true
        Layout.minimumHeight: 80
        orientation: Qt.Vertical
        from: -12
        to: 12
        stepSize: 0.5
        value: root.gain
        focusPolicy: Qt.NoFocus
        onMoved: backend.setBand(root.band, value)
        onPressedChanged: if (!pressed) backend.commit()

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
        color: theme.colors.muted
        font.pixelSize: 12
    }
}
