#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy theme live: its whole palette, whether it is light or
// dark, Hyprland's window rounding as radius, and the shell's own styling, so
// the window draws its controls as the bar does: the theme's shell.toml with
// the user's ~/.config/omarchy/shell.toml over it, and the family the
// `monospace` alias resolves to, which `omarchy font set` changes.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    // Flat "section.key" to raw value, as the shell reads it.
    Q_PROPERTY(QVariantMap shell READ shell NOTIFY changed)
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY changed)

public:
    // Tests pass a temp directory, a fake hyprctl, and their own event socket.
    // A temp directory also stands in for the user's shell.toml (as
    // user-shell.toml inside it), and leaves the font family at `monospace`.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QVariantMap colors() const;
    bool light() const { return m_light; }
    int radius() const { return m_radius; }
    QVariantMap shell() const { return m_shell; }
    QString fontFamily() const { return m_fontFamily; }

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);
    // Every key of a shell.toml under its section, the way the shell's own
    // parser takes it: quoted strings, numbers, width lists and bare words.
    static QVariantMap readShellStyle(const QString &path);

signals:
    void changed();

private:
    QColor color(const QString &key) const;
    void reload();
    void refreshRounding();
    void refreshFont();

    QString m_directory;
    QHash<QString, QColor> m_colors;
    bool m_light = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
    QString m_userShell;
    QString m_fontConfig;
    QVariantMap m_shell;
    QString m_fontFamily = "monospace";
    bool m_resolveFont = false;
    bool m_fontAgain = false;
    QProcess m_fontProcess;
};
