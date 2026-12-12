// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationdrafts.h"

#include "core/apimessages.h"
#include "core/conversationclean.h"
#include "core/jiratexts.h"
#include "core/listjira.h"

#include <QSet>

#include <algorithm>

namespace malachi {
namespace conversation {

QList<DraftCard> drafts(const QList<Draft> &in, const Account &account, const Catalog &tr) {
    QSet<QString> seen;
    QList<Draft> list;
    for (const Draft &d : in) {
        if (d.id.isEmpty() || seen.contains(d.id)
            || (!account.id.isEmpty() && !d.accountId.isEmpty() && d.accountId != account.id))
            continue;
        seen.insert(d.id);
        list.append(d);
    }
    std::stable_sort(list.begin(), list.end(), [](const Draft &a, const Draft &b) {
        if (a.updatedAt != b.updatedAt)
            return a.updatedAt > b.updatedAt;
        return b.id < a.id;
    });
    if (list.size() > MaxThreadDrafts)
        list = list.first(MaxThreadDrafts);
    QString name = jira::clean(account.config.displayName);
    if (name.isEmpty())
        name = jira::clean(account.config.email);
    QList<DraftCard> out;
    out.reserve(list.size());
    for (const Draft &d : list) {
        DraftCard c;
        c.draft = d;
        c.sender = name;
        c.text = cleanBlock(d.textBody, DraftTextBytes);
        c.comment = d.comment.has_value();
        if (d.comment && d.comment->visibility == QLatin1String(listjira::VisibilityInternal)) {
            c.internal = true;
            c.internalLabel = listjira::internalLabel(tr);
        }
        out.append(c);
    }
    return out;
}

QList<Draft> draftsOf(const QJsonArray &in) {
    QList<Draft> out;
    for (const QJsonValue &v : in) {
        Draft d;
        if (Draft::fromJson(v, &d))
            out.append(d);
    }
    return out;
}

bool sameDrafts(const QList<DraftCard> &a, const QList<DraftCard> &b) {
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const DraftCard &x = a.at(i);
        const DraftCard &y = b.at(i);
        if (x.draft.id != y.draft.id || x.draft.version != y.draft.version || x.text != y.text
            || x.internal != y.internal)
            return false;
    }
    return true;
}

int draftsFirst(int root) {
    return root == 0 ? 1 : 0;
}

QString draftBadge(const Catalog &tr) {
    // TRANSLATORS: a badge on a card of the user's unsent reply or comment in a conversation.
    return tr.c(QStringLiteral("conversation"), QStringLiteral("Draft"));
}

QString draftEditLabel(const Catalog &tr) {
    return tr.t(QStringLiteral("Edit"));
}

QString draftDiscardLabel(const Catalog &tr) {
    return tr.t(QStringLiteral("_Discard"));
}

QString discardQuestion(const Catalog &tr) {
    return tr.t(QStringLiteral("Discard this message?"));
}

QString draftGone(const Catalog &tr) {
    return tr.t(QStringLiteral("The draft is no longer there"));
}

QString draftSaved(const QString &when, const Catalog &tr) {
    return tr.t(QStringLiteral("Draft saved %s"), {when});
}

} // namespace conversation
} // namespace malachi
