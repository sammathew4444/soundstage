import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A scene or saved preset on the strip at the top: what it's called, what it
// sounds like, and the key that picks it.
Rectangle {
    id: card

    required property string title
    property string detail: ""
    property string hint: ""
    property bool current: false
    property bool removable: false
    signal picked()
    signal removed()

    readonly property color surface: Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06))

    implicitWidth: 136
    implicitHeight: 72
    radius: theme.radius
    color: current ? Qt.tint(theme.background, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16))
                   : hover.hovered ? Qt.tint(surface, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05))
                                   : surface
    border.width: current ? 2 : 1
    border.color: current ? theme.accent : "transparent"

    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: card.picked() }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        anchors.leftMargin: 12
        spacing: 2

        Label {
            Layout.fillWidth: true
            Layout.rightMargin: card.removable ? 16 : 0
            text: card.title
            font.pixelSize: 14
            font.bold: true
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: card.detail
            font.pixelSize: 12
            color: theme.colors.muted
            elide: Text.ElideRight
        }
        Item { Layout.fillHeight: true }
    }

    Label {
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: 8
        visible: card.hint !== "" && !card.removable
        text: card.hint
        font.pixelSize: 11
        color: theme.colors.muted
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
        font.pixelSize: 16
        color: removeHover.hovered ? theme.colors.red : theme.colors.muted
        HoverHandler { id: removeHover }
        TapHandler { onTapped: card.removed() }
    }
}
