// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Completion of recipients: the port of the rules of
// ui/internal/compose/suggest.go. The daemon ranks and merges
// (contact.search); this finds the token being typed, asks after a pause,
// drops the answers the text has outrun and keeps a selection.
//
//   tokenAt, replaceToken, unitOffset   where the token is in a row's text
//   suggestionSource, suggestionTooltip what a row says of its origin
//   Suggestions                          the state of one recipient row
//
// Not ported: the popover and its rows (GTK widgets), the pointer's hover
// flag, and the icon names of the Adwaita theme: suggestionSource says
// which of the two kinds a contact is and the window picks its own icon.
//
// Offsets are indexes of QString (UTF-16 code units), which is what a Qt
// Quick text field reports as its cursor; Go counts characters and bytes.
#pragma once

#include "core/apicompose.h"
#include "core/catalog.h"

#include <QObject>
#include <QTimer>

#include <functional>

namespace malachi {

class RpcClient;

namespace composesuggest {

// How many characters a token needs before the daemon is asked.
inline constexpr int MinChars = 2;
// How long typing must pause before a search, in milliseconds.
inline constexpr int DebounceMs = 150;
// How many suggestions are asked for and shown.
inline constexpr int Limit = 8;
// api.MaxContactFieldBytes.
inline constexpr int MaxContactFieldBytes = 1024;

struct TokenRange {
    qsizetype start = 0;
    qsizetype end = 0;
    QString token;
};

// The address token the caret is in: the run between the separators of
// composeaddress::splitAddressRanges, without the spaces around it. A
// caret past the text is the last token.
TokenRange tokenAt(const QString &text, qsizetype caret);

struct Replaced {
    QString text;
    qsizetype caret = 0;
};

// text[start:end] swapped for the formatted address. A separator and a
// space follow unless one is already there; the caret lands after the
// inserted address.
Replaced replaceToken(const QString &text, qsizetype start, qsizetype end, const Address &address);

// A count of characters (code points) as an index of the string, clamped
// to it.
qsizetype unitOffset(const QString &text, qsizetype characters);

enum class SuggestionSource { AddressBook, Recent };

// An address book (a system one or one the daemon synchronises), else a
// recently used address.
SuggestionSource suggestionSource(const Contact &contact);

// Where a suggestion comes from: the address book's own name when it has
// one.
QString suggestionTooltip(const Contact &contact, const Catalog &tr);

// One line of display text of a server's string: control, bidi and
// invisible format characters dropped, white space runs as one space,
// trimmed, cut to maxBytes of UTF-8 (contacts.Clean).
QString cleanLine(const QString &text, int maxBytes);

// The completion state of one recipient row. The row tells it every edit
// (textChanged); it tells the row what to show (changed) and hands back the
// contact picked (accept).
class Suggestions : public QObject
{
    Q_OBJECT
public:
    // What a search needs of its window, read at the time of the search.
    using AccountOf = std::function<QString()>;

    Suggestions(RpcClient *client, AccountOf account, QObject *parent = nullptr);

    // contact.search's scope ("" leaves the daemon its default).
    void setScope(const QString &scope) { m_scope = scope; }
    void setDebounce(int milliseconds) { m_timer.setInterval(milliseconds); }

    // Every edit of the row: its text and where the caret is.
    void textChanged(const QString &text, qsizetype caret);

    bool visible() const { return m_visible; }
    const QList<Contact> &contacts() const { return m_contacts; }
    int selected() const { return m_selected; }

    // Steps the selection, wrapping around.
    void move(int delta);
    void select(int index);
    // The contact at index as an address; hides the list. False when there
    // is none.
    bool accept(int index, Address *out);
    // Closes the list and forgets any search in flight.
    void hide();

signals:
    void changed();

private:
    void search(const QString &token);
    void show(const QList<Contact> &contacts);

    RpcClient *m_client;
    AccountOf m_account;
    QString m_scope;
    QTimer m_timer;
    QString m_text;
    qsizetype m_caret = 0;
    QString m_pendingToken;
    QList<Contact> m_contacts;
    int m_selected = -1;
    bool m_visible = false;
    quint64 m_gen = 0;
};

} // namespace composesuggest
} // namespace malachi
