#include "dsp.h"

#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>

namespace dsp {

const double kBandFrequencies[kBands] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

namespace {

constexpr double kPi = 3.14159265358979323846;

const QStringList kSwitches = {"enabled", "reverbOn", "echoOn", "eqOn", "modOn", "modListen", "autoHeadroom"};

double dbToGain(double db) { return std::pow(10.0, db / 20.0); }

// Faders feel even when the gain follows the square of the position.
double fader(double percent) {
    const double x = std::clamp(percent / 100.0, 0.0, 1.0);
    return x * x;
}

QString number(double value) {
    // QString::number never uses the locale, so the config always has a dot.
    return QString::number(value, 'g', 9);
}

// A small deterministic generator, so the same room always sounds the same
// and the tests can compare two impulses.
struct Random {
    quint32 state;
    explicit Random(quint32 seed) : state(seed ? seed : 1) {}
    double uniform() { // 0 to 1
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state / 4294967296.0;
    }
    double noise() { return uniform() * 2.0 - 1.0; }
};

quint32 seedFor(const char *text, int channel) {
    quint32 hash = 2166136261u;
    for (const char *c = text; *c; ++c)
        hash = (hash ^ quint8(*c)) * 16777619u;
    return hash ^ (0x9E3779B9u * quint32(channel + 1));
}

} // namespace

const QList<Param> &params() {
    static const QList<Param> list = {
        {"size", 0.5, 1.5, 1.0, true},
        {"decay", 0.25, 2.0, 1.0, true},
        {"damping", 0.0, 1.0, 0.55, true},
        {"reverbLevel", 0, 100, 40, false},
        {"dryLevel", 0, 100, 100, false},
        {"preDelay", 0, 200, 25, false},
        {"reverbTone", 1000, 20000, 8000, false},
        {"reverbLowCut", 20, 800, 150, false},
        {"reverbWidth", 0, 200, 140, false},
        {"echoTime", 40, 1500, 380, false},
        {"echoFeedback", 0, 90, 30, false},
        {"echoLevel", 0, 100, 30, false},
        {"width", 0, 200, 115, false},
        {"outputGain", -24, 12, 0, false},
        {"modRate", 0.05, 8, 0.6, false},
        {"modDepth", 0, 100, 50, false},
        {"modMix", 0, 100, 50, false},
        {"modFeedback", 0, 85, 50, false},
        {"modSpread", 0, 100, 70, false},
        {"modVoices", 2, 8, 4, false},
        {"modFocus", 0, 100, 60, false},
    };
    return list;
}

const Param *param(const QString &key) {
    for (const Param &p : params())
        if (key == QLatin1String(p.key))
            return &p;
    return nullptr;
}

const QList<Room> &rooms() {
    static const QList<Room> list = {
        {"studio", 0.35, 0.012, 0.35, 10, 0.004, 0.55, {}},
        {"living", 0.6, 0.02, 0.3, 14, 0.008, 0.6, {}},
        {"club", 0.9, 0.03, 0.3, 16, 0.01, 0.65, {}},
        {"bigroom", 1.3, 0.045, 0.25, 18, 0.015, 0.45, {}},
        {"hall", 2.2, 0.08, 0.2, 24, 0.025, 0.55, {}},
        {"arena", 3.0, 0.1, 0.15, 24, 0.035, 0.6, {{0.22, 0.10}, {0.45, 0.04}}},
        {"cathedral", 5.0, 0.12, 0.12, 28, 0.045, 0.7, {}},
        {"plate", 1.8, 0.0, 0.0, 0, 0.0, 0.25, {}},
    };
    return list;
}

const Room *room(const QString &id) {
    for (const Room &r : rooms())
        if (id == QLatin1String(r.id))
            return &r;
    return nullptr;
}

const QList<Scene> &scenes() {
    static const QList<Scene> list = {
        {"studio", {{"room", "studio"}, {"reverbLevel", 18}, {"dryLevel", 100}, {"preDelay", 0}, {"reverbTone", 12000},
                    {"reverbLowCut", 120}, {"reverbWidth", 100}, {"echoOn", false}, {"width", 100}}},
        {"living", {{"room", "living"}, {"reverbLevel", 25}, {"dryLevel", 100}, {"preDelay", 5}, {"reverbTone", 9000},
                    {"reverbLowCut", 150}, {"reverbWidth", 110}, {"echoOn", false}, {"width", 105}}},
        {"club", {{"room", "club"}, {"reverbLevel", 30}, {"dryLevel", 100}, {"preDelay", 8}, {"reverbTone", 7000},
                  {"reverbLowCut", 60}, {"reverbWidth", 120}, {"echoOn", false}, {"width", 110}}},
        {"bigroom", {{"room", "bigroom"}, {"reverbLevel", 35}, {"dryLevel", 100}, {"preDelay", 12}, {"reverbTone", 9000},
                     {"reverbLowCut", 120}, {"reverbWidth", 120}, {"echoOn", false}, {"width", 110}}},
        {"hall", {{"room", "hall"}, {"reverbLevel", 40}, {"dryLevel", 100}, {"preDelay", 25}, {"reverbTone", 8000},
                  {"reverbLowCut", 150}, {"reverbWidth", 140}, {"echoOn", false}, {"width", 115}}},
        {"arena", {{"room", "arena"}, {"reverbLevel", 45}, {"dryLevel", 90}, {"preDelay", 30}, {"reverbTone", 6500},
                   {"reverbLowCut", 120}, {"reverbWidth", 160}, {"echoOn", false}, {"width", 125}}},
        {"cathedral", {{"room", "cathedral"}, {"reverbLevel", 50}, {"dryLevel", 85}, {"preDelay", 40}, {"reverbTone", 5000},
                       {"reverbLowCut", 100}, {"reverbWidth", 150}, {"echoOn", false}, {"width", 120}}},
        {"plate", {{"room", "plate"}, {"reverbLevel", 30}, {"dryLevel", 100}, {"preDelay", 15}, {"reverbTone", 12000},
                   {"reverbLowCut", 250}, {"reverbWidth", 130}, {"echoOn", false}, {"width", 105}}},
        {"canyon", {{"room", "bigroom"}, {"reverbLevel", 25}, {"dryLevel", 100}, {"preDelay", 20}, {"reverbTone", 6000},
                    {"reverbLowCut", 200}, {"reverbWidth", 150}, {"echoOn", true}, {"echoTime", 420},
                    {"echoFeedback", 35}, {"echoLevel", 35}, {"width", 120}}},
    };
    return list;
}

const Scene *scene(const QString &id) {
    for (const Scene &s : scenes())
        if (id == QLatin1String(s.id))
            return &s;
    return nullptr;
}

QVariantMap applyScene(const QVariantMap &settings, const QString &id) {
    const Scene *s = scene(id);
    if (!s)
        return settings;
    QVariantMap next = settings;
    // A scene starts from its room as designed, then sets the rest.
    const Room *r = room(s->values.value("room").toString());
    next["size"] = 1.0;
    next["decay"] = 1.0;
    next["damping"] = r ? r->damping : 0.55;
    next["reverbOn"] = true;
    for (auto it = s->values.begin(); it != s->values.end(); ++it)
        next[it.key()] = it.value();
    next["scene"] = id;
    return normalized(next);
}

const QList<EqPreset> &eqPresets() {
    static const QList<EqPreset> list = {
        {"flat", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
        {"bass", {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}},
        {"treble", {0, 0, 0, 0, 0, 0, 1, 3, 5, 6}},
        {"vocal", {-3, -2, -1, 1, 3, 4, 4, 3, 1, 0}},
        {"loudness", {5, 4, 2, 0, -2, -2, 0, 2, 4, 5}},
        {"rock", {4, 3, 2, -1, -2, -1, 1, 3, 4, 4}},
        {"electronic", {6, 5, 2, 0, -2, 0, 1, 2, 4, 5}},
        {"acoustic", {2, 2, 1, 1, 0, 1, 2, 2, 2, 1}},
        {"night", {-4, -3, -1, 0, 1, 2, 1, 0, -1, -2}},
        {"podcast", {-6, -4, -2, 0, 2, 3, 3, 2, 0, -2}},
    };
    return list;
}

const EqPreset *eqPreset(const QString &id) {
    for (const EqPreset &p : eqPresets())
        if (id == QLatin1String(p.id))
            return &p;
    return nullptr;
}

QVariantMap applyEqPreset(const QVariantMap &settings, const QString &id) {
    const EqPreset *p = eqPreset(id);
    if (!p)
        return settings;
    QVariantMap next = settings;
    QVariantList gains;
    for (double g : p->gains)
        gains << g;
    next["eq"] = gains;
    next["eqPreset"] = id;
    next["eqOn"] = true;
    return normalized(next);
}

QVariantMap defaults() {
    QVariantMap map;
    for (const Param &p : params())
        map[p.key] = p.def;
    map["enabled"] = false;
    map["reverbOn"] = true;
    map["echoOn"] = false;
    map["eqOn"] = true;
    map["autoHeadroom"] = true;
    map["room"] = "hall";
    map["scene"] = "hall";
    map["eqPreset"] = "flat";
    map["modOn"] = false;
    map["modMode"] = "chorus";
    map["modListen"] = false;
    QVariantList flat;
    for (int i = 0; i < kBands; ++i)
        flat << 0.0;
    map["eq"] = flat;
    return map;
}

QVariantMap normalized(const QVariantMap &settings) {
    QVariantMap map = defaults();
    for (const Param &p : params()) {
        bool ok = false;
        const double value = settings.value(p.key).toDouble(&ok);
        if (ok && std::isfinite(value))
            map[p.key] = std::clamp(value, p.min, p.max);
    }
    for (const QString &key : kSwitches)
        if (settings.contains(key))
            map[key] = settings.value(key).toBool();
    if (room(settings.value("room").toString()))
        map["room"] = settings.value("room").toString();
    // A count of voices is a whole number, whatever a hand-edited file says.
    map["modVoices"] = std::round(map["modVoices"].toDouble());
    if (modulationModes().contains(settings.value("modMode").toString()))
        map["modMode"] = settings.value("modMode").toString();
    for (const QString &key : {QStringLiteral("scene"), QStringLiteral("eqPreset")})
        if (settings.contains(key))
            map[key] = settings.value(key).toString();
    const QVariantList given = settings.value("eq").toList();
    QVariantList eq;
    for (int i = 0; i < kBands; ++i) {
        bool ok = false;
        const double value = i < given.size() ? given[i].toDouble(&ok) : 0.0;
        eq << (ok && std::isfinite(value) ? std::clamp(value, -12.0, 12.0) : 0.0);
    }
    map["eq"] = eq;
    return map;
}

QVector<double> eqGains(const QVariantMap &settings) {
    QVector<double> gains;
    const QVariantList list = settings.value("eq").toList();
    for (int i = 0; i < kBands; ++i)
        gains << (i < list.size() ? list[i].toDouble() : 0.0);
    return gains;
}

double reverbSeconds(const QVariantMap &settings) {
    const Room *r = room(settings.value("room").toString());
    return (r ? r->rt60 : 2.0) * settings.value("decay", 1.0).toDouble();
}

namespace {

struct Mix {
    double dry, dryOther, wet, wetOther, echo, feedback, output;
};

Mix mixFor(const QVariantMap &s, bool bypass) {
    if (bypass)
        return {1, 0, 0, 0, 0, 0, 1};
    const double dry = fader(s.value("dryLevel").toDouble());
    const double width = s.value("width").toDouble() / 100.0;
    const double wet = s.value("reverbOn").toBool() ? fader(s.value("reverbLevel").toDouble()) : 0.0;
    const double wetWidth = s.value("reverbWidth").toDouble() / 100.0;
    const double echo = s.value("echoOn").toBool() ? fader(s.value("echoLevel").toDouble()) : 0.0;
    // Mid and side: a width of 1 leaves the stereo image alone, 0 folds it to
    // mono, and 2 doubles the difference between the channels.
    return {dry * (1 + width) / 2,
            dry * (1 - width) / 2,
            wet * (1 + wetWidth) / 2,
            wet * (1 - wetWidth) / 2,
            echo,
            s.value("echoFeedback").toDouble() / 100.0,
            dbToGain(s.value("outputGain").toDouble() + headroomDb(s))};
}

} // namespace

double headroomDb(const QVariantMap &s) {
    if (!s.value("autoHeadroom").toBool())
        return 0.0;
    double boost = 0.0;
    if (s.value("eqOn").toBool())
        for (double g : eqGains(s))
            boost = std::max(boost, g);
    const double dry = fader(s.value("dryLevel").toDouble());
    const double width = s.value("width").toDouble() / 100.0;
    const double wet = s.value("reverbOn").toBool() ? fader(s.value("reverbLevel").toDouble()) : 0.0;
    const double feedback = s.value("echoFeedback").toDouble() / 100.0;
    const double echo = s.value("echoOn").toBool() ? fader(s.value("echoLevel").toDouble()) / (1.0 - feedback) : 0.0;
    // Reverb and echo arrive after the sound they come from, so they add to
    // its peaks by about half their level.
    // Chorus and flanger add their copies over the sound; vibrato replaces it.
    // A full choir's crowd is as loud as the middle of the mix, and lifts a
    // song's peaks by up to about 4 dB.
    const QString modMode = s.value("modMode").toString();
    const bool adds = s.value("modOn").toBool() && modMode != "vibrato";
    const double modulation = adds ? (modMode == "choir" ? 0.65 : 0.5) * s.value("modMix").toDouble() / 100.0 : 0.0;
    const double level = dry * std::max(1.0, (1 + width) / 2) + 0.5 * wet + 0.5 * echo + modulation;
    const double mix = level > 1.0 ? 20.0 * std::log10(level) : 0.0;
    return -(boost + mix);
}

QList<QPair<QString, double>> controls(const QVariantMap &s, bool bypass) {
    const Mix m = mixFor(s, bypass);
    QList<QPair<QString, double>> list;
    for (const char *side : {"L", "R"}) {
        const QString mix = QStringLiteral("mix%1:").arg(side);
        list << qMakePair(mix + "Gain 1", m.dry) << qMakePair(mix + "Gain 2", m.dryOther)
             << qMakePair(mix + "Gain 3", m.wet) << qMakePair(mix + "Gain 4", m.wetOther)
             << qMakePair(mix + "Gain 5", m.echo);
        list << qMakePair(QStringLiteral("echo%1:Delay (s)").arg(side), s.value("echoTime").toDouble() / 1000.0)
             << qMakePair(QStringLiteral("echo%1:Feedback").arg(side), m.feedback);
        const bool eq = s.value("eqOn").toBool() && !bypass;
        const QVector<double> gains = eqGains(s);
        for (int i = 0; i < kBands; ++i)
            list << qMakePair(QStringLiteral("eq%1%2:Gain").arg(side).arg(i + 1), eq ? gains[i] : 0.0);
        list << qMakePair(QStringLiteral("out%1:Gain 1").arg(side), m.output);
    }
    // Off or bypassed, the mix is zero, where the plugin passes the sound
    // through untouched. The bass stays out of a chorus, and a choir keeps to
    // the singing range; a flanger sweeps more of the sound. Listening to
    // the voice the choir picks out belongs to the choir, and only while it
    // plays.
    const QString mode = s.value("modMode").toString();
    const bool modulating = s.value("modOn").toBool() && !bypass;
    list << qMakePair(QStringLiteral("mod:Mode"), double(std::max<qsizetype>(0, modulationModes().indexOf(mode))))
         << qMakePair(QStringLiteral("mod:Rate (Hz)"), s.value("modRate").toDouble())
         << qMakePair(QStringLiteral("mod:Depth"), s.value("modDepth").toDouble() / 100.0)
         << qMakePair(QStringLiteral("mod:Mix"), modulating ? s.value("modMix").toDouble() / 100.0 : 0.0)
         << qMakePair(QStringLiteral("mod:Feedback"), s.value("modFeedback").toDouble() / 100.0)
         << qMakePair(QStringLiteral("mod:Spread"), s.value("modSpread").toDouble() / 100.0)
         << qMakePair(QStringLiteral("mod:Low cut (Hz)"), mode == "flanger" ? 60.0 : mode == "choir" ? 250.0 : 200.0)
         << qMakePair(QStringLiteral("mod:Voices"), double(std::lround(s.value("modVoices").toDouble())))
         << qMakePair(QStringLiteral("mod:Focus"), s.value("modFocus").toDouble() / 100.0)
         << qMakePair(QStringLiteral("mod:Listen"), modulating && mode == "choir" && s.value("modListen").toBool() ? 1.0 : 0.0);
    list << qMakePair(QStringLiteral("preDelay:Delay (s)"), s.value("preDelay").toDouble() / 1000.0)
         << qMakePair(QStringLiteral("revHigh:Freq"), s.value("reverbTone").toDouble())
         << qMakePair(QStringLiteral("revLow:Freq"), s.value("reverbLowCut").toDouble());
    return list;
}

QString propsArgument(const QList<QPair<QString, double>> &controls) {
    QStringList parts;
    for (const auto &[name, value] : controls)
        parts << QStringLiteral("\"%1\" %2").arg(name, number(value));
    return QStringLiteral("{ params = [ %1 ] }").arg(parts.join(' '));
}

QString impulseKey(const QVariantMap &s) {
    return QStringLiteral("v1-%1-%2-%3-%4")
        .arg(s.value("room").toString())
        .arg(s.value("size").toDouble(), 0, 'f', 2)
        .arg(s.value("decay").toDouble(), 0, 'f', 2)
        .arg(s.value("damping").toDouble(), 0, 'f', 2);
}

QVector<float> impulse(const QVariantMap &s) {
    const Room *r = room(s.value("room").toString());
    if (!r)
        r = room("hall");
    const double size = s.value("size", 1.0).toDouble();
    const double damping = std::clamp(s.value("damping", r->damping).toDouble(), 0.0, 1.0);
    const double rt = std::clamp(r->rt60 * s.value("decay", 1.0).toDouble(), 0.1, 12.0);
    const double rate = kImpulseRate;
    const double onset = r->onset * size;
    const int length = int(std::min(rt * 1.15 + onset + 0.05, 9.0) * rate);
    QVector<double> channels[2] = {QVector<double>(length, 0.0), QVector<double>(length, 0.0)};

    for (int ch = 0; ch < 2; ++ch) {
        QVector<double> &out = channels[ch];
        Random random(seedFor(r->id, ch));

        // The tail: noise falling 60 dB over rt, darkening as it goes, the
        // way air and walls take the highs first. Damping sets how fast.
        const double fall = std::log(1000.0) / rt;
        const double brightest = 18000.0 * (1.0 - 0.45 * damping);
        const double darkening = (0.5 + 4.0 * damping) / rt;
        auto coefficient = [&](double cutoff) { return 1.0 - std::exp(-2.0 * kPi * cutoff / rate); };
        const double a0 = coefficient(brightest);
        double low = 0.0, tailEnergy = 0.0;
        for (int i = 0; i < length; ++i) {
            const double t = i / rate;
            const double a = coefficient(std::max(300.0, brightest * std::exp(-t * darkening)));
            low += a * (random.noise() - low);
            // Make up half of what the lowpass takes, so the lows last a
            // little longer than rt rather than the whole tail dying early.
            const double makeup = std::pow((a0 / (2.0 - a0)) / (a / (2.0 - a)), 0.25);
            const double build = onset > 0 ? 1.0 - std::exp(-3.0 * t / onset) : 1.0;
            out[i] = low * makeup * std::exp(-fall * t) * build;
            tailEnergy += out[i] * out[i];
        }

        // Early reflections: single taps off the nearest walls, louder and
        // sparser than the tail, with a little smear for surfaces that
        // aren't perfectly hard.
        if (r->earlyCount > 0) {
            const double spread = r->earlySpread * size;
            const double tap = std::sqrt(r->earlyGain * tailEnergy / r->earlyCount);
            for (int k = 0; k < r->earlyCount; ++k) {
                const double t = 0.0015 * size + spread * std::pow(random.uniform(), 1.3);
                const double level = tap * std::exp(-2.0 * t / std::max(spread, 1e-3)) * (random.uniform() < 0.5 ? -1 : 1);
                const int at = int(t * rate);
                for (int j = 0; j < 3 && at + j < length; ++j)
                    out[at + j] += level * (j == 0 ? 0.6 : j == 1 ? 0.3 : 0.1);
            }
        }

        // Distinct echoes off a far wall, as in an arena: short dark bursts,
        // a few milliseconds apart between the ears.
        for (const auto &[time, level] : r->slaps) {
            const int at = int((time * size + ch * 0.004) * rate);
            const int burst = int(0.025 * rate);
            double energy = 0.0;
            QVector<double> shape(burst);
            double smooth = 0.0;
            for (int j = 0; j < burst; ++j) {
                smooth += 0.25 * (random.noise() - smooth);
                shape[j] = smooth * std::exp(-j / (0.006 * rate));
                energy += shape[j] * shape[j];
            }
            const double scale = energy > 0 ? std::sqrt(level * tailEnergy / energy) : 0.0;
            for (int j = 0; j < burst && at + j < length; ++j)
                out[at + j] += shape[j] * scale;
        }

        // Take out DC and rumble below 30 Hz, which only muddy a reverb.
        const double hp = std::exp(-2.0 * kPi * 30.0 / rate);
        double previousIn = 0.0, previousOut = 0.0;
        for (int i = 0; i < length; ++i) {
            const double y = hp * (previousOut + out[i] - previousIn);
            previousIn = out[i];
            out[i] = previousOut = y;
        }
    }

    // The same energy for every room, so the reverb level means one thing.
    double energy = 0.0;
    for (const auto &channel : channels)
        for (double v : channel)
            energy += v * v;
    const double scale = energy > 0 ? std::sqrt(2.0 / energy) : 0.0;
    QVector<float> interleaved(length * 2);
    for (int i = 0; i < length; ++i) {
        interleaved[2 * i] = float(channels[0][i] * scale);
        interleaved[2 * i + 1] = float(channels[1][i] * scale);
    }
    return interleaved;
}

QByteArray wav(const QVector<float> &interleaved, int channels, int rate) {
    const quint32 dataSize = quint32(interleaved.size() * sizeof(float));
    QByteArray out;
    out.reserve(int(44 + dataSize));
    auto u32 = [&](quint32 v) {
        const quint32 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char *>(&le), 4);
    };
    auto u16 = [&](quint16 v) {
        const quint16 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char *>(&le), 2);
    };
    out.append("RIFF");
    u32(36 + dataSize);
    out.append("WAVEfmt ");
    u32(16);
    u16(3); // IEEE float
    u16(quint16(channels));
    u32(quint32(rate));
    u32(quint32(rate * channels * 4));
    u16(quint16(channels * 4));
    u16(32);
    out.append("data");
    u32(dataSize);
    for (float sample : interleaved) {
        quint32 bits;
        std::memcpy(&bits, &sample, 4);
        bits = qToLittleEndian(bits);
        out.append(reinterpret_cast<const char *>(&bits), 4);
    }
    return out;
}

