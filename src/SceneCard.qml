import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A scene or saved preset on the strip at the top, in the shell's control
// states: its icon, what it's called, what it sounds like, and the key that
// picks it. The one playing takes the selected fill and a solid border.
Rectangle {
    id: card

    required property string title
    property string glyph: ""
    property string detail: ""
    property string hint: ""
    property bool current: false
    property bool removable: false
    signal picked()
    signal removed()

    implicitWidth: 136
    implicitHeight: 96
    radius: Math.min(6, theme.radius)
    color: current ? Oma.selectedFill : tap.pressed ? Oma.pressedFill : hover.hovered ? Oma.hoverFill : Oma.normalFill
    border.width: current ? Oma.selectedBorderWidth : hover.hovered ? Oma.hoverBorderWidth : 0
    border.color: current ? Oma.selectedBorder : hover.hovered ? Oma.hoverBorder : "transparent"

    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler { id: tap; onTapped: card.picked() }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        anchors.leftMargin: 12
        spacing: 1

        Text {
            Layout.bottomMargin: 2
            textFormat: Text.PlainText
            text: card.glyph
            color: card.current ? Oma.selectedColor : theme.foreground
            opacity: card.current ? 1 : 0.7
            font.family: Oma.fontFamily
            font.pixelSize: Oma.title + 2
        }
        Item { Layout.fillHeight: true }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            Layout.rightMargin: card.removable ? 16 : 0
            text: card.title
            font.pixelSize: Oma.body
            font.bold: true
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            visible: text !== ""
            text: card.detail
            font.pixelSize: Oma.caption
            color: Oma.dim
            // Two short lines read better than one cut off.
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            lineHeight: 0.95
        }
    }

    Label {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 10
        visible: card.hint !== "" && !card.removable
        text: card.hint
        font.pixelSize: Oma.caption
        font.bold: true
        color: Oma.dim
    }

    // Saved presets can go; the built-in scenes stay.
    Label {
        objectName: "remove"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 4
        visible: card.removable && hover.hovered
        text: "×"
        padding: 4
        font.pixelSize: Oma.title
        color: removeHover.hovered ? theme.colors.red : Oma.dim
        HoverHandler { id: removeHover }
        TapHandler { onTapped: card.removed() }
    }
}
