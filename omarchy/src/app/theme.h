// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Following the theme and Hyprland's rounding comes from the Omarchy app
// template (MIT, Copyright (c) David Heinemeier Hansson; see README.md).
#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy desktop live: the theme's whole palette, whether it is
// light or dark, Hyprland's window rounding as radius, and the desktop's text
// size. Without Omarchy it has a default dark palette, sharp corners and the
// default text size.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(int textSize READ textSize NOTIFY changed)

public:
    // The environment variable naming a colors.toml to use instead of the
    // current Omarchy theme's, for tests and screenshots. It is read only by
    // a Theme made without a directory.
    static constexpr char ThemeFileEnv[] = "MALACHI_OMARCHY_THEME_FILE";
    // The desktop's text size when nothing sets one, in pixels.
    static constexpr int DefaultTextSize = 12;

    // Tests pass a temp directory, a fake hyprctl, their own event socket and
    // their own shell.toml.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {}, const QString &shellConfig = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QVariantMap colors() const;
    bool light() const { return m_light; }
    int radius() const { return m_radius; }
    // The desktop's text size (`omarchy display text size`), which the
    // window scales its type from.
    int textSize() const { return m_textSize; }

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);
    // The [font] base-size of a shell.toml; 0 when it has none.
    static int readTextSize(const QString &path);

signals:
    void changed();

private:
    QColor color(const QString &key) const;
    void reload();
    void refreshRounding();

    QString m_directory;
    QString m_colorsFile;
    QString m_shellConfig;
    int m_textSize = DefaultTextSize;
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
};
