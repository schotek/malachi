// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the row data of ui/internal/widget/message_row.go and of its
// projections in ui/internal/window (model.go, thread_model.go, folders.go).

#include "core/listrows.h"

#include "core/unified.h"

#include <QHash>

#include <algorithm>

namespace malachi {

namespace {

// The provider and the looks it gave (invitationLook), on the main
// thread. A list shows a few hundred rows; past this many looks the
// cache starts again rather than grow with every folder visited.
constexpr qsizetype MaxInvitationLooks = 4096;

InvitationLookProvider &lookProvider() {
    static InvitationLookProvider provider;
    return provider;
}

QHash<QString, InvitationLook> &lookCache() {
    static QHash<QString, InvitationLook> cache;
    return cache;
}

// What the look depends on (calendar.PillKind, SummaryTimeLine,
// conversation.InvitationReplyLine) and the snippet, as one key.
QString lookKey(const InvitationSummary &s, const QString &snippet) {
    const QChar sep(0x1f);
    return QStringList{s.method,
                       s.kind,
                       s.state,
                       s.start.isValid() ? s.start.toString(Qt::ISODateWithMs) : QString(),
                       s.end.isValid() ? s.end.toString(Qt::ISODateWithMs) : QString(),
                       s.startDate,
                       s.allDay ? QStringLiteral("1") : QString(),
                       s.replyResponse,
                       snippet}
        .join(sep);
}

} // namespace

void setInvitationLookProvider(InvitationLookProvider provider) {
    lookProvider() = std::move(provider);
    lookCache().clear();
}

void clearInvitationLooks() { lookCache().clear(); }

InvitationLook invitationLook(const std::optional<InvitationSummary> &invitation, const QString &snippet) {
    const InvitationLookProvider &provider = lookProvider();
    if (!invitation || !provider)
        return InvitationLook{QString(), QString(), false, snippet};
    QHash<QString, InvitationLook> &cache = lookCache();
    const QString key = lookKey(*invitation, snippet);
    const auto found = cache.constFind(key);
    if (found != cache.constEnd())
        return *found;
    if (cache.size() >= MaxInvitationLooks)
        cache.clear();
    const InvitationLook look = provider(*invitation, snippet);
    cache.insert(key, look);
    return look;
}

bool countsUnread(const MessageSummary &s) {
    return !s.hasFlag(flag::Seen) && !listjira::isEvent(s.issue);
}

bool matchesFilter(const MessageSummary &s, const QString &filter) {
    if (filter == QLatin1String(messagefilter::Unread))
        return !s.hasFlag(flag::Seen);
    if (filter == QLatin1String(messagefilter::Flagged))
        return s.hasFlag(flag::Flagged);
    return true;
}

bool isConversationRow(const ThreadSummary &t) {
    // Summed in 64 bits: the counts are the daemon's.
    return qint64(t.messageCount) + std::max(t.sentCount, 0) + std::max(t.draftCount, 0) >= 2;
}

QString draftBadge(const Catalog &tr) {
    // TRANSLATORS: a badge on a card of the user's unsent reply or comment in a conversation.
    return tr.c(QStringLiteral("conversation"), QStringLiteral("Draft"));
}

QString threadDraftBadge(const Catalog &tr, const ThreadSummary &t) {
    if (t.draftCount <= 0)
        return QString();
    return draftBadge(tr);
}

QString bulkTag(const Catalog &tr, const std::optional<BulkInfo> &bulk) {
    if (!bulk)
        return QString();
    if (bulk->kind == QLatin1String("newsletter"))
        return tr.c(QStringLiteral("message tag"), QStringLiteral("Bulk"));
    if (bulk->kind == QLatin1String("list")) {
        // TRANSLATORS: tag of a message from a discussion mailing list
        return tr.c(QStringLiteral("message tag"), QStringLiteral("Mailing List"));
    }
    if (bulk->kind == QLatin1String("automated")) {
        // TRANSLATORS: tag of a machine-sent message (receipt, ticket)
        return tr.c(QStringLiteral("message tag"), QStringLiteral("Automated"));
    }
    return QString();
}

QString folderTitle(const Catalog &tr, const Folder &f) {
    if (f.id == QLatin1String(unified::KeyFolder))
        return unified::title(tr);
    const QString context = QStringLiteral("folder");
    switch (f.role) {
    case FolderRole::Inbox:
        return tr.c(context, QStringLiteral("Inbox"));
    case FolderRole::Drafts:
        return tr.c(context, QStringLiteral("Drafts"));
    case FolderRole::Sent:
        return tr.c(context, QStringLiteral("Sent"));
    case FolderRole::Trash:
        return tr.c(context, QStringLiteral("Trash"));
    case FolderRole::Junk:
        return tr.c(context, QStringLiteral("Junk"));
    case FolderRole::Archive:
        return tr.c(context, QStringLiteral("Archive"));
    case FolderRole::All:
        return tr.c(context, QStringLiteral("All Mail"));
    case FolderRole::Outbox:
        return tr.c(context, QStringLiteral("Outbox"));
    case FolderRole::None:
    case FolderRole::Unknown:
        break;
    }
    const QString view = listjira::virtualFolderTitle(tr, f.virtualFolder);
    if (!view.isEmpty())
        return view;
    return f.name;
}

QString folderCountsText(const Catalog &tr, const Folder &f) {
    if (f.total <= 0)
        return QString();
    if (f.role == FolderRole::Outbox || f.unread <= 0) {
        // TRANSLATORS: subtitle of the message list; %d is the number of
        // messages in the folder.
        return tr.n(QStringLiteral("%d message"), QStringLiteral("%d messages"), f.total);
    }
    // TRANSLATORS: subtitle of the message list, e.g. "12 unread of 1234";
    // the first %d is the number of unread messages (the plural follows
    // it), the second the number of all messages in the folder.
    return tr.n(QStringLiteral("%d unread of %d"), QStringLiteral("%d unread of %d"), f.unread,
                QVariantList{f.unread, f.total});
}

QString taskPill(const Catalog &tr) {
    // TRANSLATORS: the pill in the message list of a message that has an
    // open task.
    return tr.c(QStringLiteral("message list"), QStringLiteral("Task"));
}

RowMessage summaryMessage(const Catalog &tr, const MessageSummary &s) {
    RowMessage m;
    m.from = s.from;
    m.subject = s.subject;
    m.snippet = s.snippet;
    m.date = s.date;
    m.unread = !s.hasFlag(flag::Seen);
    m.flagged = s.hasFlag(flag::Flagged);
    m.hasAttachments = s.hasAttachments;
    m.issue = listjira::rowIssue(tr, s);
    m.tag = bulkTag(tr, s.bulk);
    m.invitation = s.invitation;
    m.crmSaved = s.crmSaved;
    m.signature = s.signature;
    if (s.hasTask)
        m.task = taskPill(tr);
    if (m.issue)
        m.unread = m.issue->unread;
    // model.go summaryMessage: invitationPreview(s, s.Snippet), the pill of
    // calendar.InvitationPillOf, which a row of an issue does not show
    // (message_row.go applyInvitation).
    const InvitationLook look = invitationLook(s.invitation, s.snippet);
    m.snippet = look.preview;
    if (!m.issue) {
        m.invitationKind = look.kind;
        m.invitationPill = look.title;
        m.invitationStrike = look.strike;
    }
    return m;
}

RowThread summaryThread(const Catalog &tr, const ThreadSummary &t, bool expanded, bool loading) {
    RowThread r;
    r.issue = listjira::threadRowIssue(tr, t);
    r.tag = bulkTag(tr, t.latest.bulk);
    r.participants = t.participants;
    r.subject = t.subject;
    r.snippet = t.snippet;
    r.date = t.latestDate;
    r.count = t.messageCount;
    r.unread = t.unreadCount;
    r.flagged = t.hasFlag(flag::Flagged);
    r.hasAttachments = t.hasAttachments;
    r.expanded = expanded;
    r.loading = loading;
    r.draft = threadDraftBadge(tr, t);
    if (t.taskCount > 0)
        r.task = taskPill(tr);
    r.invitation = t.latest.invitation;
    r.signature = t.latest.signature;
    // thread_model.go summaryThread: invitationPreview(t.Latest, t.Snippet)
    // and the newest member's pill, none on a conversation of an issue.
    const InvitationLook look = invitationLook(t.latest.invitation, t.snippet);
    r.snippet = look.preview;
    if (!r.issue) {
        r.invitationKind = look.kind;
        r.invitationPill = look.title;
        r.invitationStrike = look.strike;
    }
    return r;
}

} // namespace malachi
