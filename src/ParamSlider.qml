import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One setting as a labelled slider, drawn as the shell draws its sliders: a
// thin track in the selected tint, the filled part and a round knob in the
// foreground. The sound follows while it moves, and letting go makes the
// whole move one step of undo.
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

    spacing: 2
    opacity: active ? 1 : 0.45

    RowLayout {
        Layout.fillWidth: true
        spacing: 8

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            text: root.label
            elide: Text.ElideRight
            font.pixelSize: Oma.body
        }
        Label {
            objectName: root.key + "Value"
            text: root.valueText
            color: Oma.dim
            font.pixelSize: Oma.caption
            font.bold: true
        }
    }

    Slider {
        id: slider
        objectName: root.key + "Slider"
        Layout.fillWidth: true
        Layout.preferredHeight: 26
        leftPadding: 8
        rightPadding: 8
        from: root.from
        to: root.to
        stepSize: root.stepSize
        value: root.value
        // The keyboard belongs to the window's shortcuts.
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        onMoved: backend.set(root.key, value)
        onPressedChanged: if (!pressed) backend.commit()

        background: Item {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: slider.availableWidth
            height: 4

            Rectangle {
                anchors.fill: parent
                radius: height / 2
                color: Oma.selectedFill
            }
            Rectangle {
                x: slider.mirrored ? parent.width - width : 0
                width: slider.visualPosition * parent.width * (slider.mirrored ? -1 : 1) + (slider.mirrored ? parent.width : 0)
                height: parent.height
                radius: height / 2
                color: theme.foreground
            }
        }

        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * slider.availableWidth - width / 2
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: 14
            height: 14
            radius: 7
            color: theme.foreground
            border.width: 2
            border.color: theme.background
            scale: slider.hovered || slider.pressed ? 1.15 : 1
            Behavior on scale { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
        }
    }
}
