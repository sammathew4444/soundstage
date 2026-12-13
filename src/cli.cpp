#include "cli.h"

#include <QCoreApplication>
#include <QEventLoopLocker>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include <cstdio>

#include "backend.h"
#include "dsp.h"
#include "engine.h"

namespace cli {

namespace {

const char *kUsage = R"(Usage: soundstage [command]

Room effects and an equalizer for everything this computer plays.

  open                  Open the window (the same as no command)
  on | off | toggle     Start or stop the effects
  status [--json]       Show whether they run, the scene and the output
  scenes [--json]       List the scenes
  scene <id>            Switch to a scene, such as hall or arena
  presets [--json]      List the presets you saved
  preset <name>         Switch to a saved preset
  eq <preset>           Set the equalizer: flat, bass, treble, vocal, loudness,
                        rock, electronic, acoustic, night or podcast
  mod <mode>            Modulation: chorus, flanger, vibrato or choir, or off
  set <setting> <value> Change one setting, such as reverbLevel 40
  settings [--json]     Show every setting and its range
  config                Print the PipeWire graph the engine runs
  --help, --version
)";

void out(const QString &text) {
    std::fputs(qPrintable(text + '\n'), stdout);
}

int fail(const QString &message) {
    std::fputs(qPrintable("soundstage: " + message + '\n'), stderr);
    return 1;
}

// Waits for every command the engine started (systemctl, pw-cli, wpctl) to
// answer: the app quits once nothing holds it open.
void settle() {
    auto *locker = new QEventLoopLocker;
    QTimer::singleShot(0, [locker] { delete locker; });
    QCoreApplication::exec();
}

QString errorText(const QString &code) {
    if (code == "missing-pipewire")
        return "PipeWire is not installed";
    if (code == "missing-systemd")
        return "systemctl is not available";
    if (code == "write-failed")
        return "could not write the engine's files";
    if (code == "failed")
        return "the engine stopped; see journalctl --user -u soundstage-engine";
    return code;
}

} // namespace

bool isCommand(int argc, char **argv) { return argc > 1 && qstrcmp(argv[1], "open") != 0; }