const QStringList &modulationModes() {
    static const QStringList modes{"chorus", "flanger", "vibrato", "choir"};
    return modes;
}

bool isModulationControl(const QString &name) { return name.startsWith(QLatin1String("mod:")); }

QString engineConfig(const QVariantMap &s, const QString &impulsePath, const QString &modulationPlugin) {
    QHash<QString, double> initial;
    for (const auto &[name, value] : controls(s))
        initial[name] = value;
    auto control = [&](const QString &node, const QStringList &ports) {
        QStringList parts;
        for (const QString &port : ports)
            parts << QStringLiteral("\"%1\" = %2").arg(port, number(initial.value(node + ':' + port)));
        return QStringLiteral("control = { %1 }").arg(parts.join(' '));
    };
    QString path = impulsePath;
    path.replace('\\', "\\\\").replace('"', "\\\"");

    QStringList nodes, links;
    auto node = [&](const QString &name, const QString &label, const QString &rest = QString()) {
        nodes << QStringLiteral("          { type = builtin name = %1 label = %2 %3 }").arg(name, label, rest);
    };
    auto link = [&](const QString &from, const QString &to) {
        links << QStringLiteral("          { output = \"%1\" input = \"%2\" }").arg(from, to);
    };

    // Modulation comes first, the way a chorus pedal sits before the room, so
    // the reverb and echo carry it too. Everything after takes its sound
    // from `source`.
    node("inL", "copy");
    node("inR", "copy");
    QHash<QString, QString> source{{"L", "inL:Out"}, {"R", "inR:Out"}};
    if (!modulationPlugin.isEmpty()) {
        QString plugin = modulationPlugin;
        plugin.replace('\\', "\\\\").replace('"', "\\\"");
        nodes << QStringLiteral("          { type = ladspa name = mod plugin = \"%1\" label = soundstage_modulation %2 }")
                     .arg(plugin, control("mod", {"Mode", "Rate (Hz)", "Depth", "Mix", "Feedback", "Spread", "Low cut (Hz)",
                                                  "Voices", "Focus", "Listen"}));
        link("inL:Out", "mod:In L");
        link("inR:Out", "mod:In R");
        source = {{"L", "mod:Out L"}, {"R", "mod:Out R"}};
    }

    // The reverb listens to both channels summed, then plays a decorrelated
    // impulse into each side, which is what makes it sound wide.
    node("revIn", "mixer", "control = { \"Gain 1\" = 0.5 \"Gain 2\" = 0.5 }");
    node("preDelay", "delay", "config = { \"max-delay\" = 0.5 } " + control("preDelay", {"Delay (s)"}));
    node("revLow", "bq_highpass", "control = { \"Freq\" = " + number(initial.value("revLow:Freq")) + " \"Q\" = 0.707 }");
    node("revHigh", "bq_lowpass", "control = { \"Freq\" = " + number(initial.value("revHigh:Freq")) + " \"Q\" = 0.707 }");
    for (int ch = 0; ch < 2; ++ch)
        node(ch ? "convR" : "convL", "convolver",
             QStringLiteral("config = { filename = \"%1\" channel = %2 gain = 1.0 }").arg(path).arg(ch));
    link(source["L"], "revIn:In 1");
    link(source["R"], "revIn:In 2");
    link("revIn:Out", "preDelay:In");
    link("preDelay:Out", "revLow:In");
    link("revLow:Out", "revHigh:In");
    link("revHigh:Out", "convL:In");
    link("revHigh:Out", "convR:In");

    for (const QString side : {"L", "R"}) {
        const QString other = side == "L" ? "R" : "L";
        const QString echo = "echo" + side, tone = "echoTone" + side, mix = "mix" + side;
        node(echo, "delay", "config = { \"max-delay\" = 2.0 } " + control(echo, {"Delay (s)", "Feedback"}));
        node(tone, "bq_lowpass", "control = { \"Freq\" = 5000.0 \"Q\" = 0.707 }");
        node(mix, "mixer", control(mix, {"Gain 1", "Gain 2", "Gain 3", "Gain 4", "Gain 5"}));
        link(source[side], echo + ":In");
        link(echo + ":Out", tone + ":In");
        link(source[side], mix + ":In 1");
        link(source[other], mix + ":In 2");
        link("conv" + side + ":Out", mix + ":In 3");
        link("conv" + other + ":Out", mix + ":In 4");
        link(tone + ":Out", mix + ":In 5");

        // The equalizer comes last, so it shapes the room as well as the music.
        QString previous = mix + ":Out";
        for (int i = 0; i < kBands; ++i) {
            const QString band = QStringLiteral("eq%1%2").arg(side).arg(i + 1);
            node(band, "bq_peaking",
                 QStringLiteral("control = { \"Freq\" = %1 \"Q\" = %2 \"Gain\" = %3 }")
                     .arg(number(kBandFrequencies[i]), number(kBandQ), number(initial.value(band + ":Gain"))));
            link(previous, band + ":In");
            previous = band + ":Out";
        }
        node("out" + side, "mixer", control("out" + side, {"Gain 1"}));
        link(previous, "out" + side + ":In 1");
    }

    return QStringLiteral(R"(# Written by Soundstage; it is rewritten whenever a setting changes.
%4
context.spa-libs = {
    audio.convert.* = audioconvert/libspa-audioconvert
    support.*       = support/libspa-support
}
context.modules = [
  { name = libpipewire-module-rt flags = [ ifexists nofail ] }
  { name = libpipewire-module-protocol-native }
  { name = libpipewire-module-client-node }
  { name = libpipewire-module-adapter }
  { name = libpipewire-module-filter-chain
    args = {
      node.description = "Soundstage"
      media.name       = "Soundstage"
      filter.graph = {
        nodes = [
%1
        ]
        links = [
%2
        ]
        inputs  = [ "inL:In" "inR:In" ]
        outputs = [ "outL:Out" "outR:Out" ]
      }
      audio.channels = 2
      audio.position = [ FL FR ]
      capture.props = {
        node.name         = "%3"
        media.class       = Audio/Sink
        filter.smart      = true
        filter.smart.name = "%3"
      }
      playback.props = {
        node.name    = "%3.output"
        node.passive = true
        media.role   = "DSP"
      }
    }
  }
]
)")
        .arg(nodes.join('\n'), links.join('\n'), QString::fromLatin1(kNodeName),
             modulationPlugin.isEmpty() ? QStringLiteral("#") : QString::fromLatin1(kModulationMarker));
}

