#pragma once

#include <QList>
#include <QObject>
#include <QPair>
#include <QProcess>
#include <QString>
#include <QVariantMap>

#include <functional>
#include <memory>

class QEventLoopLocker;

// What runs the effects: an abstract engine, so the tests can stand in a
// fake one, and the real one, a PipeWire filter graph run as a systemd user
// service that keeps playing after the window is closed and starts again with
// PipeWire at the next login.
class Engine : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // Writes everything the graph needs for these settings and (re)starts it.
    virtual void start(const QVariantMap &settings) = 0;
    // Stops it and keeps it from starting at login.
    virtual void stop() = 0;
    // Changes the running graph's controls in place, with no gap in the sound.
    virtual void setControls(const QList<QPair<QString, double>> &controls) = 0;
    // Keeps the config on disk in step with live changes, for the next start.
    virtual void saveConfig(const QVariantMap &settings) = 0;
    // Asks again whether the service is running and what the output is.
    virtual void refresh() = 0;

    virtual bool running() const = 0;
    // True while a start, stop or refresh is still under way.
    virtual bool busy() const = 0;
    // Empty, or a short code the window turns into a sentence: missing-pipewire,
    // missing-systemd, failed, write-failed.
    virtual QString error() const = 0;
    // The device the sound ends up on: the default output's description.
    virtual QString output() const = 0;
    // Whether the chorus, flanger and vibrato plugin is installed.
    virtual bool modulationAvailable() const { return true; }

signals:
    void changed();
    // Every start, stop and refresh asked for so far has finished.
    void idle();
};

class SystemEngine : public Engine {
    Q_OBJECT

public:
    // Files go in stateDirectory (the config and impulse responses) and the
    // unit in unitDirectory; both default to the user's own.
    explicit SystemEngine(const QString &stateDirectory = QString(), const QString &unitDirectory = QString(),
                          QObject *parent = nullptr);
    ~SystemEngine() override;

    void start(const QVariantMap &settings) override;
    void stop() override;
    void setControls(const QList<QPair<QString, double>> &controls) override;
    void saveConfig(const QVariantMap &settings) override;
    void refresh() override;

    bool running() const override { return m_running; }
    bool busy() const override { return m_pending > 0; }
    QString error() const override { return m_error; }
    QString output() const override { return m_output; }
    bool modulationAvailable() const override { return !modulationPlugin().isEmpty(); }

    // The modulation plugin: beside the app when it runs from its build
    // folder, else where it is installed beside it. Empty when there is none.
    QString modulationPlugin() const;
    // The tests point it at a file of their own, or at none.
    void setModulationPlugin(const QString &path) { m_plugin = path; m_pluginSet = true; }

    // Follows the default output from PipeWire's metadata as it changes.
    void watchOutput();
    // Asks once which device is the default output.
    void readOutput();

    QString configPath() const;
    QString impulsePath(const QVariantMap &settings) const;
    QString unitPath() const;
    static QString unitText(const QString &pipewire, const QString &config);
    static constexpr const char *kUnit = "soundstage-engine.service";

private:
    void run(const QString &program, const QStringList &arguments, std::function<void(int, const QByteArray &)> done);
    bool writeFile(const QString &path, const QByteArray &contents);
    void begin();
    void end();
    void setError(const QString &error);
    void sendControls();
    void startChain(const QVariantMap &settings);

    QString m_stateDirectory;
    QString m_unitDirectory;
    bool m_running = false;
    QString m_error;
    QString m_output;
    QString m_impulse;
    QString m_plugin;
    bool m_pluginSet = false;
    // Whether the graph the service runs has the modulation node; one from an
    // older Soundstage doesn't, and takes no modulation controls.
    bool m_graphModulation = false;
    int m_pending = 0;
    std::unique_ptr<QEventLoopLocker> m_locker;

    // A start asked for while one is under way waits, and only the latest runs.
    bool m_starting = false;
    bool m_startQueued = false;
    QVariantMap m_queuedSettings;

    // Controls are sent one pw-cli at a time; while one is out, the latest
    // values wait and go next.
    QProcess *m_controlProcess = nullptr;
    QString m_queuedProps;

    QProcess *m_metadata = nullptr;
    QByteArray m_metadataBuffer;
};
