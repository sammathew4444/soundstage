import QtQuick

// The shell's on/off switch: a track with a knob, square on a sharp theme
// and a pill on a rounded one, lit in the foreground when on.
Item {
    id: root

    property bool checked: false
    signal toggled()

    readonly property bool rounded: theme.radius > 0
    readonly property int trackHeight: 22
    readonly property int knobInset: 3

    implicitWidth: Math.round(trackHeight * 1.9)
    implicitHeight: trackHeight

    Rectangle {
        id: track
        anchors.fill: parent
        radius: root.rounded ? height / 2 : 0
        color: root.checked ? Oma.selectedFill : Oma.normalFill
        border.width: root.checked ? Oma.selectedBorderWidth : mouse.containsMouse ? Oma.hoverBorderWidth : Oma.normalBorderWidth
        border.color: root.checked ? Oma.selectedBorder : mouse.containsMouse ? Oma.hoverBorder : Oma.normalBorder
        Behavior on color { ColorAnimation { duration: 120 } }

        Rectangle {
            width: root.trackHeight - root.knobInset * 2
            height: width
            radius: root.rounded ? height / 2 : 0
            y: root.knobInset
            // Mirrored, the knob is thrown toward the left when on.
            x: root.checked !== root.LayoutMirroring.enabled ? track.width - width - root.knobInset : root.knobInset
            color: root.checked ? Oma.selectedColor : Oma.dim
            Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.toggled()
    }
}
