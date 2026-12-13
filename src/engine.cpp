#include "engine.h"

#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include "dsp.h"

namespace {

QString userDirectory(const char *variable, const QString &fallback) {
    const QString value = qEnvironmentVariable(variable);
    return value.isEmpty() ? QDir::homePath() + '/' + fallback : value;
}

} // namespace

SystemEngine::SystemEngine(const QString &stateDirectory, const QString &unitDirectory, QObject *parent)
    : Engine(parent),
      m_stateDirectory(stateDirectory.isEmpty() ? userDirectory("XDG_STATE_HOME", ".local/state") + "/soundstage"
                                                : stateDirectory),
      m_unitDirectory(unitDirectory.isEmpty() ? userDirectory("XDG_CONFIG_HOME", ".config") + "/systemd/user"
                                              : unitDirectory) {}

SystemEngine::~SystemEngine() {
    if (m_metadata) {
        m_metadata->disconnect(this);
        m_metadata->kill();
        m_metadata->waitForFinished(500);
    }
}

QString SystemEngine::configPath() const { return m_stateDirectory + "/engine.conf"; }

QString SystemEngine::impulsePath(const QVariantMap &settings) const {
    return m_stateDirectory + "/impulse-" + dsp::impulseKey(settings) + ".wav";
}

QString SystemEngine::unitPath() const { return m_unitDirectory + '/' + kUnit; }

QString SystemEngine::unitText(const QString &pipewire, const QString &config) {
    // PartOf and WantedBy tie the engine to PipeWire: it starts with it at
    // login, and stops and restarts along with it.
    return QStringLiteral("# Written by Soundstage.\n"
                          "[Unit]\n"
                          "Description=Soundstage audio effects\n"
                          "After=pipewire.service wireplumber.service\n"
                          "PartOf=pipewire.service\n"
                          "\n"
                          "[Service]\n"
                          "ExecStart=\"%1\" -c \"%2\"\n"
                          "Restart=on-failure\n"
                          "RestartSec=2\n"
                          "\n"
                          "[Install]\n"
                          "WantedBy=pipewire.service\n")
        .arg(pipewire, config);
}

void SystemEngine::begin() {
    if (m_pending++ == 0) {
        // Closing the window mid-start would otherwise leave a half-written
        // config and a stopped engine.
        m_locker = std::make_unique<QEventLoopLocker>();
        emit changed();
    }
}

void SystemEngine::end() {
    if (--m_pending == 0) {
        emit changed();
        emit idle();
        m_locker.reset();
    }
}

void SystemEngine::setError(const QString &error) {
    if (m_error == error)
        return;
    m_error = error;
    emit changed();
}

void SystemEngine::run(const QString &program, const QStringList &arguments,
                       std::function<void(int, const QByteArray &)> done) {
    auto *process = new QProcess(this);
    process->setProgram(program);
    process->setArguments(arguments);
    process->setProcessChannelMode(QProcess::MergedChannels);
    // The app keeps running until every command it started has answered, so
    // the command line can wait for its work by waiting for the event loop.
    auto locker = std::make_shared<QEventLoopLocker>();
    connect(process, &QProcess::finished, this, [process, done, locker](int code, QProcess::ExitStatus status) {
        done(status == QProcess::NormalExit ? code : -1, process->readAll());
        process->deleteLater();
    });
    connect(process, &QProcess::errorOccurred, this, [process, done, locker](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(-1, QByteArray());
            process->deleteLater();
        }
    });
    process->start();
}

bool SystemEngine::writeFile(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}

void SystemEngine::start(const QVariantMap &settings) {
    if (m_starting) {
        m_startQueued = true;
        m_queuedSettings = settings;
        return;
    }
    m_starting = true;
    begin();

    const QString impulse = impulsePath(settings);
    if (QFileInfo::exists(impulse)) {
        startChain(settings);
        return;
    }
    // A long room is a few seconds of audio to synthesize: off the GUI thread.
    auto *bytes = new QByteArray;
    QThread *thread = QThread::create([settings, bytes] { *bytes = dsp::wav(dsp::impulse(settings), 2, dsp::kImpulseRate); });
    connect(thread, &QThread::finished, this, [this, thread, bytes, impulse, settings] {
        const bool written = writeFile(impulse, *bytes);
        delete bytes;
        thread->deleteLater();
        if (!written) {
            setError("write-failed");
            m_starting = false;
            end();
            return;
        }
        startChain(settings);
    });
    thread->start();
}

