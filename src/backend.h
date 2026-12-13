#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Engine;

// The app's state: the settings the window shows and edits, the history for
// undo, the user's own presets, and what the engine is doing. Every change
// reaches the running sound at once; the settings are saved a moment later,
// and a running GUI follows changes the command line makes.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList eqCurve READ eqCurve NOTIFY settingsChanged)
    Q_PROPERTY(double reverbSeconds READ reverbSeconds NOTIFY settingsChanged)
    Q_PROPERTY(double headroom READ headroom NOTIFY settingsChanged)
    Q_PROPERTY(bool bypass READ bypass NOTIFY bypassChanged)
    Q_PROPERTY(bool running READ running NOTIFY engineChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY engineChanged)
    Q_PROPERTY(QString error READ error NOTIFY engineChanged)
    Q_PROPERTY(QString output READ output NOTIFY engineChanged)
    Q_PROPERTY(bool modulationAvailable READ modulationAvailable NOTIFY engineChanged)
    Q_PROPERTY(QStringList modulationModes READ modulationModes CONSTANT)
    Q_PROPERTY(QStringList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QStringList scenes READ scenes CONSTANT)
    Q_PROPERTY(QStringList rooms READ rooms CONSTANT)
    Q_PROPERTY(QStringList eqPresets READ eqPresets CONSTANT)
    Q_PROPERTY(QVariantList bandFrequencies READ bandFrequencies CONSTANT)
    Q_PROPERTY(QVariantList curveFrequencies READ curveFrequencies CONSTANT)

public:
    // Settings and presets live in configDirectory, ~/.config/soundstage by default.
    explicit Backend(Engine *engine, const QString &configDirectory = QString(), QObject *parent = nullptr);
    ~Backend() override;

    QVariantMap settings() const { return m_settings; }
    bool enabled() const { return m_settings.value("enabled").toBool(); }
    QVariantList eqCurve() const;
    double reverbSeconds() const;
    double headroom() const;
    bool bypass() const { return m_bypass; }
    bool running() const;
    bool busy() const;
    QString error() const;
    QString output() const;
    bool modulationAvailable() const;
    QStringList modulationModes() const;
    QStringList presets() const { return m_presets.keys(); }
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    QStringList scenes() const;
    QStringList rooms() const;
    QStringList eqPresets() const;
    QVariantList bandFrequencies() const;
    QVariantList curveFrequencies() const;

    // A slider moving: the sound follows at once. commit() ends the gesture,
    // making it one step of undo, and rebuilds the room if it changed.
    Q_INVOKABLE void set(const QString &key, const QVariant &value);
    Q_INVOKABLE void setBand(int band, double gain);
    Q_INVOKABLE void commit();
    // One whole change: set, then commit.
    Q_INVOKABLE void change(const QString &key, const QVariant &value);
    Q_INVOKABLE void toggle(const QString &key);
    // Moves a level by a step, as the keyboard does.
    Q_INVOKABLE void nudge(const QString &key, double step);

    Q_INVOKABLE void setEnabled(bool on);
    Q_INVOKABLE void togglePower() { setEnabled(!enabled()); }
    Q_INVOKABLE void setBypass(bool on);
    Q_INVOKABLE void applyScene(const QString &id);
    Q_INVOKABLE void applyEqPreset(const QString &id);

    // Saves the current sound under a name; an existing name is replaced.
    Q_INVOKABLE void savePreset(const QString &name);
    Q_INVOKABLE void loadPreset(const QString &name);
    Q_INVOKABLE void deletePreset(const QString &name);

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void refresh();

    // Writes the settings now rather than a moment later, as the command
    // line does before it exits.
    void flush();
    QString settingsPath() const;
    QString presetsPath() const;

signals:
    void settingsChanged();
    void bypassChanged();
    void engineChanged();
    void presetsChanged();
    void historyChanged();

private:
    // Puts the sound in step with new settings: live controls when only those
    // changed, a restart when the room did.
    void replace(const QVariantMap &next, bool commitNow);
    void reachEngine(const QVariantMap &previous);
    void load();
    void loadPresets();
    void writePresets();
    void scheduleSave();
    void save();
    void watch();
    static QVariantMap sound(const QVariantMap &settings);

    Engine *m_engine;
    QString m_directory;
    QVariantMap m_settings;
    // What the last commit left, which the next one compares with.
    QVariantMap m_committed;
    QList<QVariantMap> m_undo;
    QList<QVariantMap> m_redo;
    QMap<QString, QVariant> m_presets;
    bool m_bypass = false;
    // The room changed and the engine hasn't been restarted with it yet.
    bool m_roomPending = false;
    QTimer m_saveTimer;
    QByteArray m_lastWritten;
    QFileSystemWatcher m_watcher;
};
