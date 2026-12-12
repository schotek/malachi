// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// One recipient row (To, Cc, Bcc) of the New Message window as a list
// model over recipients::Tokens: the badges and the text still being
// typed. The rules are all in core/recipienttokens.h; this is the part of
// ui/internal/compose/recipient_field.go that is not a widget (SetAddresses,
// resolved, add, commit, notify, onEntryChanged, remove, edit, paste).
//
// A token's label, tooltip and text are mail data: a view shows them as
// plain text.
#pragma once

#include "core/recipienttokens.h"

#include <QAbstractListModel>

namespace malachi {

namespace recipients {

// Whether the row's editor losing the keyboard closes what was typed
// (the entry's focus leave of recipient_field.go with pane.go's
// skipCommit): not when the loss is only the window going to the
// background, and not while a suggestion is being pressed.
bool commitsOnLeave(bool windowActive, bool overSuggestion);

} // namespace recipients

class RecipientModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString pending READ pending NOTIFY pendingChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool hasInvalid READ hasInvalid NOTIFY countChanged)

public:
    enum Role { LabelRole = Qt::UserRole + 1, TooltipRole, ValidRole, RawRole };

    explicit RecipientModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString pending() const { return m_tokens.pending(); }
    int count() const { return int(m_tokens.items().size()); }
    bool hasInvalid() const { return m_tokens.hasInvalid(); }
    // The field value as text.
    QString text() const { return m_tokens.text(); }
    // The recipients as if the pending text were committed.
    recipients::Resolved resolved() const { return m_tokens.resolved(); }
    const recipients::Tokens &tokens() const { return m_tokens; }

    // A list that is already parsed: nothing is parsed again. Says nothing
    // (the window is being filled).
    void setAddresses(const QList<Address> &list);
    // A suggestion picked: a valid token; what was being typed goes.
    void add(const Address &address);

    // The row's editor after a keystroke: its whole text. A separator
    // closes what stands before it into tokens; pendingReset then says the
    // editor must show pending().
    Q_INVOKABLE void edited(const QString &text);
    // Enter and Tab.
    Q_INVOKABLE void commit();
    // The paste key: text goes in at the caret of the row's editor, or
    // over its selection [start, end) (positions in the editor's text).
    // Returns where the caret belongs in pending() afterwards.
    Q_INVOKABLE int pasteAt(const QString &text, int start, int end);
    // The row's editor lost the keyboard; the view says whether its window
    // is still the active one and whether the pointer is on a suggestion.
    // True: what was typed was closed (commitsOnLeave).
    Q_INVOKABLE bool focusLeft(bool windowActive, bool overSuggestion);
    // Backspace over the badge the view marked: the last token goes.
    Q_INVOKABLE void backspace();
    Q_INVOKABLE void paste(const QString &text);
    Q_INVOKABLE void removeToken(int index);
    // A double click: the token's text becomes the pending text.
    Q_INVOKABLE void editToken(int index);

signals:
    // The field's text changed (the draft is dirty).
    void changed();
    void countChanged();
    void pendingChanged();
    // The tokens changed under the editor: it must show pending().
    void pendingReset();
    // The user typed: the pending text, for the completion.
    void typed(const QString &pending);

private:
    void replace(const recipients::Tokens &next, const QString &before, bool reset);

    recipients::Tokens m_tokens;
};

} // namespace malachi