double eqResponseDb(const QVector<double> &gains, double frequency, double rate) {
    double total = 0.0;
    const std::complex<double> z = std::polar(1.0, -2.0 * kPi * frequency / rate);
    for (int i = 0; i < kBands && i < gains.size(); ++i) {
        if (gains[i] == 0.0)
            continue;
        // The peaking biquad from the Audio EQ Cookbook, as PipeWire builds it.
        const double A = std::pow(10.0, gains[i] / 40.0);
        const double w0 = 2.0 * kPi * kBandFrequencies[i] / rate;
        const double alpha = std::sin(w0) / (2.0 * kBandQ);
        const double c = std::cos(w0);
        const std::complex<double> num = (1 + alpha * A) + (-2 * c) * z + (1 - alpha * A) * z * z;
        const std::complex<double> den = (1 + alpha / A) + (-2 * c) * z + (1 - alpha / A) * z * z;
        total += 20.0 * std::log10(std::abs(num / den));
    }
    return total;
}

QVector<double> curveFrequencies(int points) {
    QVector<double> list;
    // Each band gets an equal share of the width with its frequency in the
    // middle, the way the sliders stand under the curve: half an octave below
    // the lowest band to half an octave above the highest.
    for (int i = 0; i < points; ++i)
        list << kBandFrequencies[0] * std::pow(2.0, kBands * double(i) / (points - 1) - 0.5);
    return list;
}

} // namespace dsp
