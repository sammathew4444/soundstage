import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Soundstage in the bar. The icon is lit while the effects run and dim while
// they're off. Left click opens a card with the switch, the scenes, the
// reverb amount and the echo and equalizer; right click turns the effects on
// or off; the wheel adds or takes away reverb.
//
// The widget reads Soundstage's own settings file and follows it as it
// changes, so the bar, the app and the command line always agree. Every
// change goes through the `soundstage` command, which starts and stops the
// engine and saves the settings.
BarWidget {
  id: root
  moduleName: "sam.soundstage"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  readonly property string configDir: (Quickshell.env("XDG_CONFIG_HOME") || (Quickshell.env("HOME") + "/.config")) + "/soundstage"
  readonly property var sceneIds: ["studio", "living", "club", "bigroom", "hall", "arena", "cathedral", "plate", "canyon"]

  property var settings: ({})
  property var presets: []
  property bool popupOpen: false
  // The level the wheel has asked for but the settings file doesn't show yet,
  // so quick turns add up rather than each starting from the old value.
  property real pendingReverb: -1

  readonly property bool effectsOn: settings.enabled === true
  readonly property string scene: String(settings.scene || "")
  readonly property real reverbLevel: pendingReverb >= 0 ? pendingReverb : Number(settings.reverbLevel || 0)

  function close() { popupOpen = false }

  // Preset names come from a file anyone can edit; keep anything shaped like
  // markup out of sinks whose text format the widget can't set.
  function plain(text) {
    return String(text).replace(/</g, "‹").replace(/>/g, "›").slice(0, 60)
  }

  function sceneName(id) {
    if (id.startsWith("preset:"))
      return plain(id.slice(7))
    if (sceneIds.indexOf(id) >= 0)
      return strings.t("scene." + id)
    return strings.t("status.custom")
  }

  // Arguments go to the command as a list, never through a shell, so a
  // preset name can't become part of a command line.
  function soundstage(args) {
    Quickshell.execDetached(["soundstage"].concat(args))
  }

  function setReverb(level) {
    const clamped = Math.max(0, Math.min(100, Math.round(level)))
    pendingReverb = clamped
    soundstage(["set", "reverbLevel", String(clamped)])
  }

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  FileView {
    path: root.configDir + "/settings.json"
    watchChanges: true
    printErrors: false
    onLoaded: {
      let parsed = {}
      try { parsed = JSON.parse(text()) } catch (e) { parsed = {} }
      root.settings = parsed && typeof parsed === "object" ? parsed : {}
      root.pendingReverb = -1
    }
    onLoadFailed: root.settings = ({})
    onFileChanged: reload()
  }

  FileView {
    path: root.configDir + "/presets.json"
    watchChanges: true
    printErrors: false
    onLoaded: {
      let parsed = {}
      try { parsed = JSON.parse(text()) } catch (e) { parsed = {} }
      root.presets = parsed && typeof parsed === "object" ? Object.keys(parsed).slice(0, 24) : []
    }
    onLoadFailed: root.presets = []
    onFileChanged: reload()
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "󰗅"
    dimmed: !root.effectsOn
    tooltipText: root.effectsOn ? strings.t("tooltip.on").arg(root.sceneName(root.scene)) : strings.t("tooltip.off")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton)
        root.soundstage([root.effectsOn ? "off" : "on"])
      else
        root.popupOpen = !root.popupOpen
    }
    onWheelMoved: function(delta) {
      root.setReverb(root.reverbLevel + (delta > 0 ? 5 : -5))
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(330))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(8)

      Item {
        width: parent.width
        height: Math.max(heading.implicitHeight, power.implicitHeight)

        Column {
          id: heading
          anchors.left: parent.left
          anchors.right: power.left
          anchors.rightMargin: Style.space(10)
          anchors.verticalCenter: parent.verticalCenter
          spacing: Style.space(2)

          Text {
            width: parent.width
            textFormat: Text.PlainText
            text: "Soundstage"
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.subtitle
            font.bold: true
          }
          Text {
            width: parent.width
            textFormat: Text.PlainText
            text: root.effectsOn ? strings.t("status.on").arg(root.sceneName(root.scene)) : strings.t("status.off")
            color: Commons.Color.popups.text
            opacity: 0.7
            elide: Text.ElideRight
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
          }
        }

        ToggleSwitch {
          id: power
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          checked: root.effectsOn
          onToggled: root.soundstage([root.effectsOn ? "off" : "on"])
        }
      }

      Text {
        textFormat: Text.PlainText
        text: strings.t("scenes")
        color: Commons.Color.popups.text
        opacity: 0.7
        font.family: Style.font.family
        font.pixelSize: Style.font.caption
      }

      Grid {
        id: scenes
        width: parent.width
        columns: 3
        spacing: Style.space(6)

        Repeater {
          model: root.sceneIds
          delegate: Button {
            required property string modelData
            width: (scenes.width - scenes.spacing * 2) / 3
            text: root.sceneName(modelData)
            selected: root.scene === modelData
            bordered: true
            onClicked: root.soundstage(["scene", modelData])
          }
        }
      }

      Text {
        visible: root.presets.length > 0
        textFormat: Text.PlainText
        text: strings.t("presets")
        color: Commons.Color.popups.text
        opacity: 0.7
        font.family: Style.font.family
        font.pixelSize: Style.font.caption
      }

      Flow {
        visible: root.presets.length > 0
        width: parent.width
        spacing: Style.space(6)

        Repeater {
          model: root.presets
          delegate: Button {
            required property string modelData
            text: root.plain(modelData)
            selected: root.scene === "preset:" + modelData
            bordered: true
            onClicked: root.soundstage(["preset", modelData])
          }
        }
      }

      Item {
        width: parent.width
        height: reverbLabel.implicitHeight

        Text {
          id: reverbLabel
          anchors.left: parent.left
          textFormat: Text.PlainText
          text: strings.t("reverb")
          color: Commons.Color.popups.text
          opacity: 0.7
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
        }
        Text {
          anchors.right: parent.right
          textFormat: Text.PlainText
          text: Commons.I18n.formatNumber(Math.round(root.reverbLevel)) + "%"
          color: Commons.Color.popups.text
          opacity: 0.7
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
        }
      }

      PanelSlider {
        bar: root.bar
        width: parent.width
        minimum: 0
        maximum: 100
        step: 5
        integer: true
        value: root.reverbLevel
        // Only where the drag ends: each change is a command.
        onReleased: function(v) { root.setReverb(v) }
      }

      Toggle {
        width: parent.width
        label: strings.t("echo")
        checked: root.settings.echoOn === true
        onClicked: root.soundstage(["set", "echoOn", root.settings.echoOn === true ? "false" : "true"])
      }

      Toggle {
        width: parent.width
        label: strings.t("equalizer")
        checked: root.settings.eqOn === true
        onClicked: root.soundstage(["set", "eqOn", root.settings.eqOn === true ? "false" : "true"])
      }

      Button {
        width: parent.width
        text: strings.t("open")
        bordered: true
        onClicked: {
          root.close()
          Quickshell.execDetached(["omarchy-launch-or-focus", "soundstage"])
        }
      }
    }
  }
}
