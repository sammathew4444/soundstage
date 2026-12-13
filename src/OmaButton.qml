import QtQuick
import QtQuick.Controls

// The shell's button: an outlined box in the foreground's tints, with an
// optional icon. Checked, it takes the selected fill and a solid border.
AbstractButton {
    id: root

    property string glyph: ""

    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    implicitHeight: 32
    implicitWidth: row.implicitWidth + 24
    font.family: Oma.fontFamily
    font.pixelSize: Oma.body

    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: root.checked ? Oma.selectedFill : root.down ? Oma.pressedFill : root.hovered ? Oma.hoverFill : Oma.normalFill
        border.width: root.checked ? Oma.selectedBorderWidth : root.hovered ? Oma.hoverBorderWidth : Oma.normalBorderWidth
        border.color: root.checked ? Oma.selectedBorder : root.hovered ? Oma.hoverBorder : Oma.normalBorder
        opacity: root.enabled ? 1 : 0.45
    }

    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight
        opacity: root.enabled ? 1 : 0.45

        Row {
            id: row
            anchors.centerIn: parent
            spacing: 8

            Text {
                visible: root.glyph !== ""
                textFormat: Text.PlainText
                text: root.glyph
                color: theme.foreground
                font.family: Oma.fontFamily
                font.pixelSize: Oma.subtitle
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                textFormat: Text.PlainText
                text: root.text
                color: theme.foreground
                font: root.font
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
