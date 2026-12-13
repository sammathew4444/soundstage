import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1220
    height: 840
    minimumWidth: 1000
    minimumHeight: 740
    visible: true
    title: "Soundstage"
    color: theme.background
    // The shell's family and size, which every control below inherits.
    font.family: Oma.fontFamily
    font.pixelSize: Oma.body

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Single-key shortcuts are off while the preset name is being typed.
    readonly property bool typing: presetDialog.opened
    readonly property var settings: backend.settings

    // Numbers in the language's own format. Reading translator.language
    // makes every binding that formats one follow a switch.
    function num(value, digits) {
        void translator.language
        return Number(value).toLocaleString(Qt.locale(), 'f', digits)
    }
    function signed(value, digits) {
        return (value > 0 ? "+" : "") + num(value, digits)
    }
    function percent(value) { return qsTr("%1%").arg(num(value, 0)) }
    function ms(value) { return qsTr("%1 ms").arg(num(value, 0)) }
    function hz(value) {
        return value >= 1000 ? qsTr("%1 kHz").arg(num(value / 1000, value >= 10000 ? 0 : 1))
                             : qsTr("%1 Hz").arg(num(value, 0))
    }
    function db(value) { return qsTr("%1 dB").arg(signed(value, 1)) }

    function sceneName(id) {
        void translator.language
        switch (id) {
        case "studio": return qsTr("Studio")
        case "living": return qsTr("Living room")
        case "club": return qsTr("Club")
        case "bigroom": return qsTr("Big room")
        case "hall": return qsTr("Concert hall")
        case "arena": return qsTr("Live arena")
        case "cathedral": return qsTr("Cathedral")
        case "plate": return qsTr("Plate")
        case "canyon": return qsTr("Canyon")
        }
        return id
    }
    function sceneDetail(id) {
        void translator.language
        switch (id) {
        case "studio": return qsTr("Tight and close")
        case "living": return qsTr("Small and warm")
        case "club": return qsTr("Low and bassy")
        case "bigroom": return qsTr("Open and airy")
        case "hall": return qsTr("Rich and long")
        case "arena": return qsTr("Far-wall echoes")
        case "cathedral": return qsTr("Vast and stony")
        case "plate": return qsTr("Bright shimmer")
        case "canyon": return qsTr("Echoes back")
        }
        return ""
    }
    // Rooms share their scene's name, but a canyon is not a room.
    function roomName(id) { return sceneName(id) }
    function modName(id) {
        switch (id) {
        case "chorus": return qsTr("Chorus")
        case "flanger": return qsTr("Flanger")
        case "vibrato": return qsTr("Vibrato")
        case "choir": return qsTr("Choir")
        }
        return id
    }
    function modDetail(id) {
        switch (id) {
        case "chorus": return qsTr("Thicker and wider, as if more players joined in")
        case "flanger": return qsTr("A sweeping whoosh, like a jet passing")
        case "vibrato": return qsTr("The pitch itself wavers")
        case "choir": return qsTr("A crowd singing along with the voice it picks out of the song")
        }
        return ""
    }
    function eqName(id) {
        void translator.language
        switch (id) {
        case "flat": return qsTr("Flat")
        case "bass": return qsTr("Bass boost")
        case "treble": return qsTr("Treble boost")
        case "vocal": return qsTr("Vocal")
        case "loudness": return qsTr("Loudness")
        case "rock": return qsTr("Rock")
        case "electronic": return qsTr("Electronic")
        case "acoustic": return qsTr("Acoustic")
        case "night": return qsTr("Late night")
        case "podcast": return qsTr("Podcast")
        }
        return qsTr("Custom")
    }
    function errorText(code) {
        void translator.language
        switch (code) {
        case "missing-pipewire": return qsTr("PipeWire isn't installed, so there is nothing to run the effects on.")
        case "missing-systemd": return qsTr("The systemd user session isn't available, so the effects can't run.")
        case "write-failed": return qsTr("Couldn't write the effects engine's files.")
        case "failed": return qsTr("The effects engine stopped. See journalctl --user -u soundstage-engine.")
        }
        return code
    }
    function statusText() {
        void translator.language
        if (backend.error !== "")
            return errorText(backend.error)
        if (!backend.enabled)
            return qsTr("Off. Everything plays untouched.")
        if (backend.busy && !backend.running)
            return qsTr("Starting…")
        if (!backend.running)
            return qsTr("On, but the engine isn't running. Switch it off and on to start it again.")
        if (backend.bypass)
            return qsTr("Comparing: you are hearing the original sound.")
        return backend.output !== "" ? qsTr("On, playing through %1.").arg(backend.output)
                                     : qsTr("On.")
    }

    // The scenes, then the presets the listener saved.
    readonly property var cards: {
        const list = backend.scenes.map((id, i) => ({ id: id, kind: "scene", hint: i < 9 ? String(i + 1) : "" }))
        for (const name of backend.presets)
            list.push({ id: name, kind: "preset", hint: "" })
        return list
    }
    function cardIsCurrent(card) {
        return card.kind === "scene" ? settings.scene === card.id
                                     : card.kind === "preset" && settings.scene === "preset:" + card.id
    }
    function stepScene(step) {
        const scenes = backend.scenes
        const at = scenes.indexOf(settings.scene)
        const next = at < 0 ? (step > 0 ? 0 : scenes.length - 1) : (at + step + scenes.length) % scenes.length
        backend.applyScene(scenes[next])
    }

    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: !win.typing; onActivated: backend.togglePower() }
    Shortcut { sequence: "B"; enabled: !win.typing && backend.enabled; onActivated: backend.setBypass(!backend.bypass) }
    Shortcut { sequence: "R"; enabled: !win.typing; onActivated: backend.toggle("reverbOn") }
    Shortcut { sequence: "E"; enabled: !win.typing; onActivated: backend.toggle("echoOn") }
    Shortcut { sequence: "G"; enabled: !win.typing; onActivated: backend.toggle("eqOn") }
    Shortcut { sequence: "M"; enabled: !win.typing && backend.modulationAvailable; onActivated: backend.toggle("modOn") }
    Shortcut {
        sequence: "V"
        enabled: !win.typing && backend.modulationAvailable && win.settings.modOn === true && win.settings.modMode === "choir"
        onActivated: backend.toggle("modListen")
    }
    Shortcut { sequence: "]"; enabled: !win.typing; onActivated: backend.nudge("reverbLevel", 5) }
    Shortcut { sequence: "["; enabled: !win.typing; onActivated: backend.nudge("reverbLevel", -5) }
    Shortcut { sequence: "Right"; enabled: !win.typing; onActivated: win.stepScene(1) }
    Shortcut { sequence: "Left"; enabled: !win.typing; onActivated: win.stepScene(-1) }
    Shortcut { sequences: [StandardKey.Undo]; enabled: !win.typing; onActivated: backend.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Shift+Z"]; enabled: !win.typing; onActivated: backend.redo() }
    Shortcut { sequence: "Ctrl+S"; enabled: !win.typing; onActivated: presetDialog.open() }
    Repeater {
        model: Math.min(9, backend.scenes.length)
        delegate: Item {
            required property int index
            Shortcut {
                sequence: String(index + 1)
                enabled: !win.typing
                onActivated: backend.applyScene(backend.scenes[index])
            }
        }
    }

    // The service may have stopped or started while the window was away.
    onActiveChanged: if (active) backend.refresh()

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            anchors.topMargin: 14
            spacing: 14

            // What's on, and where the sound goes: the shell's panel hero, an
            // icon, the title and a status line in small capitals.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Text {
                    textFormat: Text.PlainText
                    text: Oma.glyphs.app
                    color: theme.foreground
                    opacity: backend.enabled ? 1 : 0.5
                    font.family: Oma.fontFamily
                    font.pixelSize: Oma.display
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 4
                    spacing: 2

                    Label {
                        text: "Soundstage"
                        font.pixelSize: Oma.title
                        font.bold: true
                    }
                    Label {
                        objectName: "status"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        text: win.statusText()
                        color: backend.error !== "" ? theme.colors.red : backend.bypass ? theme.foreground : Oma.dim
                        font.pixelSize: Oma.caption
                        font.bold: true
                        font.letterSpacing: backend.error !== "" ? 0 : 1.2
                        font.capitalization: backend.error !== "" ? Font.MixedCase : Font.AllUppercase
                        elide: Text.ElideRight
                    }
                }

                OmaButton {
                    objectName: "savePreset"
                    glyph: Oma.glyphs.save
                    text: qsTr("Save preset")
                    onClicked: presetDialog.open()
                }

                OmaButton {
                    id: compare
                    objectName: "compare"
                    glyph: Oma.glyphs.compare
                    text: qsTr("Hear original")
                    checkable: true
                    checked: backend.bypass
                    enabled: backend.enabled
                    onToggled: backend.setBypass(checked)
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: 26
                    Layout.leftMargin: 4
                    Layout.rightMargin: 4
                    color: Oma.separator
                }

                Label {
                    text: qsTr("Effects")
                    font.bold: true
                }
                OmaSwitch {
                    objectName: "power"
                    checked: backend.enabled
                    onToggled: backend.setEnabled(!backend.enabled)
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Oma.separator
            }

            Label {
                Layout.bottomMargin: -6
                text: qsTr("Scenes")
                color: Oma.dim
                font.pixelSize: Oma.caption
                font.bold: true
            }

            ListView {
                id: sceneList
                objectName: "scenes"
                Layout.fillWidth: true
                Layout.preferredHeight: 96
                orientation: ListView.Horizontal
                spacing: 10
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: win.cards
                // The scenes share the row exactly; saved presets continue past
                // its end, reached by scrolling.
                readonly property real cardWidth: {
                    const shown = Math.max(1, Math.min(backend.scenes.length, 9))
                    return Math.max(118, (width - spacing * (shown - 1)) / shown)
                }
                currentIndex: win.cards.findIndex(card => win.cardIsCurrent(card))
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                highlightFollowsCurrentItem: false

                // A mouse wheel turns vertically; the strip moves sideways.
                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        const delta = event.angleDelta.y !== 0 ? event.angleDelta.y : -event.angleDelta.x
                        const end = Math.max(0, sceneList.contentWidth - sceneList.width)
                        sceneList.contentX = Math.max(0, Math.min(end, sceneList.contentX - delta))
                    }
                }
                ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: SceneCard {
                    required property var modelData
                    width: sceneList.cardWidth
                    height: 96
                    glyph: Oma.glyphs[modelData.kind === "scene" ? modelData.id : "preset"] || ""
                    title: modelData.kind === "scene" ? win.sceneName(modelData.id) : modelData.id
                    detail: modelData.kind === "scene" ? win.sceneDetail(modelData.id) : qsTr("Your preset")
                    hint: modelData.hint
                    current: win.cardIsCurrent(modelData)
                    removable: modelData.kind === "preset"
                    onPicked: modelData.kind === "scene" ? backend.applyScene(modelData.id) : backend.loadPreset(modelData.id)
                    onRemoved: backend.deletePreset(modelData.id)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 14

                EffectPanel {
                    id: reverb
                    objectName: "reverbPanel"
                    title: qsTr("Reverb")
                    glyph: Oma.glyphs.reverb
                    switchKey: "reverbOn"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.horizontalStretchFactor: 5

                    tools: [
                        OmaDropdown {
                            id: roomBox
                            objectName: "room"
                            Layout.preferredWidth: 170
                            model: backend.rooms.map(id => ({ value: id, text: win.roomName(id) }))
                            textRole: "text"
                            valueRole: "value"
                            currentIndex: backend.rooms.indexOf(win.settings.room)
                            onActivated: backend.change("room", currentValue)
                        },
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            text: qsTr("%1 s tail").arg(win.num(backend.reverbSeconds, 1))
                            color: Oma.dim
                            font.pixelSize: Oma.caption
                            font.bold: true
                            elide: Text.ElideRight
                        }
                    ]

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        columnSpacing: 22
                        rowSpacing: 2

                        ParamSlider {
                            Layout.fillWidth: true
                            key: "reverbLevel"; label: qsTr("Amount"); active: reverb.on
                            valueText: win.percent(win.settings.reverbLevel)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "dryLevel"; label: qsTr("Original"); active: reverb.on
                            valueText: win.percent(win.settings.dryLevel)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "preDelay"; label: qsTr("Pre-delay"); to: 200; active: reverb.on
                            valueText: win.ms(win.settings.preDelay)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "size"; label: qsTr("Size"); from: 0.5; to: 1.5; stepSize: 0.05; active: reverb.on
                            valueText: win.percent(win.settings.size * 100)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "decay"; label: qsTr("Decay"); from: 0.25; to: 2; stepSize: 0.05; active: reverb.on
                            valueText: qsTr("%1 s").arg(win.num(backend.reverbSeconds, 1))
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "damping"; label: qsTr("Damping"); from: 0; to: 1; stepSize: 0.05; active: reverb.on
                            valueText: win.percent(win.settings.damping * 100)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "reverbTone"; label: qsTr("Brightness"); from: 1000; to: 20000; stepSize: 100; active: reverb.on
                            valueText: win.hz(win.settings.reverbTone)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "reverbLowCut"; label: qsTr("Low cut"); from: 20; to: 800; stepSize: 10; active: reverb.on
                            valueText: win.hz(win.settings.reverbLowCut)
                        }
                        ParamSlider {
                            Layout.fillWidth: true
                            key: "reverbWidth"; label: qsTr("Spread"); to: 200; active: reverb.on
                            valueText: win.percent(win.settings.reverbWidth)
                        }
                    }
                }

                EffectPanel {
                    id: echo
                    objectName: "echoPanel"
                    title: qsTr("Echo")
                    glyph: Oma.glyphs.echo
                    switchKey: "echoOn"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.horizontalStretchFactor: 2

                    ParamSlider {
                        Layout.fillWidth: true
                        key: "echoTime"; label: qsTr("Time"); from: 40; to: 1500; stepSize: 10; active: echo.on
                        valueText: win.ms(win.settings.echoTime)
                    }
                    ParamSlider {
                        Layout.fillWidth: true
                        key: "echoFeedback"; label: qsTr("Repeats"); to: 90; active: echo.on
                        valueText: win.percent(win.settings.echoFeedback)
                    }
                    ParamSlider {
                        Layout.fillWidth: true
                        key: "echoLevel"; label: qsTr("Level"); active: echo.on
                        valueText: win.percent(win.settings.echoLevel)
                    }
                }

                EffectPanel {
                    objectName: "outputPanel"
                    title: qsTr("Output")
                    glyph: Oma.glyphs.output
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.horizontalStretchFactor: 2

                    ParamSlider {
                        Layout.fillWidth: true
                        key: "width"; label: qsTr("Stereo width"); to: 200
                        valueText: win.percent(win.settings.width)
                    }
                    ParamSlider {
                        Layout.fillWidth: true
                        key: "outputGain"; label: qsTr("Volume"); from: -24; to: 12; stepSize: 0.5
                        valueText: win.db(win.settings.outputGain)
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            text: qsTr("Prevent clipping")
                            elide: Text.ElideRight
                        }
                        OmaSwitch {
                            id: headroomBox
                            objectName: "autoHeadroom"
                            checked: win.settings.autoHeadroom
                            onToggled: backend.toggle("autoHeadroom")
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        text: !win.settings.autoHeadroom ? qsTr("Loud boosts may distort")
                            : backend.headroom < -0.05 ? qsTr("Lowered by %1 dB").arg(win.num(-backend.headroom, 1))
                            : qsTr("Nothing to lower")
                        color: Oma.dim
                        font.pixelSize: Oma.caption
                        wrapMode: Text.Wrap
                    }
                }
            }

            // Modulation and the equalizer share the bottom row: the one a
            // column of sliders, the other a row of them.
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 14

                EffectPanel {
                    id: modulation
                    objectName: "modPanel"
                    title: qsTr("Modulation")
                    glyph: Oma.glyphs.modulation
                    switchKey: backend.modulationAvailable ? "modOn" : ""
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.horizontalStretchFactor: 1
                    Layout.minimumWidth: 250
                    readonly property bool flanger: win.settings.modMode === "flanger"
                    // Chorus and choir stack copies; flanger and vibrato have one.
                    readonly property bool voiced: ["chorus", "choir"].includes(win.settings.modMode)
                    readonly property bool choir: win.settings.modMode === "choir"
                    readonly property bool listening: choir && win.settings.modListen === true

                    tools: [
                        OmaDropdown {
                            id: modBox
                            objectName: "modMode"
                            Layout.preferredWidth: 140
                            enabled: backend.modulationAvailable
                            model: backend.modulationModes.map(id => ({ value: id, text: win.modName(id) }))
                            textRole: "text"
                            valueRole: "value"
                            currentIndex: backend.modulationModes.indexOf(win.settings.modMode)
                            displayText: win.modName(win.settings.modMode)
                            onActivated: index => backend.change("modMode", backend.modulationModes[index])
                        },
                        Item { Layout.fillWidth: true },
                        // To hear how well the choir picks the voice out of a
                        // song: that voice alone, in place of the song.
                        OmaButton {
                            objectName: "modListen"
                            visible: backend.modulationAvailable && modulation.choir
                            enabled: modulation.on
                            glyph: Oma.glyphs.listen
                            implicitWidth: 36
                            checkable: true
                            checked: modulation.listening
                            onClicked: backend.toggle("modListen")
                            ToolTip.visible: hovered
                            ToolTip.delay: 500
                            ToolTip.text: qsTr("Hear only the voice it picks out (V)")
                        }
                    ]

                    ParamSlider {
                        Layout.fillWidth: true
                        visible: backend.modulationAvailable
                        key: "modRate"; label: qsTr("Rate"); from: 0.05; to: 8; stepSize: 0.05; active: modulation.on
                        valueText: qsTr("%1 Hz").arg(win.num(win.settings.modRate, 2))
                    }
                    ParamSlider {
                        Layout.fillWidth: true
                        visible: backend.modulationAvailable
                        key: "modDepth"; label: qsTr("Depth"); active: modulation.on
                        valueText: win.percent(win.settings.modDepth)
                    }
                    ParamSlider {
                        Layout.fillWidth: true
                        visible: backend.modulationAvailable
                        key: "modMix"; label: qsTr("Mix"); active: modulation.on
                        valueText: win.percent(win.settings.modMix)
                    }
                    // The flanger's resonance means nothing to the others, which
                    // take how far apart the sides sweep instead.
                    ParamSlider {
                        Layout.fillWidth: true
                        visible: backend.modulationAvailable && modulation.flanger
                        key: "modFeedback"; label: qsTr("Feedback"); to: 85; active: modulation.on
                        valueText: win.percent(win.settings.modFeedback)
                    }
                    ParamSlider {
                        Layout.fillWidth: true
                        visible: backend.modulationAvailable && !modulation.flanger
                        key: "modSpread"; label: qsTr("Spread"); active: modulation.on
                        valueText: win.percent(win.settings.modSpread)
                    }
                    // How strictly the choir keeps to the voice: higher leaves
                    // more of the band out of the crowd, and thins the crowd.
                    ParamSlider {
                        Layout.fillWidth: true
                        visible: backend.modulationAvailable && modulation.choir
                        key: "modFocus"; label: qsTr("Focus"); active: modulation.on
                        valueText: win.percent(win.settings.modFocus)
                    }
                    // How many copies sing along: a row of buttons, as few
                    // choices as there are reads more quickly than a slider.
                    RowLayout {
                        objectName: "modVoices"
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        visible: backend.modulationAvailable && modulation.voiced
                        opacity: modulation.on ? 1 : 0.45
                        spacing: 4

                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            text: qsTr("Voices")
                            font.pixelSize: Oma.body
                            elide: Text.ElideRight
                        }
                        Repeater {
                            model: [2, 3, 4, 5, 6, 7, 8]
                            delegate: OmaButton {
                                required property int modelData
                                objectName: "voices" + modelData
                                implicitWidth: 28
                                implicitHeight: 26
                                text: win.num(modelData, 0)
                                checkable: true
                                checked: Number(win.settings.modVoices) === modelData
                                onClicked: backend.change("modVoices", modelData)
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    Label {
                        objectName: "modDetail"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        text: !backend.modulationAvailable ? qsTr("The modulation plugin isn't installed. Reinstall Soundstage to add it.")
                              : modulation.listening ? qsTr("Playing only the voice it picks out, in place of the song")
                              : win.modDetail(win.settings.modMode)
                        color: backend.modulationAvailable ? Oma.dim : theme.colors.red
                        font.pixelSize: Oma.caption
                        wrapMode: Text.Wrap
                    }
                }

                EffectPanel {
                    id: eq
                    objectName: "eqPanel"
                    title: qsTr("Equalizer")
                    glyph: Oma.glyphs.eq
                    switchKey: "eqOn"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.horizontalStretchFactor: 4

                    tools: [
                        OmaDropdown {
                            id: eqBox
                            objectName: "eqPreset"
                            Layout.preferredWidth: 170
                            model: backend.eqPresets.map(id => ({ value: id, text: win.eqName(id) }))
                            textRole: "text"
                            valueRole: "value"
                            currentIndex: backend.eqPresets.indexOf(win.settings.eqPreset)
                            displayText: win.eqName(win.settings.eqPreset)
                            onActivated: backend.applyEqPreset(currentValue)
                        },
                        Item { Layout.fillWidth: true },
                        OmaButton {
                            objectName: "flatten"
                            glyph: Oma.glyphs.reset
                            text: qsTr("Reset")
                            onClicked: backend.applyEqPreset("flat")
                        }
                    ]

                    // The response the bands add up to, over the sliders that make it.
                    Canvas {
                        id: curve
                        objectName: "curve"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 110
                        opacity: eq.on ? 1 : 0.45
                        readonly property real range: 14

                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            const w = width, h = height
                            const y = d => h / 2 - Math.max(-range, Math.min(range, d)) / range * (h / 2 - 4)
                            ctx.strokeStyle = Oma.separator
                            ctx.lineWidth = 1
                            for (const d of [-12, -6, 0, 6, 12]) {
                                ctx.globalAlpha = d === 0 ? 1 : 0.5
                                ctx.beginPath()
                                ctx.moveTo(0, Math.round(y(d)) + 0.5)
                                ctx.lineTo(w, Math.round(y(d)) + 0.5)
                                ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                            const points = backend.eqCurve
                            if (points.length < 2)
                                return
                            const x = i => win.rightToLeft ? w - i / (points.length - 1) * w : i / (points.length - 1) * w
                            ctx.beginPath()
                            ctx.moveTo(x(0), y(0))
                            for (let i = 0; i < points.length; ++i)
                                ctx.lineTo(x(i), y(points[i]))
                            ctx.lineTo(x(points.length - 1), y(0))
                            ctx.closePath()
                            ctx.fillStyle = Oma.selectedFill
                            ctx.fill()
                            ctx.beginPath()
                            for (let i = 0; i < points.length; ++i)
                                i === 0 ? ctx.moveTo(x(i), y(points[i])) : ctx.lineTo(x(i), y(points[i]))
                            ctx.strokeStyle = theme.foreground
                            ctx.lineWidth = 2
                            ctx.stroke()
                        }

                        Connections {
                            target: backend
                            function onSettingsChanged() { curve.requestPaint() }
                        }
                        Connections {
                            target: theme
                            function onChanged() { curve.requestPaint() }
                        }
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 0

                        Repeater {
                            model: backend.bandFrequencies
                            delegate: EqBand {
                                required property int index
                                required property real modelData
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.preferredWidth: 1
                                band: index
                                frequency: modelData
                                active: eq.on
                                gainText: win.signed(Number(win.settings.eq[index]), 1)
                                frequencyText: modelData >= 1000 ? qsTr("%1k").arg(win.num(modelData / 1000, 0))
                                                                 : win.num(modelData, 0)
                            }
                        }
                    }
                }
            }        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        // The shell darkens what is behind a dialog rather than washing it out.
        Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.45) }
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: Oma.normalBorder
            radius: Math.min(8, theme.radius)
        }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Turn the effects on or off") },
                    { keys: "B", action: qsTr("Hear the original, to compare") },
                    { keys: "1 – 9", action: qsTr("Pick a scene") },
                    { keys: "← →", action: qsTr("Previous or next scene") },
                    { keys: "[  ]", action: qsTr("Less or more reverb") },
                    { keys: "R", action: qsTr("Reverb on or off") },
                    { keys: "E", action: qsTr("Echo on or off") },
                    { keys: "G", action: qsTr("Equalizer on or off") },
                    { keys: "M", action: qsTr("Modulation on or off") },
                    { keys: "V", action: qsTr("Hear only the voice the choir picks out") },
                    { keys: "Ctrl+S", action: qsTr("Save the sound as a preset") },
                    { keys: "Ctrl+Z", action: qsTr("Undo") },
                    { keys: "Ctrl+Shift+Z", action: qsTr("Redo") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit; the effects keep playing") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 130
                        text: modelData.keys
                        font.bold: true
                    }
                    Label { text: modelData.action; color: Oma.dim }
                }
            }
        }
    }

    Dialog {
        id: presetDialog
        objectName: "presetDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        // The shell darkens what is behind a dialog rather than washing it out.
        Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.45) }
        title: qsTr("Save as preset")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: Oma.normalBorder
            radius: Math.min(8, theme.radius)
        }
        // The title and buttons in the window's own type and controls, not
        // Material's large heading and accent-colored text buttons.
        header: Label {
            text: presetDialog.title
            padding: 20
            bottomPadding: 4
            font.pixelSize: Oma.title
            font.bold: true
            LayoutMirroring.enabled: win.rightToLeft
            horizontalAlignment: Text.AlignLeft
        }
        footer: Item {
            implicitHeight: buttons.implicitHeight + 24
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            RowLayout {
                id: buttons
                anchors.fill: parent
                anchors.margins: 20
                anchors.topMargin: 4
                spacing: 8

                Item { Layout.fillWidth: true }
                OmaButton {
                    objectName: "presetCancel"
                    text: qsTr("Cancel")
                    onClicked: presetDialog.reject()
                }
                OmaButton {
                    objectName: "presetSave"
                    glyph: Oma.glyphs.save
                    text: qsTr("Save")
                    enabled: nameField.text.trim() !== ""
                    onClicked: presetDialog.accept()
                }
            }
        }
        onOpened: {
            nameField.text = win.settings.scene.startsWith("preset:") ? win.settings.scene.slice(7) : ""
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
        onAccepted: backend.savePreset(nameField.text)

        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 8

            TextField {
                id: nameField
                objectName: "presetName"
                implicitWidth: 340
                placeholderText: qsTr("Name")
                onAccepted: presetDialog.accept()
            }
            Label {
                Layout.preferredWidth: 340
                visible: backend.presets.indexOf(nameField.text.trim()) >= 0
                text: qsTr("This replaces the preset with that name.")
                color: Oma.dim
                wrapMode: Text.Wrap
            }
        }
    }
}
