// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the issue card of ui/internal/jira/jira.go (IssueCard).

#include "core/conversationissuecard.h"

#include "core/jiratexts.h"

namespace malachi {
namespace conversation {

IssueCard issueCard(const IssueInfo &issue, const MessageIssue *item, const Catalog &tr) {
    const QString key = jira::clean(issue.key);
    IssueCard c;
    c.key = key;
    c.url = issue.url.trimmed();
    // TRANSLATORS: tooltip of an issue key such as "ITSD-42".
    c.openTooltip = tr.t(QStringLiteral("Open %s in the Browser"), {key});
    c.summary = jira::clean(issue.summary);
    c.status = jira::clean(issue.status);
    c.statusLabel = tr.t(QStringLiteral("Status"));
    c.statusStyle = listjira::styleOf(issue.statusCategory);
    const auto none = [&tr](const QString &raw) {
        const QString v = jira::clean(raw);
        if (!v.isEmpty())
            return CardRow{QString(), v, false};
        return CardRow{QString(), tr.c(QStringLiteral("jira value"), QStringLiteral("None")), true};
    };
    CardRow assignee{QString(), jira::clean(issue.assignee), false};
    if (assignee.value.isEmpty())
        assignee = CardRow{QString(), tr.t(QStringLiteral("Unassigned")), true};
    assignee.label = tr.t(QStringLiteral("Assignee"));
    CardRow priority = none(issue.priority);
    priority.label = tr.t(QStringLiteral("Priority"));
    CardRow kind = none(issue.type);
    kind.label = tr.t(QStringLiteral("Type"));
    CardRow reporter = none(issue.reporter);
    reporter.label = tr.t(QStringLiteral("Reporter"));
    c.rows = {assignee, priority, kind, reporter};
    if (!item)
        return c;
    if (listjira::isInternal(item)) {
        c.internal = true;
        c.internalLabel = listjira::internalLabel(tr);
    }
    const QString via = jira::clean(item->via);
    if (!via.isEmpty())
        c.via = tr.t(QStringLiteral("via %s"), {via});
    if (item->edited)
        c.edited = tr.t(QStringLiteral("Edited"));
    return c;
}

} // namespace conversation
} // namespace malachi
