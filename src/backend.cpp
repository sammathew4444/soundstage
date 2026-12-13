#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "dsp.h"
#include "engine.h"

namespace {

constexpr int kCurvePoints = 96;
constexpr int kHistory = 100;

// Settings a scene decides; touching one by hand makes the sound "custom".
const QStringList kSceneKeys = {"room",       "size",       "decay",        "damping",      "reverbLevel",
                                "dryLevel",   "preDelay",   "reverbTone",   "reverbLowCut", "reverbWidth",
                                "echoTime",   "echoFeedback", "echoLevel", "width",        "reverbOn",
                                "echoOn"};
const QStringList kSwitches = {"reverbOn", "echoOn", "eqOn", "modOn", "modListen", "autoHeadroom"};

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeAtomically(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}

} // namespace

Backend::Backend(Engine *engine, const QString &configDirectory, QObject *parent)
    : QObject(parent), m_engine(engine), m_directory(configDirectory) {
    if (m_directory.isEmpty()) {
        const QString config = qEnvironmentVariable("XDG_CONFIG_HOME");
        m_directory = (config.isEmpty() ? QDir::homePath() + "/.config" : config) + "/soundstage";
    }
    load();
    loadPresets();
    m_committed = m_settings;

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(250);
    connect(&m_saveTimer, &QTimer::timeout, this, &Backend::save);
    connect(m_engine, &Engine::changed, this, &Backend::engineChanged);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &Backend::watch);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Backend::watch);
    watch();
}

Backend::~Backend() { flush(); }

QString Backend::settingsPath() const { return m_directory + "/settings.json"; }
QString Backend::presetsPath() const { return m_directory + "/presets.json"; }

bool Backend::running() const { return m_engine->running(); }
bool Backend::busy() const { return m_engine->busy(); }
QString Backend::error() const { return m_engine->error(); }
QString Backend::output() const { return m_engine->output(); }
bool Backend::modulationAvailable() const { return m_engine->modulationAvailable(); }
QStringList Backend::modulationModes() const { return dsp::modulationModes(); }

QVariantList Backend::eqCurve() const {
    const QVector<double> gains = dsp::eqGains(m_settings);
    const bool on = m_settings.value("eqOn").toBool();
    QVariantList curve;
    for (double f : dsp::curveFrequencies(kCurvePoints))
        curve << (on ? dsp::eqResponseDb(gains, f) : 0.0);
    return curve;
}

double Backend::reverbSeconds() const { return dsp::reverbSeconds(m_settings); }
double Backend::headroom() const { return dsp::headroomDb(m_settings); }

QStringList Backend::scenes() const {
    QStringList list;
    for (const auto &s : dsp::scenes())
        list << s.id;
    return list;
}

QStringList Backend::rooms() const {
    QStringList list;
    for (const auto &r : dsp::rooms())
        list << r.id;
    return list;
}

QStringList Backend::eqPresets() const {
    QStringList list;
    for (const auto &p : dsp::eqPresets())
        list << p.id;
    return list;
}

QVariantList Backend::bandFrequencies() const {
    QVariantList list;
    for (double f : dsp::kBandFrequencies)
        list << f;
    return list;
}

QVariantList Backend::curveFrequencies() const {
    QVariantList list;
    for (double f : dsp::curveFrequencies(kCurvePoints))
        list << f;
    return list;
}

QVariantMap Backend::sound(const QVariantMap &settings) {
    QVariantMap copy = settings;
    copy.remove("enabled");
    return copy;
}

void Backend::set(const QString &key, const QVariant &value) {
    QVariantMap next = m_settings;
    if (key == "room") {
        const dsp::Room *room = dsp::room(value.toString());
        if (!room)
            return;
        next["room"] = value.toString();
        // Each room is designed with its own damping; start from that.
        if (next["room"] != m_settings["room"])
            next["damping"] = room->damping;
    } else if (dsp::param(key)) {
        next[key] = value.toDouble();
    } else if (kSwitches.contains(key)) {
        next[key] = value.toBool();
    } else if (key == "modMode" && dsp::modulationModes().contains(value.toString())) {
        next[key] = value.toString();
    } else {
        return;
    }
    if (kSceneKeys.contains(key) && dsp::normalized(next) != m_settings)
        next["scene"] = "custom";
    replace(next, false);
}

void Backend::setBand(int band, double gain) {
    if (band < 0 || band >= dsp::kBands)
        return;
    QVariantMap next = m_settings;
    QVariantList eq = next["eq"].toList();
    eq[band] = gain;
    next["eq"] = eq;
    next["eqPreset"] = "custom";
    if (dsp::normalized(next) != dsp::normalized(m_settings))
        replace(next, false);
}

void Backend::change(const QString &key, const QVariant &value) {
    set(key, value);
    commit();
}

void Backend::toggle(const QString &key) { change(key, !m_settings.value(key).toBool()); }

void Backend::nudge(const QString &key, double step) {
    change(key, m_settings.value(key).toDouble() + step);
}

void Backend::commit() {
    if (m_roomPending) {
        m_roomPending = false;
        if (enabled())
            m_engine->start(m_settings);
    }
    if (sound(m_settings) == sound(m_committed))
        return;
    m_undo << m_committed;
    while (m_undo.size() > kHistory)
        m_undo.removeFirst();
    m_redo.clear();
    m_committed = m_settings;
    emit historyChanged();
}

