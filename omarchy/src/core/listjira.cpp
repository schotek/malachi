// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the list's part of ui/internal/jira/jira.go.

#include "core/listjira.h"

#include "core/jiratexts.h"

namespace malachi {
namespace listjira {

namespace {

// jira.go emptyValue.
QString orEmpty(const QString &s) {
    return s.isEmpty() ? QStringLiteral("—") : s;
}

IssueRow newRow(const Catalog &tr, const IssueInfo &info, const MessageIssue *item) {
    IssueRow r;
    r.key = jira::clean(info.key);
    r.summary = jira::clean(info.summary);
    r.status = jira::clean(info.status);
    r.statusStyle = styleOf(info.statusCategory);
    if (isInternal(item)) {
        r.internal = true;
        r.internalLabel = internalLabel(tr);
    }
    if (isEvent(item)) {
        r.event = true;
        r.eventText = eventText(tr, item->changes);
    }
    return r;
}

} // namespace

StatusStyle styleOf(IssueStatusCategory category) {
    switch (category) {
    case IssueStatusCategory::Todo:
        return StatusStyle::Todo;
    case IssueStatusCategory::InProgress:
        return StatusStyle::InProgress;
    case IssueStatusCategory::Done:
        return StatusStyle::Done;
    case IssueStatusCategory::None:
        break;
    }
    return StatusStyle::Plain;
}

QString styleName(StatusStyle style) {
    switch (style) {
    case StatusStyle::Todo:
        return QStringLiteral("status-todo");
    case StatusStyle::InProgress:
        return QStringLiteral("status-in-progress");
    case StatusStyle::Done:
        return QStringLiteral("status-done");
    case StatusStyle::Plain:
        break;
    }
    return QString();
}

bool isJira(const Account &account) {
    return account.config.kind == AccountKind::Jira;
}

bool alwaysThreaded(const Account &account) {
    return isJira(account);
}

QString virtualFolderTitle(const Catalog &tr, VirtualFolder view) {
    switch (view) {
    case VirtualFolder::AssignedToMe:
        // TRANSLATORS: a folder of a Jira account: the issues assigned to the user.
        return tr.c(QStringLiteral("folder"), QStringLiteral("Assigned to Me"));
    case VirtualFolder::Watching:
        // TRANSLATORS: a folder of a Jira account: the issues the user watches.
        return tr.c(QStringLiteral("folder"), QStringLiteral("Watching"));
    case VirtualFolder::Open:
        // TRANSLATORS: a folder of a Jira account: the issues that are not closed yet.
        return tr.c(QStringLiteral("folder"), QStringLiteral("Open"));
    case VirtualFolder::None:
    case VirtualFolder::Unknown:
        break;
    }
    return QString();
}

bool isInternal(const MessageIssue *item) {
    return item && item->item == IssueItemKind::Comment && item->visibility == QLatin1String(VisibilityInternal);
}

QString internalLabel(const Catalog &tr) {
    // TRANSLATORS: badge of a comment only the service-desk team can read.
    return tr.c(QStringLiteral("jira"), QStringLiteral("Internal"));
}

bool isEvent(const MessageIssue *item) {
    return item && item->item == IssueItemKind::Event;
}

QStringList eventLines(const Catalog &tr, const QList<IssueChange> &changes) {
    QStringList out;
    for (const IssueChange &ch : changes) {
        QString from = jira::clean(ch.from);
        QString to = jira::clean(ch.to);
        if (ch.field == QLatin1String(FieldStatus)) {
            // TRANSLATORS: an issue's status changed; the first %s is the old status, the second the new one.
            out.append(tr.t(QStringLiteral("Status: %s → %s"), QVariantList{orEmpty(from), orEmpty(to)}));
        } else if (ch.field == QLatin1String(FieldAssignee)) {
            if (from.isEmpty())
                from = tr.t(QStringLiteral("Unassigned"));
            if (to.isEmpty())
                to = tr.t(QStringLiteral("Unassigned"));
            // TRANSLATORS: an issue was assigned to someone else; the first %s is the old assignee, the second the new one.
            out.append(tr.t(QStringLiteral("Assignee: %s → %s"), QVariantList{from, to}));
        }
    }
    return out;
}

QString eventText(const Catalog &tr, const QList<IssueChange> &changes) {
    const QStringList lines = eventLines(tr, changes);
    if (lines.isEmpty())
        return QString();
    // TRANSLATORS: put between two changes of an issue on one line ("Status: A → B; Assignee: C → D").
    return lines.join(tr.c(QStringLiteral("change list separator"), QStringLiteral("; ")));
}

std::optional<IssueRow> rowIssue(const Catalog &tr, const MessageSummary &s) {
    if (!s.issue)
        return std::nullopt;
    IssueRow r = newRow(tr, *s.issue, &*s.issue);
    r.unread = !r.event && !s.hasFlag(flag::Seen);
    return r;
}

std::optional<IssueRow> threadRowIssue(const Catalog &tr, const ThreadSummary &t) {
    const MessageIssue *item = t.latest.issue ? &*t.latest.issue : nullptr;
    const IssueInfo *info = t.issue ? &*t.issue : nullptr;
    if (!info && item)
        info = item;
    if (!info)
        return std::nullopt;
    IssueRow r = newRow(tr, *info, item);
    r.unread = t.unreadCount > 0;
    return r;
}

} // namespace listjira
} // namespace malachi
