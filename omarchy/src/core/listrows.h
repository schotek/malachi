// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the data of a message list row: ui/internal/widget/message_row.go
// (Message, Thread; the widget itself is GTK's and is not ported), the
// projections of ui/internal/window/model.go (summaryMessage, hasFlag,
// countsUnread, matchesFilter) and thread_model.go (summaryThread,
// threadDraftBadge), folders.go (folderTitle, folderCountsText), and what
// they use of ui/internal/conversation (IsConversationRow, DraftBadge) and
// ui/internal/bulkmail (Tag).
//
// RowMessage and RowThread are plain values a QAbstractListModel exposes
// later. Every string in them is a sender's or a server's: plain text
// only, never markup; the matched words of a search excerpt are ranges
// (RowMessage::highlightRanges), never tags.
//
// The invitation pill, the struck subject of a cancellation and the
// invitation's preview line (widget/message_row.go applyInvitation,
// model.go invitationPreview) are the calendar's: the GTK client's Go code
// decides them through the calendar bridge (omarchy/gobridge
// listinvitation.go), which the application installs as the provider of
// invitationLook; core does not link the bridge, and without a provider a
// row has no pill and its own snippet.
//
// Not ported, because their packages are not: the eWay-CRM pill's texts
// (ui/internal/crm) and the signature icon (ui/internal/signature). The
// row keeps the API's own values of them (crmSaved, signature) so that a
// caller can fill those in.
#pragma once

#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/listformat.h"
#include "core/listjira.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace malachi {

// What a list row shows of its message's invitation (gobridge ListLook):
// kind "invitation", "update", "cancelled" or "reply" (the pill's colour),
// "" for none; title the pill's text ("" hides it); strike: the subject is
// struck through (a cancellation); preview the row's preview line (the
// event's time, a reply's answer, else the snippet it was given).
struct InvitationLook {
    QString kind;
    QString title;
    bool strike = false;
    QString preview;

    bool operator==(const InvitationLook &o) const {
        return kind == o.kind && title == o.title && strike == o.strike && preview == o.preview;
    }
};

// The calendar's answer for an invitation and a row's own snippet.
using InvitationLookProvider = std::function<InvitationLook(const InvitationSummary &, const QString &snippet)>;

// Installs the provider (an empty one removes it) and forgets the looks
// it gave; the application sets it once.
void setInvitationLookProvider(InvitationLookProvider provider);
// Forgets the looks given so far: their texts are in the old language
// (the application calls it on a language change, before the rows are
// shown again).
void clearInvitationLooks();
// The look of a row whose message carries invitation and whose own
// preview is snippet: none and snippet without an invitation or a
// provider. Each answer is kept, by what decides it, so that a model's
// data() does not ask the calendar again for every role.
InvitationLook invitationLook(const std::optional<InvitationSummary> &invitation, const QString &snippet);

// model.go hasFlag.
inline bool hasFlag(const QStringList &flags, const char *name) {
    return flags.contains(QLatin1String(name));
}
inline bool hasFlag(const QStringList &flags, const QString &name) {
    return flags.contains(name);
}

// Whether a notified message raises its conversation's unread count: an
// unseen message that is not an event of an issue (the daemon stores
// events seen; this holds even when one arrives unseen).
bool countsUnread(const MessageSummary &s);

// Whether s belongs in a list shown under filter (a name of messagefilter;
// empty or unknown is all). It mirrors what the backend selects, and is
// used for the one message the client adds without asking
// (notify.newMessage). A row already on screen is left alone when a flag
// change makes it stop matching; the next load applies the filter again.
bool matchesFilter(const MessageSummary &s, const QString &filter);

// conversation.IsConversationRow: a listed conversation whose selection
// shows the whole conversation: two or more messages, the members in the
// folder, the user's replies in Sent it lacks (sentCount) and the user's
// unsent replies to it (draftCount) together. Negative counts are zero.
bool isConversationRow(const ThreadSummary &t);

// conversation.DraftBadge: the badge of the user's unsent reply.
QString draftBadge(const Catalog &tr);
// The Draft badge of a conversation row with the user's unsent reply
// (draftCount > 0), empty without.
QString threadDraftBadge(const Catalog &tr, const ThreadSummary &t);

