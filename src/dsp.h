#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

// Everything Soundstage knows about sound, with no Qt objects, processes or
// files in it, so the tests can check it directly: the settings and their
// ranges, the built-in scenes and EQ presets, the PipeWire filter graph the
// engine runs, the live control values sent to it, the reverb impulse
// responses, and the EQ's frequency response for the curve on screen.
namespace dsp {

// The ten bands of the graphic equalizer, in Hz.
inline constexpr int kBands = 10;
extern const double kBandFrequencies[kBands];
inline constexpr double kBandQ = 1.41;

// The node name of the filter's sink: what pw-cli sets controls on.
inline constexpr const char *kNodeName = "soundstage";
inline constexpr int kImpulseRate = 48000;

// A numeric setting: its range and default. `rebuild` marks the ones baked
// into the impulse response, which need the engine restarted; every other
// setting changes live.
struct Param {
    const char *key;
    double min;
    double max;
    double def;
    bool rebuild;
};
const QList<Param> &params();
const Param *param(const QString &key);

// Settings are a flat map: the numbers above, the switches (enabled, reverbOn,
// echoOn, eqOn, modOn, modListen, autoHeadroom), the room, the scene and EQ preset ids,
// the modulation mode, and eq, a list of ten gains in dB.
// Modulation's modes, in the order the plugin numbers them.
const QStringList &modulationModes();
QVariantMap defaults();
// Fills in what's missing and clamps what's out of range, so a hand-edited or
// older settings file can't put the graph somewhere it can't go.
QVariantMap normalized(const QVariantMap &settings);
QVector<double> eqGains(const QVariantMap &settings);

// A room: the shape of its impulse response. Times are seconds.
struct Room {
    const char *id;
    double rt60;         // how long the tail takes to fall 60 dB
    double earlySpread;  // how long the early reflections last
    double earlyGain;    // their level against the tail
    int earlyCount;
    double onset;        // when the tail has built up
    double damping;      // the default damping (0 bright to 1 dark)
    QList<QPair<double, double>> slaps; // distinct echoes: time, level
};
const QList<Room> &rooms();
const Room *room(const QString &id);

// A scene sets the reverb, echo and stereo image at once; it leaves the
// equalizer and output alone, which belong to the listener's speakers.
struct Scene {
    const char *id;
    QVariantMap values;
};
const QList<Scene> &scenes();
const Scene *scene(const QString &id);
QVariantMap applyScene(const QVariantMap &settings, const QString &id);

struct EqPreset {
    const char *id;
    double gains[kBands];
};
const QList<EqPreset> &eqPresets();
const EqPreset *eqPreset(const QString &id);
QVariantMap applyEqPreset(const QVariantMap &settings, const QString &id);

// The reverb time a listener hears: the room's, stretched by decay.
double reverbSeconds(const QVariantMap &settings);
// How much the output is lowered to keep EQ boosts and added effects from
// clipping, in dB (0 or less).
double headroomDb(const QVariantMap &settings);

// The graph's control values, named as pw-cli and the config name them
// ("mixL:Gain 1"). Bypassed, it passes the sound through untouched.
QList<QPair<QString, double>> controls(const QVariantMap &settings, bool bypass = false);
// The pw-cli Props argument that sets those controls.
QString propsArgument(const QList<QPair<QString, double>> &controls);

// The settings that decide the impulse response, as a short file-name-safe
// key, so an unchanged room is never generated twice.
QString impulseKey(const QVariantMap &settings);
// A stereo impulse response, interleaved left and right, at kImpulseRate,
// with its energy normalized so every room plays at the same level.
QVector<float> impulse(const QVariantMap &settings);
QByteArray wav(const QVector<float> &interleaved, int channels, int rate);

// The whole `pipewire -c` config for the engine: a smart filter sink that
// WirePlumber puts in front of whichever output is the default. With no
// modulation plugin the graph leaves it out, and its controls with it.
QString engineConfig(const QVariantMap &settings, const QString &impulsePath,
                     const QString &modulationPlugin = QString());
// The modulation plugin's controls, which only a graph that has it accepts.
bool isModulationControl(const QString &name);
// Stamped into a config whose graph has the modulation plugin, with the
// plugin's version: a graph from an older plugin lacks its newer controls
// and modes, and an engine finding one starts a current graph when
// modulation is wanted.
inline constexpr const char *kModulationMarker = "# Soundstage modulation, version 3";

// The equalizer's response in dB at each frequency, as the graph computes it.
double eqResponseDb(const QVector<double> &gains, double frequency, double rate = 48000);
// Log-spaced across the bands, from 22 Hz to 22 kHz.
QVector<double> curveFrequencies(int points);

} // namespace dsp
