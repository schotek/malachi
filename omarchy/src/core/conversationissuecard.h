// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the issue card of ui/internal/jira/jira.go (CardRow, Card,
// IssueCard), which the conversation shows once above the stack of a Jira
// conversation and which gives a member's item its badges
// (conversation.go memberItem). Swift:
// macos/Sources/MalachiCore/Jira/IssueReading.swift.
//
// Every string of an issue is the site's: cleaned for one line
// (jira::clean, core/jiratexts.h) and shown as plain text only.
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"
#include "core/listjira.h"

#include <QList>
#include <QString>

namespace malachi {
namespace conversation {

// One row of the card's grid of fields.
struct CardRow {
    QString label;
    QString value;
    // The field is empty: value is the placeholder ("Unassigned", "None").
    bool missing = false;

    bool operator==(const CardRow &o) const { return label == o.label && value == o.value && missing == o.missing; }
    bool operator!=(const CardRow &o) const { return !(*this == o); }
};

// The issue card above a Jira message or conversation.
struct IssueCard {
    // The key opens url in the browser (after the site check);
    // openTooltip is the link's tooltip.
    QString key;
    QString url;
    QString openTooltip;
    QString summary;
    // The pill's text (empty hides the pill), its accessible name and
    // colour.
    QString status;
    QString statusLabel;
    listjira::StatusStyle statusStyle = listjira::StatusStyle::Plain;
    // Assignee, Priority, Type and Reporter, in this order.
    QList<CardRow> rows;
    // An internal comment of a service-desk issue and its badge (empty
    // when not internal).
    bool internal = false;
    QString internalLabel;
    // The integration that posted the comment ("via Issue Sync") and the
    // badge of an edited comment; empty when not.
    QString via;
    QString edited;

    bool operator==(const IssueCard &o) const {
        return key == o.key && url == o.url && openTooltip == o.openTooltip && summary == o.summary
               && status == o.status && statusLabel == o.statusLabel && statusStyle == o.statusStyle
               && rows == o.rows && internal == o.internal && internalLabel == o.internalLabel && via == o.via
               && edited == o.edited;
    }
    bool operator!=(const IssueCard &o) const { return !(*this == o); }
};

// jira.IssueCard: the card of issue; item, when not null, is the message's
// part of it and adds the internal badge, via and edited.
IssueCard issueCard(const IssueInfo &issue, const MessageIssue *item, const Catalog &tr);

} // namespace conversation
} // namespace malachi
