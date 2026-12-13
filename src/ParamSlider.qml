import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One setting as a labelled slider. The sound follows while it moves, and
// letting go makes the whole move one step of undo.
ColumnLayout {
    id: root

    required property string key
    required property string label
    property real from: 0
    property real to: 100
    property real stepSize: 1
    // The value as the listener reads it, formatted by whoever places this.
    property string valueText: ""
    // Dimmed while the effect it belongs to is off.
    property bool active: true
    readonly property real value: Number(backend.settings[key])

    spacing: 0
    opacity: active ? 1 : 0.45

    RowLayout {
        Layout.fillWidth: true
        spacing: 8

        Label {
            Layout.fillWidth: true
            text: root.label
            elide: Text.ElideRight
            font.pixelSize: 13
        }
        Label {
            objectName: root.key + "Value"
            text: root.valueText
            color: theme.colors.muted
            font.pixelSize: 13
        }
    }

    Slider {
        objectName: root.key + "Slider"
        Layout.fillWidth: true
        Layout.preferredHeight: 32
        // The handle's glow is drawn outside the track; keep it inside the column.
        leftPadding: 8
        rightPadding: 8
        from: root.from
        to: root.to
        stepSize: root.stepSize
        value: root.value
        // The keyboard belongs to the window's shortcuts.
        focusPolicy: Qt.NoFocus
        onMoved: backend.set(root.key, value)
        onPressedChanged: if (!pressed) backend.commit()
    }
}
