import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A panel for one part of the sound: a title, a few controls beside it, a
// switch that turns that part on and off, and its settings below.
Rectangle {
    id: panel

    required property string title
    // The setting the switch turns on and off; none means no switch.
    property string switchKey: ""
    property alias tools: tools.data
    default property alias content: body.data
    readonly property bool on: switchKey === "" || backend.settings[switchKey] === true

    radius: theme.radius
    color: Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))
    implicitHeight: column.implicitHeight + 28
    implicitWidth: column.implicitWidth + 28

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 14
        anchors.topMargin: 8
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: 40
            spacing: 10

            Label {
                text: panel.title
                font.pixelSize: 15
                font.bold: true
            }
            RowLayout {
                id: tools
                Layout.fillWidth: true
                spacing: 8
            }
            Switch {
                objectName: panel.switchKey + "Switch"
                visible: panel.switchKey !== ""
                checked: panel.on
                focusPolicy: Qt.NoFocus
                onToggled: backend.toggle(panel.switchKey)
            }
        }

        ColumnLayout {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 6
        }
    }
}
