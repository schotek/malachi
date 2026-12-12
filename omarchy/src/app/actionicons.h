// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The icon of every action, once (Omarchy-only: the other clients draw
// their own buttons). An action is drawn as its key and its name
// (qml/KeyHint.qml) or, when Preferences say so, as an icon alone, with
// the key and the name in its tooltip. The icons are Font Awesome 4.7's,
// as the Nerd Fonts carry them in the desktop's monospace font: the same
// glyphs the sidebar and the line of modes already draw (Sidebar.qml,
// Main.qml), so nothing is installed or bundled for them, and like any
// text they take the theme's colours.
//
// The table is keyed by the action's id in app/keytable.h; a few hints
// act with a key that no entry of the table owns (Esc of a sheet, Tab of
// a Jira window, Enter of a link's prompt) and have ids of their own
// (extraIds()). tst_actionicons holds every id of keytable to a glyph.
//
// ActionStyle is the window's side of it (the context property
// `actionStyle`): whether actions are icons, the glyph of an id, and the
// question of the first start.

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

namespace malachi {
class Settings;
}

namespace actionicons {

// The glyph of an action (one character of the Private Use Area); empty
// for an id the table does not have.
QString glyph(const QString &id);
// The ids of the table that are no entry of keytable.
QStringList extraIds();
// Every id of the table.
QStringList ids();

// The family the icons are drawn with: a Nerd Font, which carries Font
// Awesome 4.7 at its code points. The desktop's monospace when it is one
// (JetBrainsMono Nerd Font on Omarchy), else the first family of the
// system whose name says Nerd Font (the symbols alone, "Symbols Nerd
// Font", first); empty without any, and then every action stays text:
// another font may have other glyphs at the same code points (Font
// Awesome 5 and later renumbered some).
QString nerdFamily(const QStringList &families, const QString &monospace);
// nerdFamily of the system's fonts and its monospace.
QString systemFamily();

} // namespace actionicons

class ActionStyle : public QObject {
    Q_OBJECT
    // Actions are drawn as icons (Preferences → General → Toolbar Display).
    Q_PROPERTY(bool icons READ icons NOTIFY iconsChanged)
    // The question of the first start is open.
    Q_PROPERTY(bool asking READ asking NOTIFY askingChanged)
    // The font of the icons (actionicons::nerdFamily of the system's
    // fonts); empty: no icons, whatever the preference says.
    Q_PROPERTY(QString iconFamily READ iconFamily CONSTANT)

public:
    // mayAsk: this run may ask the question of the first start (false in
    // tests and in a picture of `omarchy agent look`, unless asked for).
    // iconFamily: the font of the icons (actionicons::systemFamily), empty
    // for none.
    // devBuild: a development build asks at every start, whatever was
    // chosen, and the answer holds until the client quits (never saved).
    ActionStyle(malachi::Settings *settings, bool mayAsk, const QString &iconFamily, bool devBuild = false,
                QObject *parent = nullptr);

    // Actions are icons: chosen, and a font to draw them.
    bool icons() const;
    bool asking() const { return m_asking; }
    QString iconFamily() const { return m_family; }

    Q_INVOKABLE QString glyph(const QString &id) const { return actionicons::glyph(id); }
    // The window is ready: ask, when this run may, nothing was chosen yet
    // and there is a font to draw the icons. Once a run at most.
    Q_INVOKABLE void offer();
    // Ask whatever was chosen (the look token "askactions").
    Q_INVOKABLE void ask();
    // The answer: "text" or "icons", saved. The only way the question
    // closes: it has no Escape and no Not Now (an owner's decision), so
    // until it is answered it is asked again at every start.
    Q_INVOKABLE void choose(const QString &display);

signals:
    void iconsChanged();
    void askingChanged();

private:
    void setAsking(bool on);

    malachi::Settings *m_settings;
    bool m_mayAsk;
    bool m_devBuild;
    QString m_family;
    bool m_offered = false;
    bool m_asking = false;
};