// tasks.TaskPill (ui/internal/tasks/text.go): the pill of a message with
// an open linked task (MessageSummary.hasTask) or of a conversation with
// one (ThreadSummary.taskCount > 0); docs/plans/tasks.md U19.
QString taskPill(const Catalog &tr);

// bulkmail.Tag: the neutral pill next to a message's subject: "Bulk",
// "Mailing List", "Automated"; empty for personal mail and for a kind
// this client does not know.
QString bulkTag(const Catalog &tr, const std::optional<BulkInfo> &bulk);

// The display name of a folder: the localised name for the All Inboxes
// item, a role folder (whatever the server calls it) and a fixed view of a
// Jira account, the server's name otherwise.
QString folderTitle(const Catalog &tr, const Folder &f);

// The subtitle under the list title: the folder's unread and total
// counts. An empty folder has none, and a folder with nothing unread, or
// the outbox, only its total.
QString folderCountsText(const Catalog &tr, const Folder &f);

// What a message row displays (widget.Message): a projection of a
// MessageSummary. A search result adds where it lies (origin, with the
// full path and account as originTooltip) and the matched words of snippet
// (highlights).
struct RowMessage {
    QList<Address> from;
    QString subject;
    QString snippet;
    QDateTime date;
    bool unread = false;
    bool flagged = false;
    bool hasAttachments = false;

    QString origin;
    QString originTooltip;
    // Byte ranges into the UTF-8 of snippet, as the daemon sent them
    // (unchecked); highlightRanges() is what a view applies.
    QList<MatchRange> highlights;

    // The issue of a message of a Jira account; none for mail.
    std::optional<listjira::IssueRow> issue;
    // The pill of a bulk message (bulkTag); empty for personal mail.
    QString tag;
    // The invitation's pill (invitationLook: its kind and text, "" none;
    // none on a row of an issue, as message_row.go applyInvitation) and
    // the cancellation's struck subject; snippet is then the look's
    // preview.
    QString invitationKind;
    QString invitationPill;
    bool invitationStrike = false;
    // The pill of a message with an open linked task (taskPill), "" none.
    QString task;

    // The API's values: the invitation the look was made of, and the two
    // not projected (see the head of this file).
    std::optional<InvitationSummary> invitation;
    bool crmSaved = false;
    std::optional<MessageSignature> signature;

    // highlights checked and converted to UTF-16 ranges of snippet
    // (listformat::highlightRanges): what to show bold.
    QList<listformat::Utf16Range> highlightRanges() const { return listformat::highlightRanges(snippet, highlights); }
};

// What a conversation row displays (widget.Thread): a projection of a
// ThreadSummary over the members of the listed folder.
struct RowThread {
    QList<Address> participants; // newest first, as the daemon sent them
    QString subject;
    QString snippet;
    QDateTime date;
    int count = 0; // members in the folder
    int unread = 0;
    bool flagged = false;
    bool hasAttachments = false;
    bool expanded = false;
    bool loading = false; // unfolded, members not answered yet

    // The issue of a conversation of a Jira account, and the change its
    // latest member stands for when that is an event; none for mail.
    std::optional<listjira::IssueRow> issue;
    // The tag of the latest member (bulkTag).
    QString tag;
    // The badge of a conversation with the user's unsent reply; empty
    // hides it.
    QString draft;
    // The pill of a conversation with an open linked task (taskPill), ""
    // none.
    QString task;
    // The newest member's invitation pill (as RowMessage; thread_model.go
    // summaryThread: calendar.InvitationPillOf(t.Latest)); snippet is the
    // look's preview of the conversation's snippet.
    QString invitationKind;
    QString invitationPill;
    bool invitationStrike = false;

    // The newest member's values.
    std::optional<InvitationSummary> invitation;
    std::optional<MessageSignature> signature;
};

// Projects a list summary onto what a row displays. A message of a Jira
// account adds its issue, and an event of an issue is never unread,
// whatever its flags.
RowMessage summaryMessage(const Catalog &tr, const MessageSummary &s);

// Projects a conversation onto what its row displays; a conversation of a
// Jira account is one issue.
RowThread summaryThread(const Catalog &tr, const ThreadSummary &t, bool expanded, bool loading);

} // namespace malachi
