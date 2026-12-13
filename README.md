# Soundstage

Room effects and an equalizer for everything your computer plays. Pick a concert hall, a live arena or a cathedral, set how much of it you hear, and shape the sound with a ten-band equalizer. Music, videos, games and calls all play through it, on whichever speakers or headphones are the default.

![Soundstage](docs/screenshot.png)

## What it does

- **Scenes**: Studio, Living room, Club, Big room, Concert hall, Live arena, Cathedral, Plate and Canyon, each a room with its own reverb, early reflections and stereo image. Live arena adds the slap echoes off a far wall.
- **Reverb**: amount, the original sound's level, pre-delay, size, decay, damping, brightness, low cut and spread.
- **Echo**: a repeating echo with time, repeats and level.
- **Modulation**: chorus (thicker and wider, as if more players joined in), flanger (a sweeping whoosh), vibrato (the pitch itself wavers) or choir (a crowd singing along), with rate, depth, mix, spread or feedback, and 2 to 8 voices for chorus and choir. Chorus leaves the bass and kick alone. Choir gives each voice its own slow random drift and timing instead of a regular sweep, spreads the voices across the stereo field, and listens only to the centre of the mix in the singing range (250 Hz to 5 kHz), where the lead vocal almost always is; it isn't true vocal isolation, so a centred snare or bass joins in a little. It sits before the room, so the reverb and echo carry it too, and it rides on top of whichever scene is playing.
- **Output**: stereo width (from mono to extra wide), volume, and *Prevent clipping*, which lowers the output by as much as the equalizer and effects add.
- **Equalizer**: ten bands from 31 Hz to 16 kHz, ±12 dB, with presets (Bass boost, Vocal, Loudness, Rock, Late night, Podcast and more) and a curve of the response they add up to. Double-click a band to set it back to 0.
- **Hear original** (B) switches the effects out without a gap, to compare.
- **Presets**: save the whole sound under a name (Ctrl+S) and pick it from the strip.
- Undo and redo every change.

It looks like the rest of Omarchy and follows it live: every theme's palette, light or dark, the shell's control styling from the theme's `shell.toml` (and your own `~/.config/omarchy/shell.toml`), the text size from `omarchy display text size`, the font from `omarchy font set`, and Hyprland's window rounding.

The effects keep playing after you close the window, and come back when you log in. Volume keys keep working as before: they still control your real speakers.

## How it works

Soundstage writes a [PipeWire filter-chain](https://docs.pipewire.org/page_module_filter_chain.html) graph and runs it as a systemd user service, `soundstage-engine.service`, which starts and stops with PipeWire. The graph is a WirePlumber *smart filter*: WirePlumber puts it in front of whatever output is the default, so nothing has to be rerouted and the default device never changes.

Inside the graph, each scene's reverb is a stereo impulse response Soundstage synthesizes (early reflections, a darkening tail, distinct echoes for the arena) and plays through PipeWire's convolver. The echo is a feedback delay, and the equalizer is ten peaking biquads a side. Modulation is Soundstage's own LADSPA plugin (`ladspa/`, installed in `lib/soundstage/`), a delay line swept by slow oscillators and read between samples; it costs about half a percent of one core while it plays, and with its mix at zero it passes the sound through untouched. Every slider changes the running graph in place with `pw-cli`, with no gap in the sound; only a new room, size, decay or damping restarts it, for a fraction of a second.

Files:

| | |
|---|---|
| `~/.config/soundstage/settings.json` | the current sound |
| `~/.config/soundstage/presets.json` | your presets |
| `~/.local/state/soundstage/` | the engine's config and impulse response |
| `~/.config/systemd/user/soundstage-engine.service` | the service |

## Shortcuts

| Key | Action |
|---|---|
| Space | Turn the effects on or off |
| B | Hear the original, to compare |
| 1 – 9 | Pick a scene |
| ← → | Previous or next scene |
| [ ] | Less or more reverb |
| R | Reverb on or off |
| E | Echo on or off |
| G | Equalizer on or off |
| M | Modulation on or off |
| Ctrl+S | Save the sound as a preset |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo |
| ? | Show the shortcuts |
| Q | Quit (the effects keep playing) |

## Command line

Everything but `open` works without a window, for key bindings, scripts and agents:

```sh
soundstage on                  # start the effects
soundstage scene arena         # switch scene
soundstage set reverbLevel 30  # change one setting
soundstage eq bass             # equalizer preset
soundstage mod choir           # or chorus, flanger, vibrato, off
soundstage set modVoices 6     # 2 to 8 voices
soundstage preset "Night drive"
soundstage status --json
soundstage off
soundstage --help
```

A running window follows these changes as they happen.

## Bar widget

`bar-widget/` is an Omarchy shell plugin that puts Soundstage in the top bar, built like the shell's own panels. The icon lights up while the effects run. A left click opens a panel with the switch, the scenes and your presets, the reverb amount, and the echo and equalizer switches. A right click turns the effects on or off, and the mouse wheel adds or takes away reverb.

<img src="docs/panel.png" alt="The Soundstage bar panel" width="360">

| Key | In the panel |
| --- | --- |
| `j` `k` / arrows | Move between rows |
| `Enter` / `Space` | Pick the row, or flip its switch |
| `1` – `9` | Pick a scene |
| `h` `l` / arrows on Reverb | Less or more reverb |
| `Tab` | Move to the next panel on the bar |
| `Esc` | Close |

```sh
cp -r bar-widget ~/.config/omarchy/plugins/sam.soundstage
omarchy bar put sam.soundstage --section right
omarchy-shell sam.soundstage toggle   # open it from a key binding
```

## Build

Needs Qt 6 (base, declarative, wayland, svg), CMake, and PipeWire with WirePlumber 0.5 or newer.

```sh
bin/build                               # build into build/
bin/test                                # run the tests offscreen
cmake --install build --prefix ~/.local # put it in the app launcher
```

To remove it completely: `soundstage off`, then delete the files above.
