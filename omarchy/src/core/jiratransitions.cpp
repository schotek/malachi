// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/transitions.go.

#include "core/jiratransitions.h"

#include "core/jiratexts.h"

namespace malachi {
namespace jira {

namespace {

bool equalFold(const QString &a, const QString &b) {
    return QString::compare(a, b, Qt::CaseInsensitive) == 0;
}

} // namespace

bool canTransition(const Account &account) {
    return account.can(capability::Transition);
}

QList<TransitionItem> transitions(const IssueTransitionsResult &result, const Catalog &tr) {
    QList<TransitionItem> out;
    const QString current = clean(result.issue.status);
    for (const IssueTransition &t : result.transitions) {
        const QString id = t.id.trimmed();
        if (id.isEmpty())
            continue;
        QString title = clean(t.name);
        const QString target = clean(t.to);
        if (title.isEmpty())
            title = target;
        if (title.isEmpty())
            continue;
        if (!current.isEmpty() && !target.isEmpty() && equalFold(target, current))
            continue;
        TransitionItem item;
        item.id = id;
        item.title = title;
        item.target = target;
        item.enabled = !t.needsInput;
        if (!target.isEmpty() && !equalFold(target, title))
            item.subtitle = target;
        if (t.needsInput)
            item.hint = needsInputHint(tr);
        out.append(item);
        if (out.size() == MaxIssueTransitions)
            break;
    }
    return out;
}

QString changeStatusLabel(const Catalog &tr) {
    // TRANSLATORS: menu of the status changes a Jira issue allows.
    return tr.t(QStringLiteral("Change Status"));
}

QString needsInputHint(const Catalog &tr) {
    // TRANSLATORS: a status change of a Jira issue asks for more on the site and cannot be made here.
    return tr.t(QStringLiteral("Needs fields in Jira"));
}

QString transitionsLoading(const Catalog &tr) {
    return tr.t(QStringLiteral("Loading…"));
}

QString noTransitions(const Catalog &tr) {
    // TRANSLATORS: the only item of the Change Status menu of a Jira issue whose status cannot be changed.
    return tr.t(QStringLiteral("No status change is available"));
}

QString loadTransitionsAction(const Catalog &tr) {
    // TRANSLATORS: progressive; %s of "%s failed: …" when the status changes of a Jira issue could not be listed.
    return tr.t(QStringLiteral("Loading the status changes"));
}

QString transitionAction(const Catalog &tr) {
    // TRANSLATORS: progressive; %s of "%s failed: …" when the status of a Jira issue could not be changed.
    return tr.t(QStringLiteral("Changing the status"));
}

QString statusChanged(const TransitionItem &chosen, const IssueInfo &issue, const Catalog &tr) {
    QString status = chosen.target;
    if (status.isEmpty())
        status = clean(issue.status);
    if (status.isEmpty())
        status = chosen.title;
    // TRANSLATORS: toast; %s is the new status of a Jira issue, such as "In Progress".
    return tr.t(QStringLiteral("Status changed to %s"), {status});
}

QString transitionFailed(ErrorCode code, const QString &message, const QString &fallback, const Catalog &tr) {
    if (code == ErrorCode::ServerError) {
        const QString reason = clean(message);
        if (!reason.isEmpty()) {
            // TRANSLATORS: toast; %s is the reason the Jira site gave, in its own words.
            return tr.t(QStringLiteral("The status could not be changed: %s"), {reason});
        }
    }
    return fallback;
}

} // namespace jira
} // namespace malachi
