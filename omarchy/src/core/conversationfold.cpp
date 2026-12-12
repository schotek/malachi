// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationfold.h"

#include <QSet>

namespace malachi {
namespace conversation {

namespace {

bool before(const MessageSummary &a, const MessageSummary &b) {
    if (a.date != b.date)
        return a.date < b.date;
    return a.id < b.id;
}

} // namespace

bool foldable(const Item &it) {
    return it.kind == ItemKind::Message && !it.message.id.isEmpty();
}

FoldState defaultFolds(const QList<Item> &items, const QString &opening) {
    // The cards, a repeated id once (its first card).
    QList<Item> cards;
    QSet<QString> seen;
    int others = 0;
    for (const Item &it : items) {
        if (!foldable(it) || seen.contains(it.message.id))
            continue;
        seen.insert(it.message.id);
        cards.append(it);
        if (!it.sent && it.message.id != opening)
            ++others;
    }
    FoldState out;
    bool open = false;
    qsizetype newest = -1;
    for (qsizetype i = 0; i < cards.size(); ++i) {
        const Item &it = cards.at(i);
        const bool folded = it.sent || (it.message.id == opening && others > 0);
        out.insert(it.message.id, folded);
        open = open || !folded;
        if (newest < 0 || before(cards.at(newest).message, it.message))
            newest = i;
    }
    if (!open && newest >= 0)
        out.insert(cards.at(newest).message.id, false);
    return out;
}

void Folds::show(const QString &thread) {
    if (thread != m_thread) {
        m_thread = thread;
        m_chosen.clear();
    }
}

void Folds::set(const QString &id, bool folded) {
    if (id.isEmpty())
        return;
    m_chosen.insert(id, folded);
}

void Folds::setAll(const QList<Item> &items, bool folded) {
    for (const Item &it : items) {
        if (foldable(it))
            set(it.message.id, folded);
    }
}

FoldState Folds::state(const QList<Item> &items, const QString &opening) const {
    FoldState out = defaultFolds(items, opening);
    for (auto it = out.begin(); it != out.end(); ++it) {
        const auto chosen = m_chosen.constFind(it.key());
        if (chosen != m_chosen.constEnd())
            it.value() = *chosen;
    }
    return out;
}

FoldAll foldAllOffer(const FoldState &state) {
    if (state.size() < 2)
        return FoldAll::None;
    for (const bool folded : state) {
        if (!folded)
            return FoldAll::Collapse;
    }
    return FoldAll::Expand;
}

bool foldAllFolded(FoldAll a) {
    return a == FoldAll::Collapse;
}

QString foldAllLabel(FoldAll a, const Catalog &tr) {
    switch (a) {
    case FoldAll::Collapse:
        // TRANSLATORS: a button above a conversation in the reading pane; folds every message to its header.
        return tr.t(QStringLiteral("Collapse All"));
    case FoldAll::Expand:
        // TRANSLATORS: a button above a conversation in the reading pane; shows every message whole.
        return tr.t(QStringLiteral("Expand All"));
    case FoldAll::None:
        break;
    }
    return QString();
}

} // namespace conversation
} // namespace malachi
