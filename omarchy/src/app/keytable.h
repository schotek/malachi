// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The keys of every window (the main one, the compose window, the account
// assistant, Preferences, the message window, the Contacts window), once. The sheet under "?" is made of this table,
// the hints beside the actions take their key from it, and the tests hold
// the window's Shortcuts (Main.qml) and the table of keys in README.md to
// it: a key that is in one of them and not in this table fails there.

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace keytable {

// Reply is the quick-reply bar under a message. Compose and Formatting are
// the compose window's: its Shortcuts (qml/ComposePane.qml) and its own
// sheet. Wizard is the account assistant's window (qml/WizardWindow.qml),
// Preferences the Preferences window's (qml/PreferencesWindow.qml); every
// other section is the main window's (Main.qml). Message is the message
// window's (qml/MessageWindow.qml); an attached message's window
// (qml/AttachedMessageWindow.qml) answers to those of its keys that act
// there (p, Space, Shift+Space, Esc and a link's question's). Board is the Board's single keys
// (board.BoardKeys of the GTK client: E, Delete, D, R, and the case's
// menu): the main window hands them to its page (BoardPage.keyPressed)
// while the Board shows and no field has the keyboard, so they are no
// Shortcut of the window and never act in Mail. Contacts is the Contacts
// window's (qml/ContactsWindow.qml, GTK contacts_window.go).
enum class Section {
    Move,
    Messages,
    Reading,
    Reply,
    List,
    General,
    Compose,
    Formatting,
    Wizard,
    Preferences,
    Message,
    Board,
    Contacts
};

// The windows, each with its own Shortcuts and its own sheet; a key is one
// entry's in its window.
// Board: the Board page's keys (Section::Board), which share the main
// window with its Shortcuts but act only where they do not.
enum class Window { Main, Compose, Wizard, Preferences, Message, Board, Contacts };
inline Window windowOf(Section section) {
    switch (section) {
    case Section::Compose:
    case Section::Formatting:
        return Window::Compose;
    case Section::Wizard:
        return Window::Wizard;
    case Section::Preferences:
        return Window::Preferences;
    case Section::Message:
        return Window::Message;
    case Section::Board:
        return Window::Board;
    case Section::Contacts:
        return Window::Contacts;
    default:
        return Window::Main;
    }
}

// Whether a section's keys are the compose window's.
inline bool ofCompose(Section section) { return windowOf(section) == Window::Compose; }

// Where the name of an entry comes from.
enum class Label {
    Msgid,      // text is a msgid of the shared catalog or of omarchy/po
    LoadImages, // the reader's own labels, which follow the message
    TrustSender,
    DownloadPictures,
    SaveAll,
    Include,    // the compose session's label of the quote's check
};

struct Entry {
    const char *id;
    Section section;
    // What the sheet shows in its column of keys: the first keys of the
    // entry, in the sheet's notation.
    const char *shown;
    // The key of a hint beside the action ("#  Trash").
    const char *hint;
    // Every sequence the window answers to for it, as a Shortcut spells it.
    QStringList sequences;
    Label label;
    const char *text;
    // False for a key the sheet does not list by itself (the keys of a
    // menu or of a question, which the surface names where they act).
    bool inSheet = true;
    // The yes of a question that destroys, sends or opens something: it
    // acts only while that question is open, so it may share its key with
    // an entry that acts only while no question is. Enter answers such a
    // question with its default answer, Cancel, as GTK's dialogs do.
    bool question = false;
};

const QList<Entry> &entries();
const Entry *entry(const char *id);
// The hint's key of an entry; empty for an id the table does not have.
QString hint(const char *id);

// A Shortcut's sequence as people write it: "j" for "J", "J" for "Shift+J",
// "↓" for "Down", "Del" for "Delete", "Esc" for "Escape", "Enter" for "Return".
QString written(const QString &sequence);

// The keys a field of a window answers to by itself: a Keys handler in the
// QML file, not a Shortcut of the window. They act only while that field
// has the keyboard, and the README names them in prose beside the tables.
// The names are Qt's (Qt.Key_<name>, Keys.on<name>Pressed, StandardKey.<name>).
struct FieldKeys {
    const char *file; // under src/app
    QStringList keys;
};
const QList<FieldKeys> &fieldKeys();

// Whether a token of a script's keys (OMARCHY_LOOK_KEYS) sends, discards,
// moves or deletes mail, or opens a menu that holds such an action. Over a
// daemon somebody named these are not pressed; over the samples all are.
bool changesMail(const QString &token);

// Whether a token of a script's keys is left out over a daemon somebody
// named (MALACHI_SOCKET without the samples): the keys of changesMail, and
// whatever opens the account assistant, the Jira assistant or Preferences
// ("wizard", "prefs", the key of Preferences, the banner's action, the
// welcome page's Add Jira Account…), types text ("text:") or
// sets up a picture of the samples ("conversation", "chat"), or sets
// how actions are drawn ("icons", "askactions").
// A script can then never add an account, change a preference or carry a
// password to a real daemon; moving, Escape, Tab and F1 stay.
bool refusedOverDaemon(const QString &token);

} // namespace keytable
