// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of what the message list needs of ui/internal/jira (jira.go:
// StyleOf, IsJira, AlwaysThreaded, VirtualFolderTitle, IsInternal,
// InternalLabel, IsEvent, EventLines, EventText, IssueRow, RowIssue,
// ThreadRowIssue). Swift:
// macos/Sources/MalachiCore/Jira.
//
// A message of an issue-tracker account carries its issue
// (MessageSummary::issue); a row of the list shows the issue's key,
// summary and status, the badge of an internal comment, and for an event
// (a status or assignee change) the changes instead of the preview. Every
// string of an issue is the site's: it is cleaned (jira::clean:
// no control or format characters, one line, 512 bytes at most) and shown
// as plain text.
//
// The rest of that package is elsewhere, each function once: the issue
// card of jira.go in core/conversationissuecard.h, its other texts and
// rules (Clean, deployment names, site host, account label, virtual folder
// rank and icon, sign-in banner, IsIssueURL) in core/jiratexts.h,
// transitions.go (CanTransition and the Change Status menu) in
// core/jiratransitions.h, compose.go in core/composerules.h and
// core/jiratexts.h, wizard.go in core/jirawizard.h, settings.go in
// core/jirasettings.h.
#pragma once

#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/catalog.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {
namespace listjira {

// api.IssueField names (IssueChange::field) this client knows.
inline constexpr char FieldStatus[] = "status";
inline constexpr char FieldAssignee[] = "assignee";
// api.CommentVisibility of an internal comment (MessageIssue::visibility).
inline constexpr char VisibilityInternal[] = "internal";

// How a status pill is coloured, by the status's category (grey, blue,
// green; Plain has no colour).
enum class StatusStyle { Plain, Todo, InProgress, Done };

// The style of a status category; None (an unknown or empty category: the
// enumeration is open) is Plain.
StatusStyle styleOf(IssueStatusCategory category);
// The GTK style class of a style, the value of Go's StatusStyle:
// "status-todo", "status-in-progress", "status-done", "" for Plain.
QString styleName(StatusStyle style);

// An account of kind jira.
bool isJira(const Account &account);
// An account whose folders are always listed as conversations
// (thread.list), whatever the "group by conversation" setting: a Jira
// issue is one thread.
bool alwaysThreaded(const Account &account);

// The localised name of a fixed view of a Jira account; empty for no view
// or one this client does not know (show the folder's name then).
QString virtualFolderTitle(const Catalog &tr, VirtualFolder view);

// An internal comment of a service-desk issue. Null: false.
bool isInternal(const MessageIssue *item);
// The badge of an internal comment.
QString internalLabel(const Catalog &tr);
// A message that stands for status or assignee changes. Null: false.
bool isEvent(const MessageIssue *item);
inline bool isEvent(const std::optional<MessageIssue> &item) {
    return item && isEvent(&*item);
}

// The sentences of an event message, one per change it knows ("Status: To
// Do → In Progress"); a change of a field this client does not know is
// skipped. An empty side is "Unassigned" for the assignee and "—"
// otherwise.
QStringList eventLines(const Catalog &tr, const QList<IssueChange> &changes);
// eventLines on one line, for the message list; empty without any.
QString eventText(const Catalog &tr, const QList<IssueChange> &changes);

// What a message list row shows of an issue.
struct IssueRow {
    QString key;
    QString summary;
    QString status;
    StatusStyle statusStyle = StatusStyle::Plain;
    // An internal comment, and its badge (empty when not internal).
    bool internal = false;
    QString internalLabel;
    // An event row (for a conversation: its latest member is one):
    // eventText replaces the preview, and the row has the secondary style.
    bool event = false;
    QString eventText;
    // Whether the row shows as unread. An event never does, whatever its
    // flags.
    bool unread = false;

    bool operator==(const IssueRow &o) const {
        return key == o.key && summary == o.summary && status == o.status && statusStyle == o.statusStyle
               && internal == o.internal && internalLabel == o.internalLabel && event == o.event
               && eventText == o.eventText && unread == o.unread;
    }
    bool operator!=(const IssueRow &o) const { return !(*this == o); }
};

// The issue part of a message row; none for a message of a mail account.
std::optional<IssueRow> rowIssue(const Catalog &tr, const MessageSummary &s);
// The issue part of a conversation row: the thread's issue (falling back
// to its latest member's), and the badge or the event text of its latest
// member. None for a conversation of a mail account.
std::optional<IssueRow> threadRowIssue(const Catalog &tr, const ThreadSummary &t);

} // namespace listjira
} // namespace malachi