void Backend::replace(const QVariantMap &given, bool commitNow) {
    const QVariantMap next = dsp::normalized(given);
    if (next != m_settings) {
        const QVariantMap previous = m_settings;
        m_settings = next;
        emit settingsChanged();
        reachEngine(previous);
        scheduleSave();
    }
    if (commitNow)
        commit();
}

void Backend::reachEngine(const QVariantMap &previous) {
    if (dsp::impulseKey(previous) != dsp::impulseKey(m_settings))
        m_roomPending = true;
    if (enabled())
        m_engine->setControls(dsp::controls(m_settings, m_bypass));
}

void Backend::setEnabled(bool on) {
    if (on == enabled())
        return;
    m_settings["enabled"] = on;
    m_committed["enabled"] = on;
    m_roomPending = false;
    if (m_bypass) {
        m_bypass = false;
        emit bypassChanged();
    }
    emit settingsChanged();
    save();
    if (on)
        m_engine->start(m_settings);
    else
        m_engine->stop();
}

void Backend::setBypass(bool on) {
    if (on == m_bypass)
        return;
    m_bypass = on;
    emit bypassChanged();
    if (enabled())
        m_engine->setControls(dsp::controls(m_settings, m_bypass));
}

void Backend::applyScene(const QString &id) {
    if (dsp::scene(id))
        replace(dsp::applyScene(m_settings, id), true);
}

void Backend::applyEqPreset(const QString &id) {
    if (dsp::eqPreset(id))
        replace(dsp::applyEqPreset(m_settings, id), true);
}

void Backend::savePreset(const QString &given) {
    const QString name = given.trimmed();
    if (name.isEmpty())
        return;
    m_settings["scene"] = "preset:" + name;
    m_committed["scene"] = m_settings["scene"];
    QVariantMap stored = sound(m_settings);
    m_presets[name] = stored;
    writePresets();
    emit presetsChanged();
    emit settingsChanged();
    scheduleSave();
}

void Backend::loadPreset(const QString &name) {
    if (!m_presets.contains(name))
        return;
    QVariantMap next = m_presets.value(name).toMap();
    next["enabled"] = enabled();
    next["scene"] = "preset:" + name;
    replace(next, true);
}

void Backend::deletePreset(const QString &name) {
    if (!m_presets.remove(name))
        return;
    writePresets();
    emit presetsChanged();
    if (m_settings.value("scene") == QVariant("preset:" + name)) {
        m_settings["scene"] = "custom";
        m_committed["scene"] = "custom";
        emit settingsChanged();
        scheduleSave();
    }
}

void Backend::undo() {
    if (m_undo.isEmpty())
        return;
    commit();
    m_redo << m_committed;
    QVariantMap target = m_undo.takeLast();
    target["enabled"] = enabled();
    m_committed = target;
    replace(target, false);
    commit();
    emit historyChanged();
}

void Backend::redo() {
    if (m_redo.isEmpty())
        return;
    commit();
    m_undo << m_committed;
    QVariantMap target = m_redo.takeLast();
    target["enabled"] = enabled();
    m_committed = target;
    replace(target, false);
    commit();
    emit historyChanged();
}

void Backend::refresh() { m_engine->refresh(); }

void Backend::load() {
    m_lastWritten = readAll(settingsPath());
    const QJsonObject json = QJsonDocument::fromJson(m_lastWritten).object();
    m_settings = dsp::normalized(json.toVariantMap());
    if (json.isEmpty())
        m_settings = dsp::applyScene(m_settings, "hall");
}

void Backend::loadPresets() {
    m_presets.clear();
    const QJsonObject json = QJsonDocument::fromJson(readAll(presetsPath())).object();
    for (auto it = json.begin(); it != json.end(); ++it)
        if (it.value().isObject() && !it.key().trimmed().isEmpty())
            m_presets[it.key()] = sound(dsp::normalized(it.value().toObject().toVariantMap()));
}

void Backend::writePresets() {
    writeAtomically(presetsPath(), QJsonDocument(QJsonObject::fromVariantMap(m_presets)).toJson());
}

void Backend::scheduleSave() { m_saveTimer.start(); }

void Backend::flush() {
    if (m_saveTimer.isActive()) {
        m_saveTimer.stop();
        save();
    }
}

void Backend::save() {
    m_saveTimer.stop();
    const QByteArray bytes = QJsonDocument(QJsonObject::fromVariantMap(m_settings)).toJson();
    if (bytes != m_lastWritten && writeAtomically(settingsPath(), bytes))
        m_lastWritten = bytes;
    if (enabled())
        m_engine->saveConfig(m_settings);
}

void Backend::watch() {
    // A save replaces the file, which ends the watch on it; watch again, and
    // watch the folder until there is a file to watch.
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    QDir().mkpath(m_directory);
    if (QFileInfo::exists(settingsPath()))
        m_watcher.addPath(settingsPath());
    m_watcher.addPath(m_directory);

    // The command line changed the settings: take them as they are. It has
    // already started or stopped the engine itself.
    const QByteArray bytes = readAll(settingsPath());
    if (bytes.isEmpty() || bytes == m_lastWritten)
        return;
    const QJsonDocument document = QJsonDocument::fromJson(bytes);
    if (!document.isObject())
        return;
    m_lastWritten = bytes;
    const QVariantMap next = dsp::normalized(document.object().toVariantMap());
    if (next != m_settings) {
        m_settings = next;
        m_committed = next;
        m_roomPending = false;
        emit settingsChanged();
        m_engine->refresh();
    }
    loadPresets();
    emit presetsChanged();
}
