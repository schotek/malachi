// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/issue_reading.go.

#include "core/issuereading.h"

#include "core/apijira.h"
#include "core/jiratexts.h"
#include "core/listjira.h"
#include "core/readerrules.h"

namespace malachi {
namespace jira {

std::optional<IssueReading> readIssue(const MessageSummary &s, const Message *m, const QString &site,
                                      const Catalog &tr) {
    const MessageIssue *issue = s.issue ? &*s.issue : nullptr;
    if (m && m->issue)
        issue = &*m->issue;
    if (!issue)
        return std::nullopt;
    IssueReading r;
    r.card = conversation::issueCard(*issue, issue, tr);
    r.subject = r.card.summary;
    r.openable = !r.card.url.isEmpty() && isIssueUrl(r.card.url, site);
    if (r.subject.isEmpty())
        r.subject = reading::subjectText(m ? m->subject : s.subject, tr);
    if (listjira::isEvent(issue)) {
        r.event = true;
        r.eventBody = listjira::eventLines(tr, issue->changes).join(QLatin1Char('\n'));
    }
    return r;
}

bool readsWithoutBody(const MessageSummary &s) {
    return reading::readsWithoutBody(s);
}

QString issueSite(const QList<Account> &accounts, const QString &accountId) {
    for (const Account &a : accounts) {
        if (a.id != accountId)
            continue;
        JiraConfig jira;
        if (!jiraConfigOf(a.config, &jira))
            return QString();
        return jira.siteUrl;
    }
    return QString();
}

} // namespace jira
} // namespace malachi