void SystemEngine::startChain(const QVariantMap &settings) {
    auto finish = [this] {
        m_starting = false;
        end();
        if (m_startQueued) {
            m_startQueued = false;
            start(m_queuedSettings);
        }
    };

    const QString pipewire = QStandardPaths::findExecutable("pipewire");
    const QString systemctl = QStandardPaths::findExecutable("systemctl");
    if (pipewire.isEmpty() || systemctl.isEmpty()) {
        setError(pipewire.isEmpty() ? "missing-pipewire" : "missing-systemd");
        finish();
        return;
    }

    m_impulse = impulsePath(settings);
    // Old rooms are only taking up space; the one in use stays.
    const QDir state(m_stateDirectory);
    for (const QString &name : state.entryList({"impulse-*.wav"}, QDir::Files))
        if (state.filePath(name) != m_impulse)
            QFile::remove(state.filePath(name));

    const QByteArray unit = unitText(pipewire, configPath()).toUtf8();
    QFile existing(unitPath());
    const bool unitChanged = !existing.open(QIODevice::ReadOnly) || existing.readAll() != unit;
    if (!writeFile(configPath(), dsp::engineConfig(settings, m_impulse).toUtf8())
        || (unitChanged && !writeFile(unitPath(), unit))) {
        setError("write-failed");
        finish();
        return;
    }

    auto restart = [this, systemctl, finish] {
        run(systemctl, {"--user", "enable", kUnit}, [this, systemctl, finish](int, const QByteArray &) {
            run(systemctl, {"--user", "restart", kUnit}, [this, finish](int code, const QByteArray &) {
                m_running = code == 0;
                setError(code == 0 ? QString() : QStringLiteral("failed"));
                emit changed();
                finish();
                // A graph PipeWire can't build exits a moment after it
                // starts; look once more when it would have.
                QTimer::singleShot(1500, this, &SystemEngine::refresh);
            });
        });
    };
    if (unitChanged)
        run(systemctl, {"--user", "daemon-reload"}, [restart](int, const QByteArray &) { restart(); });
    else
        restart();
}

void SystemEngine::stop() {
    const QString systemctl = QStandardPaths::findExecutable("systemctl");
    if (systemctl.isEmpty()) {
        setError("missing-systemd");
        return;
    }
    begin();
    run(systemctl, {"--user", "disable", "--now", kUnit}, [this](int, const QByteArray &) {
        m_running = false;
        setError(QString());
        emit changed();
        end();
    });
}

void SystemEngine::refresh() {
    const QString systemctl = QStandardPaths::findExecutable("systemctl");
    if (systemctl.isEmpty()) {
        setError("missing-systemd");
        return;
    }
    begin();
    run(systemctl, {"--user", "is-active", kUnit}, [this](int, const QByteArray &output) {
        const QByteArray state = output.trimmed();
        m_running = state == "active" || state == "activating" || state == "reloading";
        if (state == "failed")
            setError("failed");
        else if (m_running && m_error == "failed")
            setError(QString());
        emit changed();
        end();
    });
}

void SystemEngine::setControls(const QList<QPair<QString, double>> &controls) {
    if (!m_running)
        return;
    m_queuedProps = dsp::propsArgument(controls);
    if (!m_controlProcess)
        sendControls();
}

void SystemEngine::sendControls() {
    const QString props = m_queuedProps;
    m_queuedProps.clear();
    m_controlProcess = new QProcess(this);
    auto locker = std::make_shared<QEventLoopLocker>();
    connect(m_controlProcess, &QProcess::finished, this, [this, locker] {
        m_controlProcess->deleteLater();
        m_controlProcess = nullptr;
        if (!m_queuedProps.isEmpty())
            sendControls();
    });
    connect(m_controlProcess, &QProcess::errorOccurred, this, [this, locker](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_controlProcess->deleteLater();
            m_controlProcess = nullptr;
        }
    });
    m_controlProcess->start("pw-cli", {"set-param", dsp::kNodeName, "Props", props});
    m_controlProcess->closeWriteChannel();
}

void SystemEngine::saveConfig(const QVariantMap &settings) {
    const QString impulse = m_impulse.isEmpty() ? impulsePath(settings) : m_impulse;
    if (!writeFile(configPath(), dsp::engineConfig(settings, impulse).toUtf8()))
        setError("write-failed");
}

void SystemEngine::watchOutput() {
    if (m_metadata)
        return;
    m_metadata = new QProcess(this);
    connect(m_metadata, &QProcess::readyReadStandardOutput, this, [this] {
        m_metadataBuffer += m_metadata->readAllStandardOutput();
        bool changedSink = false;
        qsizetype newline;
        while ((newline = m_metadataBuffer.indexOf('\n')) >= 0) {
            if (m_metadataBuffer.left(newline).contains("key:'default.audio.sink'"))
                changedSink = true;
            m_metadataBuffer.remove(0, newline + 1);
        }
        if (changedSink)
            readOutput();
    });
    // PipeWire restarting ends the monitor; follow it again once it's back.
    connect(m_metadata, &QProcess::finished, this, [this] {
        m_metadata->deleteLater();
        m_metadata = nullptr;
        QTimer::singleShot(2000, this, &SystemEngine::watchOutput);
    });
    m_metadata->start("pw-metadata", {"-m", "-n", "default"});
    m_metadata->closeWriteChannel();
    readOutput();
}

void SystemEngine::readOutput() {
    run("wpctl", {"inspect", "@DEFAULT_AUDIO_SINK@"}, [this](int code, const QByteArray &output) {
        static const QRegularExpression description("node\\.description = \"([^\"]*)\"");
        const auto match = description.match(QString::fromUtf8(output));
        const QString name = code == 0 && match.hasMatch() ? match.captured(1) : QString();
        if (name != m_output) {
            m_output = name;
            emit changed();
        }
    });
}
