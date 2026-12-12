// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/undo/undo.go and text.go.

#include "core/undo.h"

#include <QHash>
#include <QSet>

namespace malachi {
namespace undo {

std::optional<Entry> record(Kind kind, const QString &target, const QList<MessageSummary> &list) {
    if (list.isEmpty())
        return std::nullopt;
    Entry e;
    e.kind = kind;
    e.account = list[0].accountId;
    e.target = target;
    QSet<QString> seen;
    for (const MessageSummary &s : list) {
        if (s.accountId != e.account || s.id.isEmpty() || s.folderId.isEmpty() || s.folderId == target)
            continue;
        if (seen.contains(s.id))
            continue;
        seen.insert(s.id);
        e.moves.append(Moved{s.id, s.folderId, s.threadId});
    }
    if (e.moves.isEmpty())
        return std::nullopt;
    return e;
}

std::optional<Entry> fromBoard(bool trash, const QString &account, const QString &caseId, const QList<Moved> &moved) {
    Entry e;
    e.kind = trash ? Kind::BoardTrash : Kind::BoardArchive;
    e.account = account;
    e.caseId = caseId;
    for (const Moved &m : moved) {
        if (m.messageId.isEmpty() || m.fromFolderId.isEmpty())
            continue;
        e.moves.append(Moved{m.messageId, m.fromFolderId, QString()});
    }
    if (e.moves.isEmpty())
        return std::nullopt;
    return e;
}

QList<MoveCall> calls(const Entry &e) {
    QList<MoveCall> moves;
    QHash<QString, qsizetype> index;
    QList<QSet<QString>> seen;
    for (const Moved &m : e.moves) {
        if (m.messageId.isEmpty() || m.fromFolderId.isEmpty())
            continue;
        auto it = index.constFind(m.fromFolderId);
        qsizetype i;
        if (it == index.constEnd()) {
            i = moves.size();
            index.insert(m.fromFolderId, i);
            moves.append(MoveCall{e.account, {}, m.fromFolderId});
            seen.append(QSet<QString>());
        } else {
            i = *it;
        }
        if (!seen[i].contains(m.messageId)) {
            seen[i].insert(m.messageId);
            moves[i].messageIds.append(m.messageId);
        }
    }
    return moves;
}

QList<Moved> reselect(const Entry &e, const QString &account, const QString &folder) {
    QList<Moved> back;
    if (account != e.account || folder.isEmpty())
        return back;
    QSet<QString> seen;
    for (const Moved &m : e.moves) {
        if (m.fromFolderId == folder && !seen.contains(m.messageId)) {
            seen.insert(m.messageId);
            back.append(m);
        }
    }
    return back;
}

Entry Stack::push(Entry e) {
    m_next++;
    e.id = m_next;
    m_entries.append(e);
    const qsizetype over = m_entries.size() - Limit;
    if (over > 0)
        m_entries.remove(0, over);
    return e;
}

std::optional<Entry> Stack::pop() {
    if (m_entries.isEmpty())
        return std::nullopt;
    return m_entries.takeLast();
}

QList<Entry> Stack::takeGroup(int group) {
    QList<Entry> taken;
    if (group == 0)
        return taken;
    QList<Entry> kept;
    for (const Entry &e : std::as_const(m_entries)) {
        if (e.group == group)
            taken.append(e);
        else
            kept.append(e);
    }
    m_entries = kept;
    return taken;
}

std::optional<Entry> Stack::peek() const {
    if (m_entries.isEmpty())
        return std::nullopt;
    return m_entries.last();
}

std::optional<Entry> Stack::take(int id) {
    for (qsizetype i = 0; i < m_entries.size(); i++) {
        if (m_entries[i].id == id)
            return m_entries.takeAt(i);
    }
    return std::nullopt;
}

void Stack::forget(const QString &account) {
    m_entries.removeIf([&](const Entry &e) { return e.account == account; });
}

void Stack::forgetFolder(const QString &account, const QString &folder) {
    m_entries.removeIf([&](const Entry &e) { return e.account == account && e.target == folder; });
}

QString done(const Entry &e, const Catalog &tr) {
    const int n = e.count();
    switch (e.kind) {
    case Kind::Archive:
    case Kind::BoardArchive:
        return tr.n(QStringLiteral("Archived %d message."), QStringLiteral("Archived %d messages."), n);
    case Kind::Junk:
        // TRANSLATORS: the toast after messages went to the Junk folder;
        // its button takes it back.
        return tr.n(QStringLiteral("Moved %d message to Junk."), QStringLiteral("Moved %d messages to Junk."), n);
    case Kind::Move:
        if (!e.targetName.isEmpty()) {
            // TRANSLATORS: the toast after Move To; %d is the number of
            // messages, %s the name of the folder they went to.
            return tr.n(QStringLiteral("Moved %d message to “%s”."), QStringLiteral("Moved %d messages to “%s”."), n,
                        QVariantList{n, e.targetName});
        }
        // TRANSLATORS: the toast after Move To, when the folder has no name.
        return tr.n(QStringLiteral("Moved %d message."), QStringLiteral("Moved %d messages."), n);
    case Kind::Trash:
    case Kind::BoardTrash:
        break;
    }
    return tr.n(QStringLiteral("Moved %d message to Trash."), QStringLiteral("Moved %d messages to Trash."), n);
}

QString button(const QString &shortcut, const Catalog &tr) {
    if (shortcut.isEmpty()) {
        // TRANSLATORS: the button of a toast that takes back what was just
        // done (an archive).
        return tr.t(QStringLiteral("Undo"));
    }
    // TRANSLATORS: the button of the toast after a message was moved (to
    // Trash, the archive, another folder); it moves it back. %s is the
    // keyboard shortcut that does the same, like Ctrl+Z.
    return tr.t(QStringLiteral("Undo (%s)"), QVariantList{shortcut});
}

QString undone(const Entry &e, const Catalog &tr) {
    const int n = e.count();
    // TRANSLATORS: the toast after Undo moved messages back to where they
    // were.
    return tr.n(QStringLiteral("Moved %d message back."), QStringLiteral("Moved %d messages back."), n);
}

QString failed(const Catalog &tr) {
    // TRANSLATORS: Undo (Ctrl+Z) of a move to Trash or another folder
    // failed.
    return tr.t(QStringLiteral("Could not move the messages back."));
}

QString nothing(const Catalog &tr) {
    // TRANSLATORS: Ctrl+Z when no move of mail is left to take back.
    return tr.t(QStringLiteral("Nothing to undo."));
}

} // namespace undo
} // namespace malachi