int run(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("soundstage");
    app.setApplicationVersion("0.1.0");
    QStringList args = app.arguments().mid(1);
    const bool json = args.removeAll("--json") > 0;
    const QString command = args.value(0);

    if (command == "--help" || command == "-h" || command == "help") {
        std::fputs(kUsage, stdout);
        return 0;
    }
    if (command == "--version" || command == "-v") {
        out(app.applicationVersion());
        return 0;
    }

    SystemEngine engine;
    Backend backend(&engine);
    auto finish = [&]() {
        backend.flush();
        settle();
        if (!engine.error().isEmpty())
            return fail(errorText(engine.error()));
        return 0;
    };

    if (command == "on" || command == "off" || command == "toggle") {
        const bool on = command == "toggle" ? !backend.enabled() : command == "on";
        if (on && backend.enabled()) {
            // Already on: start it again in case it stopped.
            engine.start(backend.settings());
        }
        backend.setEnabled(on);
        return finish();
    }

    if (command == "status") {
        engine.refresh();
        engine.readOutput();
        settle();
        const QVariantMap s = backend.settings();
        if (json) {
            QJsonObject o{{"enabled", backend.enabled()},
                          {"running", engine.running()},
                          {"scene", s.value("scene").toString()},
                          {"room", s.value("room").toString()},
                          {"output", engine.output()},
                          {"error", engine.error()}};
            out(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
        } else {
            out(QStringLiteral("Effects: %1%2").arg(backend.enabled() ? "on" : "off",
                                                     backend.enabled() && !engine.running() ? " (not running)" : ""));
            out("Scene: " + s.value("scene").toString());
            out("Output: " + (engine.output().isEmpty() ? QStringLiteral("unknown") : engine.output()));
            if (!engine.error().isEmpty())
                out("Error: " + errorText(engine.error()));
        }
        return engine.error().isEmpty() ? 0 : 1;
    }

    auto list = [&](const QStringList &items) {
        if (json)
            out(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(items)).toJson(QJsonDocument::Compact)));
        else
            for (const QString &item : items)
                out(item);
        return 0;
    };
    if (command == "scenes")
        return list(backend.scenes());
    if (command == "presets")
        return list(backend.presets());

    if (command == "scene" || command == "preset" || command == "eq") {
        const QString id = args.mid(1).join(' ');
        if (command == "scene" && !dsp::scene(id))
            return fail("no scene called \"" + id + "\"; see soundstage scenes");
        if (command == "preset" && !backend.presets().contains(id))
            return fail("no preset called \"" + id + "\"; see soundstage presets");
        if (command == "eq" && !dsp::eqPreset(id))
            return fail("no equalizer preset called \"" + id + "\"");
        // Live changes reach the engine only once it is known to be running.
        engine.refresh();
        settle();
        if (command == "scene")
            backend.applyScene(id);
        else if (command == "preset")
            backend.loadPreset(id);
        else
            backend.applyEqPreset(id);
        return finish();
    }

    if (command == "mod") {
        const QString mode = args.value(1);
        if (mode != "off" && !dsp::modulationModes().contains(mode))
            return fail("mod takes " + dsp::modulationModes().join(", ") + " or off");
        if (mode != "off" && !engine.modulationAvailable())
            return fail("the modulation plugin is not installed");
        engine.refresh();
        settle();
        if (mode != "off")
            backend.set("modMode", mode);
        backend.change("modOn", mode != "off");
        return finish();
    }

    if (command == "set") {
        if (args.size() != 3)
            return fail("set needs a setting and a value, such as: set reverbLevel 40");
        const QString key = args[1];
        const QString value = args[2];
        bool number = false;
        const double n = value.toDouble(&number);
        engine.refresh();
        settle();
        if (key == "room") {
            if (!dsp::room(value))
                return fail("no room called \"" + value + "\"");
            backend.change(key, value);
        } else if (key.startsWith("eq") && key.mid(2).toInt() >= 1 && key.mid(2).toInt() <= dsp::kBands) {
            if (!number)
                return fail(key + " takes a number of dB");
            backend.setBand(key.mid(2).toInt() - 1, n);
            backend.commit();
        } else if (dsp::param(key)) {
            if (!number)
                return fail(key + " takes a number");
            backend.change(key, n);
        } else if (key == "modMode") {
            if (!dsp::modulationModes().contains(value))
                return fail("modMode takes " + dsp::modulationModes().join(", "));
            backend.change(key, value);
        } else if (QStringList{"reverbOn", "echoOn", "eqOn", "modOn", "modListen", "autoHeadroom"}.contains(key)) {
            if (value != "true" && value != "false")
                return fail(key + " takes true or false");
            backend.change(key, value == "true");
        } else {
            return fail("no setting called \"" + key + "\"; see soundstage settings");
        }
        return finish();
    }

    if (command == "settings") {
        const QVariantMap s = backend.settings();
        QJsonObject o;
        for (const dsp::Param &p : dsp::params())
            o[p.key] = QJsonObject{{"value", s.value(p.key).toDouble()}, {"min", p.min}, {"max", p.max}};
        for (const char *key : {"reverbOn", "echoOn", "eqOn", "modOn", "modListen", "autoHeadroom", "enabled"})
            o[key] = s.value(key).toBool();
        o["room"] = s.value("room").toString();
        o["modMode"] = s.value("modMode").toString();
        o["modModes"] = QJsonArray::fromStringList(dsp::modulationModes());
        o["rooms"] = QJsonArray::fromStringList(backend.rooms());
        QJsonArray eq;
        for (double g : dsp::eqGains(s))
            eq << g;
        o["eq"] = eq;
        if (json) {
            out(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
        } else {
            for (const dsp::Param &p : dsp::params())
                out(QStringLiteral("%1 = %2  (%3 to %4)").arg(p.key).arg(s.value(p.key).toDouble()).arg(p.min).arg(p.max));
            for (const char *key : {"reverbOn", "echoOn", "eqOn", "modOn", "modListen", "autoHeadroom"})
                out(QStringLiteral("%1 = %2").arg(key, s.value(key).toBool() ? "true" : "false"));
            out("room = " + s.value("room").toString() + "  (" + backend.rooms().join(", ") + ")");
            out("modMode = " + s.value("modMode").toString() + "  (" + dsp::modulationModes().join(", ") + ")");
            QStringList bands;
            for (int i = 0; i < dsp::kBands; ++i)
                bands << QStringLiteral("eq%1 = %2").arg(i + 1).arg(dsp::eqGains(s)[i]);
            out(bands.join("  ") + "  (-12 to 12 dB)");
        }
        return 0;
    }

    if (command == "config") {
        std::fputs(qPrintable(dsp::engineConfig(backend.settings(), engine.impulsePath(backend.settings()), engine.modulationPlugin())), stdout);
        return 0;
    }

    std::fputs(kUsage, stderr);
    return fail("unknown command \"" + command + "\"");
}

} // namespace cli
