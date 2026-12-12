// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composerecipients.h"

namespace malachi {

RecipientModel::RecipientModel(QObject *parent) : QAbstractListModel(parent) {}

int RecipientModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant RecipientModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count())
        return QVariant();
    const recipients::Token &t = m_tokens.items().at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case LabelRole:
        return t.label();
    case TooltipRole:
        return t.tooltip();
    case ValidRole:
        return t.valid();
    case RawRole:
        return t.raw;
    }
    return QVariant();
}

QHash<int, QByteArray> RecipientModel::roleNames() const
{
    return {{LabelRole, "label"}, {TooltipRole, "tooltip"}, {ValidRole, "valid"}, {RawRole, "raw"}};
}

// Puts next in place. reset: the tokens changed (the badges are laid out
// again and the editor shows pending()). A change is said only when the
// field's text really changed (recipientField.notify).
void RecipientModel::replace(const recipients::Tokens &next, const QString &before, bool reset)
{
    const QString pendingBefore = m_tokens.pending();
    if (reset) {
        beginResetModel();
        m_tokens = next;
        endResetModel();
        emit countChanged();
    } else {
        m_tokens = next;
    }
    if (m_tokens.pending() != pendingBefore)
        emit pendingChanged();
    if (reset)
        emit pendingReset();
    if (m_tokens.text() != before)
        emit changed();
}

void RecipientModel::setAddresses(const QList<Address> &list)
{
    recipients::Tokens next;
    for (const Address &a : list) {
        if (!a.address.trimmed().isEmpty())
            next.add(a);
    }
    beginResetModel();
    m_tokens = next;
    endResetModel();
    emit countChanged();
    emit pendingChanged();
    emit pendingReset();
}

void RecipientModel::add(const Address &address)
{
    const QString before = m_tokens.text();
    recipients::Tokens next = m_tokens;
    next.add(address);
    replace(next, before, true);
}

// What changed in the editor is found against what the model holds: one
// character is a key (onEntryChanged of recipient_field.go); more than one
// arrived in one piece, from a middle click, an input method or a drop,
// which Qt Quick's field takes in by itself, and goes the way of a paste
// (the field's "paste-clipboard" in Go: SetPending(head), Paste(text),
// SetPending(pending + tail)), with its line breaks and its cap.
void RecipientModel::edited(const QString &text)
{
    const QString before = m_tokens.text();
    const QString old = m_tokens.pending();
    const qsizetype shorter = qMin(old.size(), text.size());
    qsizetype head = 0;
    while (head < shorter && old.at(head) == text.at(head))
        ++head;
    qsizetype tail = 0;
    while (tail < shorter - head && old.at(old.size() - 1 - tail) == text.at(text.size() - 1 - tail))
        ++tail;
    // Never between the two halves of one character.
    if (head > 0 && text.at(head - 1).isHighSurrogate())
        --head;
    if (tail > 0 && text.at(text.size() - tail).isLowSurrogate())
        --tail;
    const QString arrived = text.mid(head, text.size() - head - tail);
    qsizetype characters = 0;
    for (qsizetype i = 0; i < arrived.size() && characters < 2; ++i) {
        if (arrived.at(i).isHighSurrogate() && i + 1 < arrived.size() && arrived.at(i + 1).isLowSurrogate())
            ++i;
        ++characters;
    }
    recipients::Tokens next = m_tokens;
    bool reset;
    if (characters > 1) {
        next.setPending(text.left(head));
        next.paste(arrived);
        next.setPending(next.pending() + text.right(tail));
        // The editor shows something else than the model now holds.
        reset = next.items().size() != m_tokens.items().size() || next.pending() != text;
    } else {
        reset = next.setPending(text);
    }
    replace(next, before, reset);
    emit typed(m_tokens.pending());
}

void RecipientModel::commit()
{
    const QString before = m_tokens.text();
    recipients::Tokens next = m_tokens;
    const bool reset = next.commit();
    replace(next, before, reset);
}

namespace recipients {

bool commitsOnLeave(bool windowActive, bool overSuggestion)
{
    return windowActive && !overSuggestion;
}

} // namespace recipients

bool RecipientModel::focusLeft(bool windowActive, bool overSuggestion)
{
    if (!recipients::commitsOnLeave(windowActive, overSuggestion))
        return false;
    commit();
    return true;
}

void RecipientModel::backspace()
{
    if (count() > 0)
        removeToken(count() - 1);
}

void RecipientModel::paste(const QString &text)
{
    const QString before = m_tokens.text();
    recipients::Tokens next = m_tokens;
    next.paste(text);
    replace(next, before, true);
}

// paste of recipient_field.go.
int RecipientModel::pasteAt(const QString &text, int start, int end)
{
    const QString before = m_tokens.text();
    const QString full = m_tokens.pending();
    const qsizetype from = qBound(qsizetype(0), qsizetype(start), full.size());
    const qsizetype to = qBound(from, qsizetype(end), full.size());
    recipients::Tokens next = m_tokens;
    next.setPending(full.left(from));
    next.paste(text);
    const int caret = int(next.pending().size());
    next.setPending(next.pending() + full.mid(to));
    replace(next, before, true);
    emit typed(m_tokens.pending());
    return qMin(caret, int(m_tokens.pending().size()));
}

void RecipientModel::removeToken(int index)
{
    if (index < 0 || index >= count())
        return;
    const QString before = m_tokens.text();
    recipients::Tokens next = m_tokens;
    next.remove(index);
    replace(next, before, true);
}

void RecipientModel::editToken(int index)
{
    if (index < 0 || index >= count())
        return;
    const QString before = m_tokens.text();
    recipients::Tokens next = m_tokens;
    next.edit(index);
    replace(next, before, true);
}

} // namespace malachi
