// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The model behind the To/Cc/Bcc fields of the New Message window: the
// port of ui/internal/recipients/tokens.go. Every finished address is a
// token (a badge), what is still being typed is the pending text after the
// last token. Pure logic: a view shows items() and pending() and feeds
// every keystroke to setPending().
//
// Email is hostile input: pasted text is bounded, control characters are
// stripped and the number of tokens made automatically is capped. Sending
// and saving read resolved(), never the text of the field parsed again
// (that text is lossy).
//
// The limits are Go's: MaxInput counts bytes of UTF-8.
#pragma once

#include "core/apimessages.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi::recipients {

// How many bytes of pasted text (pending plus the paste) are looked at; the
// rest of a paste is ignored. Typed and initial text is never clipped.
inline constexpr int MaxInput = 64 << 10;
// The most tokens text is split into automatically; the rest stays pending
// verbatim. add() and commit() still append.
inline constexpr int MaxTokens = 1000;

// One finished entry of the field.
struct Token {
    // The trimmed text the token was made from.
    QString raw;
    // The parsed mailbox, empty when raw is not one.
    std::optional<Address> address;

    bool valid() const { return address.has_value(); }
    // What the badge shows: the display name, else the address; for an
    // invalid entry its text. Without the characters that steer the
    // direction of text.
    QString label() const;
    // The full "Name <addr>" form, or the text of an invalid entry.
    QString tooltip() const;
};

struct Resolved {
    QList<Address> addresses;
    QStringList invalid;
};

// The value of one recipient field.
class Tokens
{
public:
    Tokens() = default;
    // A whole field value: every non-empty entry becomes a token, valid or
    // not.
    static Tokens fromText(const QString &text);

    // The recipients as they would be if pending were committed now,
    // without changing the model.
    Resolved resolved() const;
    const QList<Token> &items() const { return m_items; }
    const QString &pending() const { return m_pending; }
    bool hasInvalid() const;
    // The field value as text: tokens, then pending unless blank, joined by
    // ", ".
    QString text() const;

    // The editor's full text after a keystroke. True when the tokens
    // changed and the editor must be reset to pending().
    bool setPending(const QString &text);
    // Pending text becomes tokens (Enter, Tab, focus loss). True when the
    // tokens changed.
    bool commit();
    // A valid token (a suggestion picked); clears pending.
    void add(const Address &address);
    void remove(qsizetype index);
    // Commits pending, removes the token and makes its text pending;
    // returns pending.
    QString edit(qsizetype index);
    void paste(const QString &text);

    // For tests of the state the token cap leaves behind.
    void setPendingVerbatim(const QString &text) { m_pending = text; }

private:
    QList<Token> m_items;
    QString m_pending;

    bool fold();
    void addEntry(const QString &raw);
};

// Exposed for the views and the tests.
QString stripBidi(const QString &text);
QString sanitize(const QString &text);

} // namespace malachi::recipients
