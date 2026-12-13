import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A section of the sound, laid out like the shell's panels: an icon and a
// bold title, a few controls beside it, a switch that turns that part on
// and off, and its settings below, on the faintest of the shell's fills.
Rectangle {
    id: panel

    required property string title
    property string glyph: ""
    // The setting the switch turns on and off; none means no switch.
    property string switchKey: ""
    property alias tools: tools.data
    default property alias content: body.data
    readonly property bool on: switchKey === "" || backend.settings[switchKey] === true

    radius: Math.min(8, theme.radius)
    color: Oma.normalFill
    border.width: 1
    border.color: Oma.separator
    implicitHeight: column.implicitHeight + 28
    implicitWidth: column.implicitWidth + 32

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 16
        anchors.topMargin: 12
        anchors.bottomMargin: 14
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: 34
            spacing: 10

            Text {
                visible: panel.glyph !== ""
                textFormat: Text.PlainText
                text: panel.glyph
                color: theme.foreground
                opacity: panel.on ? 1 : 0.5
                font.family: Oma.fontFamily
                font.pixelSize: Oma.title + 2
            }
            Label {
                text: panel.title
                font.pixelSize: Oma.subtitle
                font.bold: true
            }
            RowLayout {
                id: tools
                Layout.fillWidth: true
                spacing: 8
            }
            OmaSwitch {
                objectName: panel.switchKey + "Switch"
                visible: panel.switchKey !== ""
                checked: panel.on
                onToggled: backend.toggle(panel.switchKey)
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Oma.separator
        }

        ColumnLayout {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 6
        }
    }
}
