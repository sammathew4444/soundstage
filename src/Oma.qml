pragma Singleton
import QtQuick

// The Omarchy shell's look, for the app to share, read from the theme the way
// the shell reads it: the [controls] state tokens of its shell.toml (each
// state a color role or hex with fill and border alphas and a border width),
// the [font] base size and per-token sizes, and the monospace family. A theme
// that ships its own shell.toml, an accent-colored selection say, restyles
// the window as it restyles the bar; without one these are the shell's
// defaults.
QtObject {
    id: root

    readonly property var shell: theme.shell
    readonly property string fontFamily: theme.fontFamily

    function raw(key) {
        // [style] is the shell's older name for [controls].
        const value = shell["controls." + key]
        return value !== undefined ? value : shell["style." + key]
    }
    function num(key, fallback) {
        const n = parseFloat(raw(key))
        return isFinite(n) ? n : fallback
    }
    function alpha(key, fallback) {
        return Math.max(0, Math.min(1, num(key, fallback)))
    }
    // The first number of a CSS-style width list ("1", "0 1", ...).
    function width(key, fallback) {
        const n = parseFloat(String(raw(key) ?? "").trim().split(/\s+/)[0])
        return isFinite(n) ? Math.max(0, Math.round(n)) : fallback
    }

    // A role (foreground, accent, urgent, background, transparent) or a hex
    // color; a gradient takes its first color.
    function resolve(token, fallback) {
        const s = String(token ?? "").trim()
        const role = s.toLowerCase()
        if (role === "" ) return fallback
        if (role === "foreground" || role === "text") return theme.foreground
        if (role === "accent") return theme.accent
        if (role === "urgent") return theme.colors.red
        if (role === "background") return theme.background
        if (role === "transparent") return Qt.rgba(0, 0, 0, 0)
        if (role.startsWith("hyprland.")) return resolve(shell[role], fallback)
        const hex = s.match(/#[0-9a-fA-F]{6,8}|rgba?\(([0-9a-fA-F]{6,8})\)/)
        if (hex) return Qt.color(hex[1] ? "#" + hex[1] : hex[0])
        return fallback
    }
    function tinted(c, a) {
        return Qt.rgba(c.r, c.g, c.b, c.a * a)
    }

    readonly property color normalColor: resolve(raw("normal-color"), theme.foreground)
    readonly property color hoverColor: resolve(raw("hover-cursor-color"), theme.foreground)
    readonly property color selectedColor: resolve(raw("selected-color"), theme.foreground)
    readonly property color pressedColor: resolve(raw("pressed-color"), hoverColor)

    readonly property color normalFill: tinted(normalColor, alpha("normal-fill-alpha", 0.04))
    readonly property color hoverFill: tinted(hoverColor, alpha("hover-cursor-fill-alpha", 0.08))
    readonly property color selectedFill: tinted(selectedColor, alpha("selected-fill-alpha", 0.18))
    readonly property color pressedFill: tinted(pressedColor, alpha("pressed-fill-alpha", 0.22))

    readonly property color normalBorder: tinted(resolve(raw("normal-border"), normalColor), alpha("normal-border-alpha", 0.4))
    readonly property color hoverBorder: tinted(resolve(raw("hover-cursor-border"), hoverColor), alpha("hover-cursor-border-alpha", 0.25))
    readonly property color selectedBorder: tinted(resolve(raw("selected-border"), selectedColor), alpha("selected-border-alpha", 1.0))
    readonly property int normalBorderWidth: width("normal-border-width", 1)
    readonly property int hoverBorderWidth: width("hover-cursor-border-width", normalBorderWidth)
    // The shell draws the current row by its fill alone by default; the app's
    // cards and toggled buttons keep a line so they read at a glance.
    readonly property int selectedBorderWidth: Math.max(1, width("selected-border-width", 0))

    readonly property color separator: tinted(theme.foreground, 0.12)
    // Secondary text: the foreground pulled toward the background, so it
    // reads as quieter on light themes as well as dark ones.
    readonly property color dim: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.42))

    // The shell's type scale, from its base size (12 by default, which
    // `omarchy display text size` changes) and any size a theme pins, a step
    // up for a window read from further away than the bar.
    readonly property int baseSize: Math.max(1, Math.round(parseFloat(shell["font.base-size"]) || 12))
    function size(token, factor) {
        const pinned = parseInt(shell["font." + token], 10)
        return Math.max(1, Math.round((isFinite(pinned) ? pinned : baseSize * factor) * 13 / 12))
    }
    readonly property int caption: size("caption", 0.833)
    readonly property int body: size("body", 1.0)
    readonly property int subtitle: size("subtitle", 1.083)
    readonly property int title: size("title", 1.167) + 1
    readonly property int display: size("display", 2.0)

    // Material Design icons from the Nerd Font the shell uses.
    readonly property var glyphs: ({
        app: "\u{F05C5}", reverb: "\u{F05C5}", echo: "\u{F0456}", modulation: "\u{F147D}", output: "\u{F057E}", eq: "\u{F0EA2}",
        listen: "\u{F02CB}", save: "\u{F0818}", compare: "\u{F07C5}", reset: "\u{F099B}", chevron: "\u{F0140}",
        studio: "\u{F0370}", living: "\u{F04B9}", club: "\u{F1056}", bigroom: "\u{F0F81}", hall: "\u{F050D}",
        arena: "\u{F0FF9}", cathedral: "\u{F0144}", plate: "\u{F095B}", canyon: "\u{F02F5}", preset: "\u{F075A}"
    })
}
