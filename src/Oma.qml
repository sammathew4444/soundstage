pragma Singleton
import QtQuick

// The Omarchy shell's look, for the app to share: its monospace family and
// type scale, and its control states, which are tints of the theme's
// foreground rather than the accent (normal, hover, selected, pressed), with
// the alphas the shell's shell.toml uses by default.
QtObject {
    readonly property string fontFamily: "monospace"

    // The shell's scale from a 12 px base, a step up for a window read from
    // further away than the bar.
    readonly property int caption: 11
    readonly property int body: 13
    readonly property int subtitle: 14
    readonly property int title: 16
    readonly property int display: 28

    function tint(alpha) {
        return Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, alpha)
    }
    readonly property color normalFill: tint(0.04)
    readonly property color hoverFill: tint(0.08)
    readonly property color selectedFill: tint(0.18)
    readonly property color pressedFill: tint(0.22)
    readonly property color normalBorder: tint(0.4)
    readonly property color hoverBorder: tint(0.25)
    readonly property color selectedBorder: tint(1.0)
    readonly property color separator: tint(0.12)
    // Secondary text: the foreground pulled toward the background, so it
    // reads as quieter on light themes as well as dark ones.
    readonly property color dim: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.42))

    // Material Design icons from the Nerd Font the shell uses.
    readonly property var glyphs: ({
        app: "\u{F05C5}", reverb: "\u{F05C5}", echo: "\u{F0456}", output: "\u{F057E}", eq: "\u{F0EA2}",
        save: "\u{F0818}", compare: "\u{F07C5}", reset: "\u{F099B}", chevron: "\u{F0140}",
        studio: "\u{F0370}", living: "\u{F04B9}", club: "\u{F1056}", bigroom: "\u{F0F81}", hall: "\u{F050D}",
        arena: "\u{F0FF9}", cathedral: "\u{F0144}", plate: "\u{F095B}", canyon: "\u{F02F5}", preset: "\u{F075A}"
    })
}
