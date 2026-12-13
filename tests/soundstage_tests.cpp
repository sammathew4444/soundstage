#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlExpression>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtEndian>
#include <QSignalSpy>
#include <QtTest>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <QElapsedTimer>
#include <QRandomGenerator>

#include "backend.h"
#include "dsp.h"
#include "modulation.h"
#include "vocalfocus.h"
#include "engine.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}


// Stands in for PipeWire and systemd: records what the backend asks of it.
class FakeEngine : public Engine {
public:
    using Engine::Engine;
    void start(const QVariantMap &settings) override {
        starts << settings;
        m_running = true;
        emit changed();
    }
    void stop() override {
        ++stops;
        m_running = false;
        emit changed();
    }
    void setControls(const QList<QPair<QString, double>> &list) override { controls << list; }
    void saveConfig(const QVariantMap &settings) override { saved << settings; }
    void refresh() override { ++refreshes; }
    bool running() const override { return m_running; }
    bool busy() const override { return false; }
    QString error() const override { return QString(); }
    QString output() const override { return "Test Speakers"; }

    double control(const QString &name) const {
        for (const auto &[key, value] : controls.value(controls.size() - 1))
            if (key == name)
                return value;
        return qQNaN();
    }

    QList<QVariantMap> starts;
    QList<QList<QPair<QString, double>>> controls;
    QList<QVariantMap> saved;
    int stops = 0;
    int refreshes = 0;
    bool m_running = false;
};

} // namespace

class SoundstageTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    // The sound itself.

    void settingsAreClampedAndCompleted() {
        const QVariantMap s = dsp::normalized({{"reverbLevel", 500}, {"room", "nowhere"}, {"eq", QVariantList{20, "x"}},
                                               {"preDelay", qQNaN()}});
        QCOMPARE(s.value("reverbLevel").toDouble(), 100.0);
        QCOMPARE(s.value("room").toString(), QString("hall"));
        QCOMPARE(s.value("preDelay").toDouble(), dsp::param("preDelay")->def);
        const QVector<double> eq = dsp::eqGains(s);
        QCOMPARE(eq.size(), dsp::kBands);
        QCOMPARE(eq[0], 12.0);
        QCOMPARE(eq[1], 0.0);
    }

    void scenesSetTheRoomAndLeaveTheEqualizer() {
        QVariantMap s = dsp::applyEqPreset(dsp::defaults(), "bass");
        s["outputGain"] = -3;
        s = dsp::applyScene(s, "arena");
        QCOMPARE(s.value("room").toString(), QString("arena"));
        QCOMPARE(s.value("scene").toString(), QString("arena"));
        QCOMPARE(s.value("damping").toDouble(), dsp::room("arena")->damping);
        QCOMPARE(s.value("eqPreset").toString(), QString("bass"));
        QCOMPARE(s.value("outputGain").toDouble(), -3.0);
        QVERIFY(dsp::applyScene(s, "canyon").value("echoOn").toBool());
        QCOMPARE(dsp::applyScene(s, "nope"), s);
    }

    void bypassPassesTheSoundThrough() {
        QVariantMap s = dsp::applyScene(dsp::applyEqPreset(dsp::defaults(), "rock"), "cathedral");
        QHash<QString, double> c;
        for (const auto &[k, v] : dsp::controls(s, true))
            c[k] = v;
        QCOMPARE(c.value("mixL:Gain 1"), 1.0);
        QCOMPARE(c.value("mixL:Gain 2"), 0.0);
        QCOMPARE(c.value("mixR:Gain 3"), 0.0);
        QCOMPARE(c.value("mixR:Gain 5"), 0.0);
        QCOMPARE(c.value("eqL1:Gain"), 0.0);
        QCOMPARE(c.value("outR:Gain 1"), 1.0);
    }

    void controlsFollowTheSettings() {
        QVariantMap s = dsp::defaults();
        s["reverbLevel"] = 50;
        s["width"] = 0; // mono
        s["eqOn"] = true;
        s["eq"] = QVariantList{3, 0, 0, 0, 0, 0, 0, 0, 0, -2};
        s["autoHeadroom"] = false;
        QHash<QString, double> c;
        for (const auto &[k, v] : dsp::controls(s))
            c[k] = v;
        QCOMPARE(c.value("mixL:Gain 1"), 0.5);
        QCOMPARE(c.value("mixL:Gain 2"), 0.5);
        QVERIFY(qAbs(c.value("mixL:Gain 3") + c.value("mixL:Gain 4") - 0.25) < 1e-9);
        QCOMPARE(c.value("eqR1:Gain"), 3.0);
        QCOMPARE(c.value("eqR10:Gain"), -2.0);
        QCOMPARE(c.value("preDelay:Delay (s)"), s.value("preDelay").toDouble() / 1000);
        s["reverbOn"] = false;
        for (const auto &[k, v] : dsp::controls(s))
            if (k.startsWith("mixL:Gain 3"))
                QCOMPARE(v, 0.0);
        QCOMPARE(dsp::propsArgument({{"a:Gain 1", 0.5}, {"b:Freq", 8000}}),
                 QString("{ params = [ \"a:Gain 1\" 0.5 \"b:Freq\" 8000 ] }"));
    }

    void headroomCoversBoosts() {
        QVariantMap s = dsp::defaults();
        s["reverbOn"] = false;
        s["width"] = 100;
        QCOMPARE(dsp::headroomDb(s), 0.0);
        s["eq"] = QVariantList{0, 0, 6, 0, 0, 0, 0, 0, 0, 0};
        QCOMPARE(dsp::headroomDb(s), -6.0);
        s["autoHeadroom"] = false;
        QCOMPARE(dsp::headroomDb(s), 0.0);
    }

    void engineConfigIsASmartFilter() {
        const QString config = dsp::engineConfig(dsp::defaults(), "/tmp/a \"room\".wav");
        QVERIFY(config.contains("filter.smart      = true"));
        QVERIFY(config.contains("media.class       = Audio/Sink"));
        QVERIFY(config.contains("filename = \"/tmp/a \\\"room\\\".wav\" channel = 1"));
        QVERIFY(config.contains("inputs  = [ \"inL:In\" \"inR:In\" ]"));
        // Ten bands each side, each linked once.
        QCOMPARE(config.count("label = bq_peaking"), 2 * dsp::kBands);
        QCOMPARE(config.count("input = \"eqL"), dsp::kBands);
        // Every node a link names exists.
        static const QRegularExpression linked("(?:output|input) = \"([A-Za-z0-9]+):");
        static const QRegularExpression named("name = ([A-Za-z0-9]+) (?:label|plugin)");
        QSet<QString> nodes;
        for (auto it = named.globalMatch(config); it.hasNext();)
            nodes << it.next().captured(1);
        for (auto it = linked.globalMatch(config); it.hasNext();) {
            const QString node = it.next().captured(1);
            QVERIFY2(nodes.contains(node), qPrintable(node));
        }
        // The config never takes the locale's decimal comma.
        QVERIFY(config.contains("\"Q\" = 1.41"));
    }

    void modulationSitsFirstInTheGraph() {
        // Without the plugin there is no trace of it.
        const QString plain = dsp::engineConfig(dsp::defaults(), "/tmp/room.wav");
        QVERIFY(!plain.contains("name = mod") && !plain.contains("mod:"));

        QVariantMap s = dsp::defaults();
        const QString config = dsp::engineConfig(s, "/tmp/room.wav", "/opt/a \"b\"/mod.so");
        QVERIFY(config.contains(dsp::kModulationMarker));
        QVERIFY(!plain.contains(dsp::kModulationMarker));
        QVERIFY(config.contains("type = ladspa name = mod plugin = \"/opt/a \\\"b\\\"/mod.so\" label = soundstage_modulation"));
        QVERIFY(config.contains("{ output = \"inL:Out\" input = \"mod:In L\" }"));
        // Everything after it hears it: the reverb, the echo and the dry path.
        QVERIFY(config.contains("{ output = \"mod:Out L\" input = \"revIn:In 1\" }"));
        QVERIFY(config.contains("{ output = \"mod:Out R\" input = \"echoR:In\" }"));
        QVERIFY(config.contains("{ output = \"mod:Out L\" input = \"mixR:In 2\" }"));
        QVERIFY(!config.contains("{ output = \"inL:Out\" input = \"mixL"));
        static const QRegularExpression linked("(?:output|input) = \"([A-Za-z0-9]+):");
        static const QRegularExpression named("name = ([A-Za-z0-9]+) (?:label|plugin)");
        QSet<QString> nodes;
        for (auto it = named.globalMatch(config); it.hasNext();)
            nodes << it.next().captured(1);
        for (auto it = linked.globalMatch(config); it.hasNext();) {
            const QString node = it.next().captured(1);
            QVERIFY2(nodes.contains(node), qPrintable(node));
        }
    }

    void modulationControlsFollowTheSettings() {
        auto value = [](const QList<QPair<QString, double>> &list, const QString &name) {
            for (const auto &[key, v] : list)
                if (key == name)
                    return v;
            return qQNaN();
        };
        QVariantMap s = dsp::defaults();
        // Off, the mix is zero, where the plugin passes the sound through.
        QCOMPARE(value(dsp::controls(s), "mod:Mix"), 0.0);
        s["modOn"] = true;
        s["modMix"] = 60;
        s["modMode"] = "flanger";
        QCOMPARE(value(dsp::controls(s), "mod:Mix"), 0.6);
        QCOMPARE(value(dsp::controls(s), "mod:Mode"), 1.0);
        QCOMPARE(value(dsp::controls(s), "mod:Low cut (Hz)"), 60.0);
        QCOMPARE(value(dsp::controls(s, true), "mod:Mix"), 0.0);
        s["modMode"] = "choir";
        s["modVoices"] = 6.4;
        QCOMPARE(value(dsp::controls(s), "mod:Mode"), 3.0);
        QCOMPARE(value(dsp::controls(s), "mod:Low cut (Hz)"), 250.0);
        QCOMPARE(value(dsp::controls(s), "mod:Voices"), 6.0);
        QCOMPARE(dsp::normalized(s)["modVoices"].toDouble(), 6.0);
        QCOMPARE(value(dsp::controls(s), "mod:Focus"), 0.6);
        // Listening belongs to a playing choir, and to nothing else.
        QCOMPARE(value(dsp::controls(s), "mod:Listen"), 0.0);
        s["modListen"] = true;
        QCOMPARE(value(dsp::controls(s), "mod:Listen"), 1.0);
        QCOMPARE(value(dsp::controls(s, true), "mod:Listen"), 0.0);
        s["modMode"] = "chorus";
        QCOMPARE(value(dsp::controls(s), "mod:Listen"), 0.0);
        s["modMode"] = "choir";
        s["modOn"] = false;
        QCOMPARE(value(dsp::controls(s), "mod:Listen"), 0.0);
        s["modOn"] = true;
        s["modListen"] = false;
        QVERIFY(dsp::isModulationControl("mod:Rate (Hz)"));
        QVERIFY(!dsp::isModulationControl("mixL:Gain 1"));

        // A mode it doesn't know falls back to chorus; numbers are clamped.
        s["modMode"] = "phaser";
        s["modRate"] = 99;
        const QVariantMap n = dsp::normalized(s);
        QCOMPARE(n["modMode"].toString(), QString("chorus"));
        QCOMPARE(n["modRate"].toDouble(), 8.0);

        // Chorus adds to the peaks and the headroom makes room; vibrato doesn't.
        QVariantMap quiet = dsp::defaults();
        quiet["reverbOn"] = false;
        quiet["width"] = 100;
        quiet["modOn"] = true;
        quiet["modMix"] = 100;
        QVERIFY(dsp::headroomDb(quiet) < -3.0);
        quiet["modMode"] = "vibrato";
        QCOMPARE(dsp::headroomDb(quiet), 0.0);
    }

    void modulationIsASettingNotAScene() {
        QTemporaryDir dir;
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        backend.applyScene("arena");
        backend.change("modMode", "vibrato");
        backend.toggle("modOn");
        QCOMPARE(backend.settings()["modMode"].toString(), QString("vibrato"));
        QVERIFY(backend.settings()["modOn"].toBool());
        // Like the equalizer, it rides on top of whichever room is playing.
        QCOMPARE(backend.settings()["scene"].toString(), QString("arena"));
        backend.change("modMode", "phaser");
        QCOMPARE(backend.settings()["modMode"].toString(), QString("vibrato"));
        backend.undo();
        QVERIFY(!backend.settings()["modOn"].toBool());
    }

    void modulationPassesThroughWhenOff() {
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings off;
        off.mix = 0;
        QVector<float> l(4096), r(4096);
        for (int i = 0; i < l.size(); ++i) {
            l[i] = std::sin(i * 0.031f) * 0.8f;
            r[i] = std::cos(i * 0.017f) * 0.5f;
        }
        const QVector<float> inL = l, inR = r;
        // In place, the way PipeWire may hand it the buffers.
        effect.process(l.data(), r.data(), l.data(), r.data(), l.size(), off);
        QCOMPARE(l, inL);
        QCOMPARE(r, inR);
    }

    void chorusLeavesTheBassAlone() {
        auto change = [](float frequency, int mode) {
            dsp::Modulation effect(48000);
            dsp::Modulation::Settings s;
            s.mode = mode;
            s.mix = 1;
            s.depth = 1;
            const int n = 48000 * 2;
            QVector<float> l(n), r(n), outL(n), outR(n);
            for (int i = 0; i < n; ++i)
                l[i] = r[i] = 0.5f * std::sin(2 * 3.14159265f * frequency * i / 48000);
            effect.process(l.data(), r.data(), outL.data(), outR.data(), n, s);
            double in = 0, diff = 0;
            for (int i = n / 2; i < n; ++i) {
                in += l[i] * l[i];
                diff += (outL[i] - l[i]) * (outL[i] - l[i]);
            }
            return std::sqrt(diff / in);
        };
        // A 1 kHz tone gains a moving copy of itself; a 40 Hz bass barely changes.
        QVERIFY2(change(1000, dsp::Modulation::Chorus) > 0.3, qPrintable(QString::number(change(1000, 0))));
        QVERIFY2(change(40, dsp::Modulation::Chorus) < 0.08, qPrintable(QString::number(change(40, 0))));
    }

    void vibratoBendsThePitch() {
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings s;
        s.mode = dsp::Modulation::Vibrato;
        s.mix = 1;
        s.depth = 1;
        s.rate = 5;
        s.spread = 0;
        const int n = 48000 * 2;
        QVector<float> l(n), r(n);
        for (int i = 0; i < n; ++i)
            l[i] = r[i] = std::sin(2 * 3.14159265f * 1000 * i / 48000);
        effect.process(l.data(), r.data(), l.data(), r.data(), n, s);
        // The time between upward zero crossings gives the pitch, cycle by cycle.
        double previous = -1, lowest = 1e9, highest = 0;
        for (int i = 4800; i < n; ++i) {
            if (l[i - 1] < 0 && l[i] >= 0) {
                const double t = i - 1 + l[i - 1] / (l[i - 1] - l[i]);
                if (previous >= 0) {
                    const double frequency = 48000 / (t - previous);
                    lowest = std::min(lowest, frequency);
                    highest = std::max(highest, frequency);
                }
                previous = t;
            }
        }
        // About a semitone either way at full depth: clearly heard, still musical.
        QVERIFY2(lowest < 975 && highest > 1025, qPrintable(QStringLiteral("%1 to %2 Hz").arg(lowest).arg(highest)));
        QVERIFY2(lowest > 900 && highest < 1100, qPrintable(QStringLiteral("%1 to %2 Hz").arg(lowest).arg(highest)));
    }

    void flangerStaysBounded() {
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings s;
        s.mode = dsp::Modulation::Flanger;
        s.mix = 1;
        s.depth = 1;
        s.feedback = 0.85f;
        s.rate = 0.3f;
        QRandomGenerator random(7);
        const int n = 48000 * 10;
        QVector<float> l(n), r(n);
        for (int i = 0; i < n; ++i) {
            l[i] = float(random.generateDouble() * 2 - 1) * 0.5f;
            r[i] = float(random.generateDouble() * 2 - 1) * 0.5f;
        }
        effect.process(l.data(), r.data(), l.data(), r.data(), n, s);
        float peak = 0;
        for (int i = 0; i < n; ++i) {
            QVERIFY(std::isfinite(l[i]) && std::isfinite(r[i]));
            peak = std::max({peak, std::fabs(l[i]), std::fabs(r[i])});
        }
        QVERIFY2(peak < 2.5f, qPrintable(QString::number(peak)));
    }

    void modulationChangesDontClick() {
        // A low tone moves at most 0.013 a sample. Switching modes and turning
        // the effect on and off mid-tone must not jump much further than that.
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings s;
        const int block = 256, blocks = 48000 * 4 / block;
        float last = 0, worst = 0;
        long t = 0;
        for (int b = 0; b < blocks; ++b) {
            s.mode = (b / 40) % 4;
            s.voices = 2 + (b / 29) % 7;
            s.listen = (b / 37) % 3 == 0;
            s.mix = (b / 25) % 2 ? 1.0f : 0.0f;
            s.depth = (b / 33) % 2 ? 1.0f : 0.2f;
            float l[block], r[block];
            for (int i = 0; i < block; ++i, ++t)
                l[i] = r[i] = 0.5f * std::sin(2 * 3.14159265f * 200 * t / 48000);
            effect.process(l, r, l, r, block, s);
            for (int i = 0; i < block; ++i) {
                if (b || i)
                    worst = std::max(worst, std::fabs(l[i] - last));
                last = l[i];
            }
        }
        QVERIFY2(worst < 0.05f, qPrintable(QString::number(worst)));
    }

    // A second of a sung-like note: a 220 Hz tone and its harmonics.
    static QVector<float> note(float gain = 0.3f, float root = 220) {
        QVector<float> x(48000);
        for (int i = 0; i < x.size(); ++i)
            for (int k = 1; k <= 12; ++k)
                x[i] += gain / k * std::sin(2 * 3.14159265f * root * k * i / 48000);
        return x;
    }

    static QVector<float> tone(float frequency, float gain = 0.5f) {
        QVector<float> x(48000);
        for (int i = 0; i < x.size(); ++i)
            x[i] = gain * std::sin(2 * 3.14159265f * frequency * i / 48000);
        return x;
    }

    // A snare hit four times a second: noise dying away over 60 ms.
    static QVector<float> hits(float gain = 0.5f) {
        QVector<float> x(48000);
        QRandomGenerator random(7);
        for (int i = 0; i < x.size(); ++i)
            x[i] = gain * float(random.generateDouble() * 2 - 1) * std::exp(-float(i % 12000) / 2880.0f);
        return x;
    }

    static QVector<float> scaled(const QVector<float> &x, float gain) {
        QVector<float> y(x);
        for (float &v : y)
            v *= gain;
        return y;
    }

    // How much a choir adds to a second of sound, as a share of it, over
    // the last half second.
    static double choirChange(const QVector<float> &l, const QVector<float> &r, int voices = 6) {
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings s;
        s.mode = dsp::Modulation::Choir;
        s.mix = 1;
        s.depth = 1;
        s.voices = voices;
        s.lowCut = 250;
        const int n = int(l.size());
        QVector<float> outL(n), outR(n);
        effect.process(l.data(), r.data(), outL.data(), outR.data(), n, s);
        double in = 0, diff = 0;
        for (int i = n / 2; i < n; ++i) {
            in += l[i] * l[i] + r[i] * r[i];
            diff += (outL[i] - l[i]) * (outL[i] - l[i]) + (outR[i] - r[i]) * (outR[i] - r[i]);
        }
        return std::sqrt(diff / in);
    }

    void choirFollowsTheSinger() {
        // A voice in the middle draws a crowd. A guitar panned to one side,
        // or to both but opposite, draws none, though half of it is in the
        // middle of the mix.
        const QVector<float> voice = note(), silence(48000);
        const double sung = choirChange(voice, voice);
        // At full mix, the crowd is at least as loud as the singer it
        // follows: picking the voice out costs it level, which the choir
        // gives back.
        QVERIFY2(sung > 1.0, qPrintable(QString::number(sung)));
        QVERIFY2(choirChange(voice, silence) < 0.01 * sung, qPrintable(QString::number(choirChange(voice, silence))));
        QVERIFY2(choirChange(voice, scaled(voice, -1)) < 0.01 * sung,
                 qPrintable(QString::number(choirChange(voice, scaled(voice, -1)))));
        // Mostly to one side, as a guitar often is, it draws a crowd a
        // tenth the size at most.
        QVERIFY2(choirChange(voice, scaled(voice, 0.3f)) < 0.1 * sung,
                 qPrintable(QString::number(choirChange(voice, scaled(voice, 0.3f)))));
    }

    void choirLeavesTheDrumsAlone() {
        // A snare in the middle of the mix, as loud as the voice, draws a
        // far smaller crowd than the voice does.
        const QVector<float> voice = note(), snare = hits();
        double v = 0, d = 0;
        for (int i = 0; i < 48000; ++i) {
            v += voice[i] * voice[i];
            d += snare[i] * snare[i];
        }
        const QVector<float> level = scaled(snare, float(std::sqrt(v / d)));
        const double sung = choirChange(voice, voice), hit = choirChange(level, level);
        QVERIFY2(hit < 0.25 * sung, qPrintable(QStringLiteral("%1 against %2").arg(hit).arg(sung)));
    }

    void choirKeepsToTheSingingRange() {
        const double voice = choirChange(tone(1000), tone(1000));
        QVERIFY2(choirChange(tone(50), tone(50)) < 0.05 * voice, qPrintable(QString::number(choirChange(tone(50), tone(50)))));
        QVERIFY2(choirChange(tone(14000), tone(14000)) < 0.05 * voice,
                 qPrintable(QString::number(choirChange(tone(14000), tone(14000)))));
    }

    void vocalFocusRebuildsAHeldNote() {
        // With nothing else playing, a held note in the middle of the mix
        // and of the singing range comes out as it went in, latency()
        // samples later: the analysis and the rebuilding undo each other.
        dsp::VocalFocus focus(48000);
        const QVector<float> voice = note(0.3f, 440);
        QVector<float> out(voice.size());
        for (int i = 0; i < voice.size(); ++i)
            out[i] = focus.next(voice[i], voice[i], 0.0f);
        const int late = focus.latency();
        QCOMPARE(late, 1024);
        double vv = 0, vo = 0, oo = 0;
        for (int i = 24000; i < voice.size(); ++i) {
            vv += double(voice[i - late]) * voice[i - late];
            vo += double(voice[i - late]) * out[i];
            oo += double(out[i]) * out[i];
        }
        QVERIFY2(vo / std::sqrt(vv * oo) > 0.97, qPrintable(QString::number(vo / std::sqrt(vv * oo))));
        QVERIFY2(oo > 0.8 * vv && oo < 1.05 * vv, qPrintable(QString::number(oo / vv)));
    }

    void vocalFocusRestartsCleanly() {
        dsp::VocalFocus focus(48000);
        const QVector<float> voice = note();
        for (int i = 0; i < 4800; ++i)
            focus.next(voice[i], voice[i], 0.6f);
        focus.reset();
        // Nothing of before comes out after a reset.
        for (int i = 0; i < focus.latency(); ++i)
            QCOMPARE(focus.next(0.0f, 0.0f, 0.6f), 0.0f);
    }

    void listeningPlaysOnlyTheVoice() {
        // Listening, the sound is replaced by the voice picked out of it:
        // the singer in the middle stays, the guitar to the left goes, and
        // what is left is the same in both ears.
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings s;
        s.mode = dsp::Modulation::Choir;
        s.mix = 0;
        s.listen = true;
        const QVector<float> voice = note(), guitar = note(0.3f, 330);
        const int n = int(voice.size());
        QVector<float> l(n), r(n), outL(n), outR(n);
        for (int i = 0; i < n; ++i) {
            l[i] = voice[i] + guitar[i];
            r[i] = voice[i];
        }
        effect.process(l.data(), r.data(), outL.data(), outR.data(), n, s);
        double gg = 0, go = 0, vv = 0, vo = 0, oo = 0, sides = 0;
        const int late = 1024;
        for (int i = n / 2; i < n; ++i) {
            gg += double(guitar[i - late]) * guitar[i - late];
            go += double(guitar[i - late]) * outL[i];
            vv += double(voice[i - late]) * voice[i - late];
            vo += double(voice[i - late]) * outL[i];
            oo += double(outL[i]) * outL[i];
            sides += double(outL[i] - outR[i]) * (outL[i] - outR[i]);
        }
        QVERIFY2(vo / std::sqrt(vv * oo) > 0.8, qPrintable(QString::number(vo / std::sqrt(vv * oo))));
        QVERIFY2(std::fabs(go / gg) < 0.1, qPrintable(QString::number(go / gg)));
        QCOMPARE(sides, 0.0);

        // And listening stops: the sound as it came, once the fade is over.
        s.listen = false;
        effect.process(l.data(), r.data(), outL.data(), outR.data(), n, s);
        for (int i = n / 2; i < n; ++i)
            QCOMPARE(outL[i], l[i]);
    }

    void voicesKeepTheLevel() {
        // More voices sound bigger, not louder: two and eight stay within
        // a few dB of each other, in a chorus and in a choir.
        for (int mode : {int(dsp::Modulation::Chorus), int(dsp::Modulation::Choir)}) {
            double level[2];
            for (int k = 0; k < 2; ++k) {
                dsp::Modulation effect(48000);
                dsp::Modulation::Settings s;
                s.mode = mode;
                s.mix = 1;
                s.voices = k ? 8 : 2;
                QRandomGenerator random(3);
                const int n = 48000 * 2;
                QVector<float> l(n), r(n), outL(n), outR(n);
                for (int i = 0; i < n; ++i)
                    l[i] = r[i] = float(random.generateDouble() * 2 - 1) * 0.3f;
                effect.process(l.data(), r.data(), outL.data(), outR.data(), n, s);
                double e = 0;
                for (int i = n / 2; i < n; ++i)
                    e += (outL[i] - l[i]) * (outL[i] - l[i]);
                level[k] = 10 * std::log10(e);
            }
            QVERIFY2(std::fabs(level[1] - level[0]) < 4, qPrintable(QStringLiteral("mode %1: %2 dB").arg(mode).arg(level[1] - level[0])));
        }
    }

    void modulationKeepsUpWithRealTime() {
        // A minute of stereo sound, in PipeWire-sized blocks, in the mode
        // that does the most work.
        dsp::Modulation effect(48000);
        dsp::Modulation::Settings s;
        s.mix = 0.5f;
        const int block = 256, blocks = 48000 * 60 / block;
        std::vector<float> l(block), r(block), outL(block), outR(block);
        for (int i = 0; i < block; ++i)
            l[i] = r[i] = std::sin(i * 0.1f);
        QElapsedTimer timer;
        timer.start();
        for (int b = 0; b < blocks; ++b)
            effect.process(l.data(), r.data(), outL.data(), outR.data(), block, s);
        const double share = timer.nsecsElapsed() / 1e9 / 60.0;
        qInfo("chorus, 4 voices: %.3f%% of one core", share * 100);
        // Real time is 100%; even a slow machine should stay far below 2%.
        QVERIFY2(share < 0.02, qPrintable(QString::number(share)));

        dsp::Modulation choir(48000);
        s.mode = dsp::Modulation::Choir;
        s.voices = 8;
        timer.restart();
        for (int b = 0; b < blocks; ++b)
            choir.process(l.data(), r.data(), outL.data(), outR.data(), block, s);
        const double choirShare = timer.nsecsElapsed() / 1e9 / 60.0;
        qInfo("choir, 8 voices: %.3f%% of one core", choirShare * 100);
        QVERIFY2(choirShare < 0.02, qPrintable(QString::number(choirShare)));
    }

    void pluginLoadsTheWayPipeWireLoadsIt() {
        void *library = dlopen(SOUNDSTAGE_MODULATION_PLUGIN, RTLD_NOW | RTLD_LOCAL);
        QVERIFY2(library, dlerror());
        struct Descriptor {
            unsigned long id;
            const char *label;
            int properties;
            const char *name, *maker, *copyright;
            unsigned long portCount;
            const int *ports;
            const char *const *names;
            const void *hints;
            void *data;
            void *(*instantiate)(const Descriptor *, unsigned long);
            void (*connect)(void *, unsigned long, float *);
            void (*activate)(void *);
            void (*run)(void *, unsigned long);
            void *runAdding, *setGain, *deactivate;
            void (*cleanup)(void *);
        };
        using Entry = const Descriptor *(*)(unsigned long);
        auto entry = reinterpret_cast<Entry>(dlsym(library, "ladspa_descriptor"));
        QVERIFY(entry);
        const Descriptor *d = entry(0);
        QVERIFY(d && !entry(1));
        QCOMPARE(QString(d->label), QString("soundstage_modulation"));
        QStringList names;
        for (unsigned long i = 0; i < d->portCount; ++i)
            names << d->names[i];
        // The names the engine's config and pw-cli use.
        for (const char *name : {"In L", "In R", "Out L", "Out R", "Mode", "Rate (Hz)", "Depth", "Mix", "Feedback",
                                    "Spread", "Low cut (Hz)", "Voices", "Focus", "Listen"})
            QVERIFY2(names.contains(name), qPrintable(name));

        void *instance = d->instantiate(d, 48000);
        QVERIFY(instance);
        float in[2][512], out[2][512], controls[10] = {0, 0.6f, 0.5f, 0, 0.5f, 0.7f, 200, 4, 0.6f, 0};
        for (int i = 0; i < 512; ++i)
            in[0][i] = in[1][i] = std::sin(i * 0.05f);
        for (unsigned long i = 0; i < 4; ++i)
            d->connect(instance, i, i < 2 ? in[i] : out[i - 2]);
        for (unsigned long i = 0; i < 10; ++i)
            d->connect(instance, 4 + i, &controls[i]);
        d->activate(instance);
        d->run(instance, 512);
        QCOMPARE(std::memcmp(in, out, sizeof in), 0);
        controls[3] = 1; // the mix: now it changes the sound
        for (int k = 0; k < 20; ++k)
            d->run(instance, 512);
        QVERIFY(std::memcmp(in, out, sizeof in) != 0);
        d->cleanup(instance);
        dlclose(library);
    }

    void impulsesAreRepeatableAndLevel() {
        QVariantMap hall = dsp::applyScene(dsp::defaults(), "hall");
        const QVector<float> a = dsp::impulse(hall);
        QCOMPARE(a, dsp::impulse(hall));
        auto energy = [](const QVector<float> &ir) {
            double e = 0;
            for (float v : ir)
                e += double(v) * v;
            return e;
        };
        QVERIFY(qAbs(energy(a) - 2.0) < 1e-3);
        QVariantMap studio = dsp::applyScene(dsp::defaults(), "studio");
        const QVector<float> b = dsp::impulse(studio);
        QVERIFY(qAbs(energy(b) - 2.0) < 1e-3);
        QVERIFY(b.size() < a.size());
        hall["decay"] = 2.0;
        QVERIFY(dsp::impulse(hall).size() > a.size());
        QVERIFY(dsp::impulseKey(hall) != dsp::impulseKey(dsp::applyScene(dsp::defaults(), "hall")));
        // The two sides differ, which is what makes the reverb wide.
        int different = 0;
        for (int i = 0; i + 1 < a.size(); i += 2)
            different += a[i] != a[i + 1];
        QVERIFY(different > a.size() / 4);
    }

    void wavHeaderDescribesFloatStereo() {
        const QByteArray w = dsp::wav({0.5f, -0.5f, 0.25f, 0.0f}, 2, 48000);
        QCOMPARE(w.size(), 44 + 16);
        QVERIFY(w.startsWith("RIFF"));
        QCOMPARE(w.mid(8, 8), QByteArray("WAVEfmt "));
        QCOMPARE(qFromLittleEndian<quint16>(w.constData() + 20), quint16(3));
        QCOMPARE(qFromLittleEndian<quint16>(w.constData() + 22), quint16(2));
        QCOMPARE(qFromLittleEndian<quint32>(w.constData() + 24), quint32(48000));
        QCOMPARE(qFromLittleEndian<quint32>(w.constData() + 40), quint32(16));
    }

    void equalizerResponseMeetsEachBand() {
        QVector<double> gains(dsp::kBands, 0.0);
        gains[5] = 6.0;
        QVERIFY(qAbs(dsp::eqResponseDb(gains, 1000) - 6.0) < 0.01);
        QVERIFY(qAbs(dsp::eqResponseDb(gains, 31)) < 0.1);
        QCOMPARE(dsp::eqResponseDb(QVector<double>(dsp::kBands, 0.0), 440), 0.0);
        const QVector<double> f = dsp::curveFrequencies(11);
        QVERIFY(qAbs(f[0] - 31 / std::sqrt(2.0)) < 0.01);
        QVERIFY(f.last() < 24000);
    }

    void unitStartsWithPipeWire() {
        const QString unit = SystemEngine::unitText("/usr/bin/pipewire", "/home/a/.local/state/soundstage/engine.conf");
        QVERIFY(unit.contains("ExecStart=\"/usr/bin/pipewire\" -c \"/home/a/.local/state/soundstage/engine.conf\""));
        QVERIFY(unit.contains("WantedBy=pipewire.service"));
        QVERIFY(unit.contains("PartOf=pipewire.service"));
    }

    void engineSaysWhatIsMissing() {
        QTemporaryDir dir;
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", dir.filePath("empty").toUtf8());
        SystemEngine engine(dir.filePath("state"), dir.filePath("units"));
        QSignalSpy idle(&engine, &Engine::idle);
        const QVariantMap s = dsp::applyScene(dsp::defaults(), "studio");
        engine.start(s);
        QVERIFY(idle.wait(10000));
        qputenv("PATH", path);
        QCOMPARE(engine.error(), QString("missing-pipewire"));
        QVERIFY(!engine.running());
        // The room was made before anything else could fail.
        QVERIFY(QFileInfo(engine.impulsePath(s)).size() > 44);
    }

    // The app's state.

    void changesReachTheRunningEngine() {
        QTemporaryDir dir;
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        backend.set("reverbLevel", 60);
        QVERIFY(engine.controls.isEmpty()); // off: nothing to tell
        backend.setEnabled(true);
        QCOMPARE(engine.starts.size(), 1);
        backend.set("reverbLevel", 20);
        QCOMPARE(engine.controls.size(), 1);
        QCOMPARE(backend.settings().value("scene").toString(), QString("custom"));
        backend.setBypass(true);
        QCOMPARE(engine.control("mixL:Gain 3"), 0.0);
        backend.setEnabled(false);
        QCOMPARE(engine.stops, 1);
        QVERIFY(!backend.bypass());
    }

    void aNewRoomRestartsOnceTheGestureEnds() {
        QTemporaryDir dir;
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        backend.setEnabled(true);
        backend.set("decay", 1.2);
        backend.set("decay", 1.4);
        QCOMPARE(engine.starts.size(), 1);
        backend.commit();
        QCOMPARE(engine.starts.size(), 2);
        QCOMPARE(engine.starts.last().value("decay").toDouble(), 1.4);
        // A live setting never restarts it.
        backend.change("preDelay", 80);
        QCOMPARE(engine.starts.size(), 2);
        backend.applyScene("cathedral");
        QCOMPARE(engine.starts.size(), 3);
    }

    void undoAndRedoWholeGestures() {
        QTemporaryDir dir;
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        const double before = backend.settings().value("reverbLevel").toDouble();
        backend.set("reverbLevel", 70);
        backend.set("reverbLevel", 80);
        backend.commit();
        backend.applyScene("plate");
        QVERIFY(backend.canUndo());
        backend.undo();
        QCOMPARE(backend.settings().value("reverbLevel").toDouble(), 80.0);
        backend.undo();
        QCOMPARE(backend.settings().value("reverbLevel").toDouble(), before);
        QVERIFY(!backend.canUndo());
        backend.redo();
        QCOMPARE(backend.settings().value("reverbLevel").toDouble(), 80.0);
        backend.redo();
        QCOMPARE(backend.settings().value("scene").toString(), QString("plate"));
        QVERIFY(!backend.canRedo());
        // Turning the effects on is not a step to undo.
        backend.setEnabled(true);
        backend.undo();
        QVERIFY(backend.enabled());
    }

    void settingsAndPresetsSurviveARestart() {
        QTemporaryDir dir;
        {
            FakeEngine engine;
            Backend backend(&engine, dir.path());
            backend.applyScene("club");
            backend.setBand(2, 4.5);
            backend.commit();
            backend.savePreset("  Night drive ");
            backend.applyScene("studio");
        }
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        QCOMPARE(backend.settings().value("scene").toString(), QString("studio"));
        QCOMPARE(backend.presets(), QStringList{"Night drive"});
        backend.loadPreset("Night drive");
        QCOMPARE(backend.settings().value("room").toString(), QString("club"));
        QCOMPARE(dsp::eqGains(backend.settings())[2], 4.5);
        QCOMPARE(backend.settings().value("eqPreset").toString(), QString("custom"));
        QCOMPARE(backend.settings().value("scene").toString(), QString("preset:Night drive"));
        backend.deletePreset("Night drive");
        QVERIFY(backend.presets().isEmpty());
        QCOMPARE(backend.settings().value("scene").toString(), QString("custom"));
    }

    void followsChangesFromTheCommandLine() {
        QTemporaryDir dir;
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        backend.applyScene("hall");
        backend.flush();
        QSignalSpy changed(&backend, &Backend::settingsChanged);
        // Another process writes the file, as `soundstage scene arena` does.
        {
            FakeEngine other;
            Backend command(&other, dir.path());
            command.applyScene("arena");
        }
        QTRY_COMPARE(backend.settings().value("scene").toString(), QString("arena"));
        QVERIFY(engine.refreshes > 0);
    }

    void eqCurveFollowsTheBands() {
        QTemporaryDir dir;
        FakeEngine engine;
        Backend backend(&engine, dir.path());
        backend.applyEqPreset("bass");
        const QVariantList curve = backend.eqCurve();
        QCOMPARE(curve.size(), backend.curveFrequencies().size());
        QVERIFY(curve.first().toDouble() > 3);
        QVERIFY(qAbs(curve.last().toDouble()) < 0.5);
        backend.toggle("eqOn");
        QCOMPARE(backend.eqCurve().first().toDouble(), 0.0);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeReadsTheShellStyle() {
        // The shell's parser takes quoted strings, numbers, width lists and
        // bare words, with comments after them, each under its section.
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/shell.toml", "# a theme's own shell styling\n"
                                                        "[controls]\n"
                                                        "selected-color = \"accent\" # lit\n"
                                                        "selected-fill-alpha = 0.5\n"
                                                        "normal-border-width = 0 2\n"
                                                        "hover-cursor-color = foreground\n"
                                                        "[font]\n"
                                                        "base-size = 14\n"
                                                        "orphan\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.shell().value("controls.selected-color").toString(), QString("accent"));
        QCOMPARE(theme.shell().value("controls.selected-fill-alpha").toString(), QString("0.5"));
        QCOMPARE(theme.shell().value("controls.normal-border-width").toString(), QString("0 2"));
        QCOMPARE(theme.shell().value("controls.hover-cursor-color").toString(), QString("foreground"));
        QCOMPARE(theme.shell().value("font.base-size").toString(), QString("14"));
        QCOMPARE(theme.fontFamily(), QString("monospace"));

        // The user's own file, made by `omarchy display text size`, wins and
        // is followed live.
        QSignalSpy changed(&theme, &Theme::changed);
        QVERIFY(write(dir.path() + "/user-shell.toml", "[font]\nbase-size = 20\n"));
        QTRY_COMPARE(theme.shell().value("font.base-size").toString(), QString("20"));
        QVERIFY(changed.count() >= 1);
        QCOMPARE(theme.shell().value("controls.selected-color").toString(), QString("accent"));
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme and settings, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        // A theme with its own shell styling: the window's controls take it.
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#3366ff\"\n"));
        QVERIFY(write(dir.path() + "/theme/shell.toml", "[controls]\nselected-color = \"accent\"\n"
                                                        "selected-fill-alpha = 0.5\n[font]\nbase-size = 18\n"));
        Theme theme(dir.path());
        FakeEngine engine;
        Backend backend(&engine, dir.filePath("config"));

        QQmlApplicationEngine qml;
        QStringList warnings;
        connect(&qml, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        qml.rootContext()->setContextProperty("translator", &translator);
        qml.rootContext()->setContextProperty("theme", &theme);
        qml.rootContext()->setContextProperty("backend", &backend);
        qml.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!qml.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(qml.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();

        auto style = [&](const QString &expression) {
            QQmlExpression read(qmlContext(window), window, expression);
            return read.evaluate();
        };
        const QColor selected = style("Oma.selectedFill").value<QColor>();
        QCOMPARE(selected.rgb(), QColor("#3366ff").rgb());
        QVERIFY(qAbs(selected.alphaF() - 0.5) < 0.01);
        QCOMPARE(style("Oma.body").toInt(), 20);
        QCOMPARE(style("Oma.fontFamily").toString(), QString("monospace"));
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *status = item(window->contentItem(), "status");
        QVERIFY(status);
        QCOMPARE(status->property("text").toString(), QString("Off. Everything plays untouched."));
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.enabled());
        QCOMPARE(engine.starts.size(), 1);
        QTRY_COMPARE(status->property("text").toString(), QString("On, playing through Test Speakers."));

        // 4 is the fourth scene; ] adds reverb.
        QTest::keyClick(window, '4');
        QCOMPARE(backend.settings().value("scene").toString(), backend.scenes().at(3));
        const double level = backend.settings().value("reverbLevel").toDouble();
        QTest::keyClick(window, ']');
        QCOMPARE(backend.settings().value("reverbLevel").toDouble(), level + 5);
        auto *amount = item(window->contentItem(), "reverbLevelValue");
        QVERIFY(amount);
        QCOMPARE(amount->property("text").toString(), QString("%1%").arg(level + 5));
        QTest::keyClick(window, 'Z', Qt::ControlModifier);
        QCOMPARE(backend.settings().value("reverbLevel").toDouble(), level);

        QTest::keyClick(window, 'E');
        QVERIFY(backend.settings().value("echoOn").toBool());
        QTest::keyClick(window, 'B');
        QVERIFY(backend.bypass());
        QTRY_COMPARE(status->property("text").toString(), QString("Comparing: you are hearing the original sound."));
        QTest::keyClick(window, 'B');

        // Save a preset by name: typing it must not set off the shortcuts.
        auto *dialog = window->findChild<QObject *>("presetDialog");
        QVERIFY(dialog);
        QTest::keyClick(window, 'S', Qt::ControlModifier);
        QTRY_VERIFY(dialog->property("opened").toBool());
        for (const char c : QByteArray("Big echo"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(backend.presets(), QStringList{"Big echo"});
        QVERIFY(!backend.bypass());

        // The EQ curve has its points and the bands their sliders.
        QVERIFY(item(window->contentItem(), "curve"));
        QVERIFY(item(window->contentItem(), "band9"));

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(SoundstageTests)
#include "soundstage_tests.moc"
