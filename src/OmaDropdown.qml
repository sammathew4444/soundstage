import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A ComboBox dressed as the shell's dropdown: an outlined box with the value
// and a chevron, and a list in the window's colors.
ComboBox {
    id: root

    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    implicitHeight: 32
    font.family: Oma.fontFamily
    font.pixelSize: Oma.body

    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: root.pressed ? Oma.pressedFill : root.hovered ? Oma.hoverFill : Oma.normalFill
        border.width: root.popup.visible ? Oma.selectedBorderWidth : root.hovered ? Oma.hoverBorderWidth : Oma.normalBorderWidth
        border.color: root.popup.visible ? Oma.selectedBorder : root.hovered ? Oma.hoverBorder : Oma.normalBorder
    }

    contentItem: Text {
        leftPadding: 12
        rightPadding: 30
        textFormat: Text.PlainText
        text: root.displayText
        color: theme.foreground
        font: root.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Text {
        x: root.mirrored ? 10 : root.width - width - 10
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: Oma.glyphs.chevron
        color: Oma.dim
        font.family: Oma.fontFamily
        font.pixelSize: Oma.subtitle
    }

    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        width: ListView.view.width
        height: 32
        highlighted: root.highlightedIndex === index
        contentItem: Text {
            textFormat: Text.PlainText
            text: option.modelData[root.textRole]
            color: theme.foreground
            font.family: Oma.fontFamily
            font.pixelSize: Oma.body
            font.bold: root.currentIndex === option.index
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            color: option.highlighted ? Oma.hoverFill : root.currentIndex === option.index ? Oma.selectedFill : "transparent"
        }
    }

    popup: Popup {
        y: root.height + 4
        width: root.width
        implicitHeight: Math.min(contentItem.implicitHeight + 8, 360)
        padding: 4
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
        }
        background: Rectangle {
            color: theme.background
            radius: Math.min(6, theme.radius)
            border.width: Math.max(1, Oma.normalBorderWidth)
            border.color: Oma.normalBorder
        }
    }
}
