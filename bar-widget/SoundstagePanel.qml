import QtQuick
import QtQuick.Controls
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons

// Soundstage in the bar, built like the shell's own audio and bluetooth
// panels: an icon that is lit while the effects run and dim while they're
// off, and a keyboard-driven panel with a hero and its power switch, the
// scenes and saved presets as rows, the reverb amount, the echo and the
// equalizer, and a way into the full app.
//
// Mouse: left click opens the panel, right click turns the effects on or
// off, the wheel adds or takes away reverb. Keyboard, once open: j/k or the
// arrows move, h/l or Left/Right change the reverb, Enter or Space picks,
// 1-9 pick a scene, Esc closes. `omarchy-shell sam.soundstage toggle` opens
// it from a key binding.
//
// The widget reads Soundstage's own settings file and follows it as it
// changes, so the bar, the app and the command line always agree. Every
// change goes through the `soundstage` command, which starts and stops the
// engine and saves the settings.
Panel {
  id: root
  moduleName: "sam.soundstage"
  ipcTarget: "sam.soundstage"

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  readonly property string configDir: (Quickshell.env("XDG_CONFIG_HOME") || (Quickshell.env("HOME") + "/.config")) + "/soundstage"
  readonly property var sceneIds: ["studio", "living", "club", "bigroom", "hall", "arena", "cathedral", "plate", "canyon"]
  readonly property var sceneGlyphs: ({
    studio: "\u{F0370}",     // md-microphone_variant
    living: "\u{F04B9}",     // md-sofa
    club: "\u{F1056}",       // md-party_popper
    bigroom: "\u{F0F81}",    // md-warehouse
    hall: "\u{F050D}",       // md-theater
    arena: "\u{F0FF9}",      // md-stadium
    cathedral: "\u{F0144}",  // md-church
    plate: "\u{F095B}",      // md-sine_wave
    canyon: "\u{F02F5}"      // md-image_filter_hdr
  })
  readonly property string iconGlyph: "\u{F05C5}"    // md-surround_sound
  readonly property string presetGlyph: "\u{F075A}"  // md-music
  readonly property string openGlyph: "\u{F03CC}"    // md-open_in_new

  property var settings: ({})
  property var presets: []
  // The level the wheel or keys asked for that the settings file doesn't
  // show yet, so quick turns add up instead of each starting from the old one.
  property real pendingReverb: -1
  property real wheelAccumulator: 0

  readonly property bool effectsOn: settings.enabled === true
  readonly property string scene: String(settings.scene || "")
  readonly property real reverbLevel: pendingReverb >= 0 ? pendingReverb : Number(settings.reverbLevel || 0)

  // One list of everything the keyboard cursor can land on, top to bottom.
  readonly property var targets: {
    var list = ["power"]
    for (var i = 0; i < sceneIds.length; i++) list.push("scene:" + sceneIds[i])
    for (var j = 0; j < presets.length; j++) list.push("preset:" + presets[j])
    return list.concat(["reverb", "echo", "eq", "open"])
  }
  property int cursorIndex: 1
  property bool cursorActive: false
  readonly property string cursorTarget: cursorActive ? (targets[cursorIndex] || "") : ""

  readonly property color hoverFill: Style.hoverFillFor(root.bar ? root.bar.foreground : Commons.Color.foreground, Commons.Color.accent)
  readonly property color selectedFill: Style.selectedFillFor(root.bar ? root.bar.foreground : Commons.Color.foreground, Commons.Color.accent)
  readonly property color foreground: root.bar ? root.bar.foreground : Commons.Color.foreground
  readonly property color dim: Qt.darker(foreground, 1.4)
  readonly property string fontFamily: root.bar ? root.bar.fontFamily : Style.font.family

  // Preset names come from a file anyone can edit; keep anything shaped like
  // markup out of sinks whose text format the widget can't set.
  function plain(text) {
    return String(text).replace(/</g, "‹").replace(/>/g, "›").slice(0, 60)
  }

  function sceneName(id) {
    if (id.indexOf("preset:") === 0) return plain(id.slice(7))
    if (sceneIds.indexOf(id) >= 0) return strings.t("scene." + id)
    return strings.t("status.custom")
  }

  // Arguments go to the command as a list, never through a shell, so a
  // preset name can't become part of a command line.
  function soundstage(args) {
    Quickshell.execDetached(["soundstage"].concat(args))
  }

  function togglePower() { soundstage([effectsOn ? "off" : "on"]) }

  function setReverb(level) {
    var clamped = Math.max(0, Math.min(100, Math.round(level / 5) * 5))
    if (clamped === Math.round(reverbLevel)) return
    pendingReverb = clamped
    soundstage(["set", "reverbLevel", String(clamped)])
  }

  function toggleSetting(key) {
    soundstage(["set", key, settings[key] === true ? "false" : "true"])
  }

  function activate(target) {
    if (target === "power") togglePower()
    else if (target.indexOf("scene:") === 0) soundstage(["scene", target.slice(6)])
    else if (target.indexOf("preset:") === 0) soundstage(["preset", target.slice(7)])
    else if (target === "echo") toggleSetting("echoOn")
    else if (target === "eq") toggleSetting("eqOn")
    else if (target === "open") openApp()
  }

  function openApp() {
    close()
    Quickshell.execDetached(["omarchy-launch-or-focus", "soundstage"])
  }

  function pointAt(target) {
    var i = targets.indexOf(target)
    if (i < 0) return
    cursorIndex = i
    cursorActive = true
  }

  function moveCursor(dy) {
    cursorIndex = Math.max(0, Math.min(targets.length - 1, cursorIndex + dy))
  }

  // The panel opens on the scene that's playing, where a first key press
  // reveals the cursor.
  onOpenedChanged: {
    if (!opened) return
    cursorActive = false
    var current = targets.indexOf(scene.indexOf("preset:") === 0 ? scene : "scene:" + scene)
    cursorIndex = current >= 0 ? current : 1
    Qt.callLater(resetScroll)
  }
  onTargetsChanged: cursorIndex = Math.min(cursorIndex, targets.length - 1)

  function resetScroll() {
    var area = panel.loadedContent ? panel.loadedContent.scrollArea : null
    if (area && area.contentItem && area.contentItem.contentY !== undefined) area.contentItem.contentY = 0
  }

  // Keep the keyboard cursor's row on screen when the panel scrolls.
  function ensureVisible(item) {
    var area = panel.loadedContent ? panel.loadedContent.scrollArea : null
    if (!item || !area) return
    var flick = area.contentItem
    if (!flick || flick.contentY === undefined) return
    var margin = 6
    var maxY = Math.max(0, (flick.contentHeight || 0) - flick.height)
    var top = item.mapToItem(flick.contentItem || flick, 0, 0).y
    var bottom = top + item.height
    if (top < flick.contentY + margin) flick.contentY = Math.max(0, Math.min(maxY, top - margin))
    else if (bottom > flick.contentY + flick.height - margin)
      flick.contentY = Math.max(0, Math.min(maxY, bottom + margin - flick.height))
  }

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  // A widget re-created when the plugin reloads can find its files already
  // read by the instance before it and never hear that they loaded, so it
  // reads them itself once it exists.
  Component.onCompleted: {
    settingsFile.reload()
    presetsFile.reload()
  }

  FileView {
    id: settingsFile
    path: root.configDir + "/settings.json"
    watchChanges: true
    printErrors: false
    onLoaded: {
      var parsed = {}
      try { parsed = JSON.parse(text()) } catch (e) { parsed = {} }
      root.settings = parsed && typeof parsed === "object" ? parsed : {}
      root.pendingReverb = -1
    }
    onLoadFailed: root.settings = ({})
    onFileChanged: reload()
  }

  FileView {
    id: presetsFile
    path: root.configDir + "/presets.json"
    watchChanges: true
    printErrors: false
    onLoaded: {
      var parsed = {}
      try { parsed = JSON.parse(text()) } catch (e) { parsed = {} }
      root.presets = parsed && typeof parsed === "object" ? Object.keys(parsed).slice(0, 24) : []
    }
    onLoadFailed: root.presets = []
    onFileChanged: reload()
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.iconGlyph
    dimmed: !root.effectsOn
    tooltipText: root.opened ? "" : root.effectsOn
      ? strings.t("tooltip.on").arg(root.sceneName(root.scene))
      : strings.t("tooltip.off")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) root.togglePower()
      else root.toggle()
    }
    onWheelMoved: function(delta) {
      var wheel = Util.wheelSteps(root.wheelAccumulator, delta)
      root.wheelAccumulator = wheel.remainder
      if (wheel.steps !== 0) root.setReverb(root.reverbLevel + wheel.steps * 5)
    }
  }

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Style.space(360))
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight, Style.space(720))

    content: PanelKeyCatcher {
      id: keys
      property alias scrollArea: scrollArea
      implicitHeight: column.implicitHeight
      anchors.fill: parent

      onMoveRequested: function(dx, dy) {
        if (!root.cursorActive) { root.cursorActive = true; return }
        if (dy !== 0) root.moveCursor(dy)
        else if (dx !== 0 && root.cursorTarget === "reverb") root.setReverb(root.reverbLevel + dx * 5)
      }
      onActivateRequested: if (root.cursorActive) root.activate(root.cursorTarget)
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }
      onTextKey: function(t) {
        var n = parseInt(t, 10)
        if (n >= 1 && n <= root.sceneIds.length) root.soundstage(["scene", root.sceneIds[n - 1]])
      }

      ScrollView {
        id: scrollArea
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: column.implicitHeight > height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
        Binding {
          target: scrollArea.contentItem
          property: "interactive"
          value: column.implicitHeight > scrollArea.height
        }

        Column {
          id: column
          width: scrollArea.availableWidth
          spacing: Style.space(14)

          // ---------- Hero: icon · title and what's playing · power ----------
          Item {
            width: parent.width
            implicitHeight: Math.max(heroIcon.implicitHeight, heroLabels.implicitHeight, power.implicitHeight)

            Text {
              id: heroIcon
              textFormat: Text.PlainText
              text: root.iconGlyph
              color: root.foreground
              font.family: root.fontFamily
              font.pixelSize: Style.font.display
              opacity: root.effectsOn ? 1 : 0.5
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
            }

            ToggleSwitch {
              id: power
              checked: root.effectsOn
              hasCursor: root.cursorTarget === "power"
              foreground: root.foreground
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              onHovered: function(on) { if (on) root.pointAt("power") }
              onToggled: root.togglePower()

              PanelToolTip {
                visible: power.containsMouse
                text: root.effectsOn ? strings.t("power.off") : strings.t("power.on")
                fontFamily: root.fontFamily
              }
            }

            Column {
              id: heroLabels
              anchors.left: heroIcon.right
              anchors.leftMargin: Style.heroTitleInset(heroIcon.width)
              anchors.right: parent.right
              anchors.rightMargin: power.width + Style.space(12)
              anchors.verticalCenter: parent.verticalCenter
              spacing: Style.space(2)

              Text {
                width: parent.width
                textFormat: Text.PlainText
                text: "Soundstage"
                color: root.foreground
                font.family: root.fontFamily
                font.pixelSize: Style.font.title
                font.bold: true
                elide: Text.ElideRight
              }
              Text {
                width: parent.width
                textFormat: Text.PlainText
                text: (root.effectsOn ? root.sceneName(root.scene) : strings.t("status.off")).toUpperCase()
                color: root.dim
                font.family: root.fontFamily
                font.pixelSize: Style.font.caption
                font.bold: true
                font.letterSpacing: 1.2
                elide: Text.ElideRight
              }
            }
          }

          // ---------- Scenes and presets ----------
          PanelSeparator { foreground: root.foreground }

          Column {
            width: parent.width
            spacing: Style.space(2)

            PanelSectionHeader {
              text: strings.t("scenes")
              foreground: root.foreground
              fontFamily: root.fontFamily
              bottomPadding: Style.space(4)
            }

            Repeater {
              model: root.sceneIds
              delegate: ChoiceRow {
                required property string modelData
                required property int index
                width: column.width
                target: "scene:" + modelData
                glyph: root.sceneGlyphs[modelData] || ""
                label: root.sceneName(modelData)
                detail: strings.t("detail." + modelData)
                hint: String(index + 1)
                isCurrent: root.scene === modelData
              }
            }
          }

          Column {
            width: parent.width
            spacing: Style.space(2)
            visible: root.presets.length > 0

            PanelSectionHeader {
              text: strings.t("presets")
              foreground: root.foreground
              fontFamily: root.fontFamily
              bottomPadding: Style.space(4)
            }

            Repeater {
              model: root.presets
              delegate: ChoiceRow {
                required property string modelData
                width: column.width
                target: "preset:" + modelData
                glyph: root.presetGlyph
                label: root.plain(modelData)
                isCurrent: root.scene === "preset:" + modelData
              }
            }
          }

          // ---------- Reverb amount ----------
          PanelSeparator { foreground: root.foreground }

          Column {
            width: parent.width
            spacing: Style.space(6)

            Item {
              width: parent.width
              implicitHeight: Math.max(reverbHeader.implicitHeight, reverbValue.implicitHeight)

              PanelSectionHeader {
                id: reverbHeader
                text: strings.t("reverb")
                foreground: root.foreground
                fontFamily: root.fontFamily
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
              }
              Text {
                id: reverbValue
                textFormat: Text.PlainText
                text: Commons.I18n.formatNumber(Math.round(reverbSlider.dragging ? reverbSlider.liveValue : root.reverbLevel)) + "%"
                color: root.dim
                font.family: root.fontFamily
                font.pixelSize: Style.font.caption
                font.bold: true
                anchors.right: parent.right
                anchors.rightMargin: Style.space(6)
                anchors.verticalCenter: parent.verticalCenter
              }
            }

            CursorSurface {
              id: reverbRow
              width: parent.width
              height: reverbSlider.implicitHeight + Style.spacing.controlGap
              hasCursor: root.cursorTarget === "reverb"
              onHasCursorChanged: if (hasCursor) root.ensureVisible(reverbRow)
              foreground: root.foreground
              outline: true

              PanelSlider {
                id: reverbSlider
                bar: root.bar
                anchors.fill: parent
                anchors.leftMargin: Style.space(6)
                anchors.rightMargin: Style.space(6)
                minimum: 0
                maximum: 100
                step: 5
                integer: true
                value: root.reverbLevel
                opacity: root.settings.reverbOn === false ? 0.5 : 1
                // Only where the drag ends: each change is a command.
                onReleased: function(v) { root.setReverb(v) }
              }

              HoverHandler { onHoveredChanged: if (hovered) root.pointAt("reverb") }
            }
          }

          // ---------- Echo and equalizer ----------
          PanelSeparator { foreground: root.foreground }

          Column {
            width: parent.width
            spacing: Style.space(6)

            Toggle {
              id: echoToggle
              width: parent.width
              label: strings.t("echo")
              description: strings.t("echo.description")
              checked: root.settings.echoOn === true
              hasCursor: root.cursorTarget === "echo"
              onHasCursorChanged: if (hasCursor) root.ensureVisible(echoToggle)
              foreground: root.foreground
              fontFamily: root.fontFamily
              onHovered: function(on) { if (on) root.pointAt("echo") }
              onClicked: root.toggleSetting("echoOn")
            }

            Toggle {
              id: eqToggle
              width: parent.width
              label: strings.t("equalizer")
              description: strings.t("equalizer.description").arg(root.eqName())
              checked: root.settings.eqOn === true
              hasCursor: root.cursorTarget === "eq"
              onHasCursorChanged: if (hasCursor) root.ensureVisible(eqToggle)
              foreground: root.foreground
              fontFamily: root.fontFamily
              onHovered: function(on) { if (on) root.pointAt("eq") }
              onClicked: root.toggleSetting("eqOn")
            }
          }

          PanelSeparator { foreground: root.foreground }

          ChoiceRow {
            width: column.width
            target: "open"
            glyph: root.openGlyph
            label: strings.t("open")
            detail: strings.t("open.detail")
          }
        }
      }
    }
  }

  function eqName() {
    var id = String(settings.eqPreset || "flat")
    var known = ["flat", "bass", "treble", "vocal", "loudness", "rock", "electronic", "acoustic", "night", "podcast"]
    return known.indexOf(id) >= 0 ? strings.t("eq." + id) : strings.t("status.custom")
  }

  // A row to pick: a scene, a preset, or opening the app. The one playing
  // takes the selected fill, the keyboard cursor and the pointer the hover one.
  component ChoiceRow: CursorSurface {
    id: row
    property string target: ""
    property string glyph: ""
    property string label: ""
    property string detail: ""
    property string hint: ""
    property bool isCurrent: false

    hasCursor: root.cursorTarget === target
    onHasCursorChanged: if (hasCursor) root.ensureVisible(row)
    current: isCurrent
    foreground: root.foreground
    fill: root.hoverFill
    currentFill: root.selectedFill
    implicitHeight: inner.implicitHeight + Style.spacing.md

    Row {
      id: inner
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.verticalCenter: parent.verticalCenter
      anchors.leftMargin: Style.space(6)
      anchors.rightMargin: Style.space(8)
      spacing: Style.space(8)

      Text {
        textFormat: Text.PlainText
        text: row.glyph
        color: root.foreground
        opacity: row.isCurrent ? 1 : 0.75
        font.family: root.fontFamily
        font.pixelSize: Style.font.title
        width: Style.space(22)
        horizontalAlignment: Text.AlignHCenter
        anchors.verticalCenter: parent.verticalCenter
      }

      Text {
        id: rowLabel
        textFormat: Text.PlainText
        text: row.label
        color: root.foreground
        font.family: root.fontFamily
        font.pixelSize: Style.font.body
        font.bold: row.isCurrent
        elide: Text.ElideRight
        width: Math.min(implicitWidth, parent.width - Style.space(30) - rowDetail.width - Style.space(8))
        anchors.verticalCenter: parent.verticalCenter
      }

      Item {
        width: Math.max(0, parent.width - Style.space(22) - rowLabel.width - rowDetail.width - parent.spacing * 3)
        height: 1
      }

      Text {
        id: rowDetail
        textFormat: Text.PlainText
        text: row.hasCursor && row.hint !== "" ? row.hint : row.detail
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.caption
        font.bold: row.hasCursor && row.hint !== ""
        anchors.verticalCenter: parent.verticalCenter
      }
    }

    MouseArea {
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onContainsMouseChanged: if (containsMouse) root.pointAt(row.target)
      onClicked: root.activate(row.target)
    }
  }
}
