// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/issue_reading.go (readIssue,
// readsWithoutBody, issueSite). Swift:
// macos/Sources/MalachiCore/Jira/IssueReading.swift.
//
// What the reading pane shows of a message of a Jira account, above and in
// place of the body: the issue card (conversation::issueCard), the issue's
// summary as the subject, whether the card's key may open the issue, and
// for an event (a status or assignee change) the changes as the body,
// which then is never fetched. Every string is the site's and is shown as
// plain text only.
#pragma once

#include "core/apireading.h"
#include "core/catalog.h"
#include "core/conversationissuecard.h"

#include <QList>
#include <QString>

#include <optional>

namespace malachi {
namespace jira {

// The Jira part of a message on display.
struct IssueReading {
    conversation::IssueCard card;
    // The header's subject: the issue's summary, or the message's subject
    // ("KEY: Summary", "(No subject)" when blank) when the site sent none.
    QString subject;
    // The card's key opens card.url: a link to an issue of the account's
    // own site (jira::isIssueUrl).
    bool openable = false;
    // The message is an event, whose changes, one sentence a line
    // (listjira::eventLines), are eventBody, shown as the body. The
    // description or a comment has its body from message.body like mail.
    bool event = false;
    QString eventBody;
};

// The Jira part of message s (the full message m once message.get
// answered, which wins; null before), with site the account's
// JiraConfig.siteUrl (empty when unknown: the key opens nothing). None for
// a mail message.
std::optional<IssueReading> readIssue(const MessageSummary &s, const Message *m, const QString &site,
                                      const Catalog &tr);

// Whether message s is shown without a body fetch: an event of an issue
// carries all it says in its summary (reading::readsWithoutBody).
bool readsWithoutBody(const MessageSummary &s);

// The site of the Jira account with id among accounts as the window knows
// them (empty when unknown, or the account has no jira block): the only
// site an issue card's key may open.
QString issueSite(const QList<Account> &accounts, const QString &accountId);

} // namespace jira
} // namespace malachi
