// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversation.h"

#include "core/jiratexts.h"
#include "core/listjira.h"

#include <QSet>

#include <algorithm>

namespace malachi {
namespace conversation {

namespace {

// before orders members oldest first: by date, then by id (thread.get's
// order).
bool before(const MessageSummary &a, const MessageSummary &b) {
    if (a.date != b.date)
        return a.date < b.date;
    return a.id < b.id;
}

// members without empty and repeated ids (the first kept), oldest first by
// (date, id).
QList<MessageSummary> sortedUnique(const QList<MessageSummary> &members) {
    QSet<QString> seen;
    QList<MessageSummary> out;
    out.reserve(members.size());
    for (const MessageSummary &s : members) {
        if (s.id.isEmpty() || seen.contains(s.id))
            continue;
        seen.insert(s.id);
        out.append(s);
    }
    std::stable_sort(out.begin(), out.end(), before);
    return out;
}

// The row that says n older members are left out.
Item truncatedItem(int n, const Catalog &tr) {
    Item it;
    it.kind = ItemKind::Truncated;
    // TRANSLATORS: at the top of a conversation in the reading pane; only its newest messages are shown.
    it.text = tr.n(QStringLiteral("%d earlier message is not shown"), QStringLiteral("%d earlier messages are not shown"),
                   n);
    return it;
}

// The compact row of an answer to an invitation: unlike an issue's event
// it keeps its unread mark.
Item invitationReplyItem(Item it, const Catalog &tr) {
    const QString line = invitationReplyLine(it.message.invitation->replyResponse, tr);
    it.kind = ItemKind::Event;
    it.eventLines = {line};
    it.eventText = line;
    it.unread = !it.message.isSeen();
    return it;
}

// The item of member s of an account's conversation; false for an event
// without a change this client knows.
bool memberItem(const MessageSummary &s, const Account &account, const Catalog &tr, Item *out) {
    Item it;
    it.kind = ItemKind::Message;
    it.message = s;
    it.sender = sender(s.from);
    it.mine = mine(s, account);
    if (listjira::isEvent(s.issue)) {
        const QStringList lines = listjira::eventLines(tr, s.issue->changes);
        if (lines.isEmpty())
            return false;
        it.kind = ItemKind::Event;
        it.eventLines = lines;
        it.eventText = listjira::eventText(tr, s.issue->changes);
        *out = it;
        return true;
    }
    if (isInvitationReply(s)) {
        *out = invitationReplyItem(it, tr);
        return true;
    }
    it.unread = !s.isSeen();
    if (s.issue) {
        const IssueCard c = issueCard(*s.issue, &*s.issue, tr);
        it.internal = c.internal;
        it.internalLabel = c.internalLabel;
        it.via = c.via;
        it.edited = c.edited;
    }
    *out = it;
    return true;
}

// The sent cards put among the member items (oldest first) by (date, id).
QList<Item> withSent(const QList<Item> &items, const QList<MessageSummary> &sent, const QList<MessageSummary> &members,
                     bool cut, const Account &account, const Catalog &tr) {
    if (sent.isEmpty())
        return items;
    QSet<QString> taken;
    for (const MessageSummary &s : members)
        taken.insert(s.id);
    QList<MessageSummary> list;
    for (const MessageSummary &s : sortedUnique(sent)) {
        if (!taken.contains(s.id) && !listjira::isEvent(s.issue))
            list.append(s);
    }
    if (list.size() > MaxThreadMessages)
        list = list.mid(list.size() - MaxThreadMessages);
    QList<Item> out;
    out.reserve(items.size() + list.size());
    qsizetype i = 0;
    for (const MessageSummary &s : list) {
        if (cut && !items.isEmpty() && before(s, items.first().message))
            continue;
        while (i < items.size() && before(items.at(i).message, s))
            out.append(items.at(i++));
        Item it;
        memberItem(s, account, tr, &it);
        it.sent = true;
        it.unread = false;
        out.append(it);
    }
    for (; i < items.size(); ++i)
        out.append(items.at(i));
    return out;
}

// The unread message cards (and answers to an invitation) that are neither
// queued in the outbox nor sent cards, in the order of items.
QStringList markReadOf(const QList<Item> &items) {
    QStringList out;
    for (const Item &it : items) {
        const bool reply = it.kind == ItemKind::Event && isInvitationReply(it.message);
        if ((it.kind != ItemKind::Message && !reply) || it.message.outbox || it.sent || !it.unread)
            continue;
        out.append(it.message.id);
    }
    return out;
}

// m completed from its member and sent items, oldest first.
Model assemble(const Model &m, const QList<Item> &items, const std::optional<IssueCard> &card, const Catalog &tr) {
    Model out;
    out.thread = m.thread;
    out.earlier = m.earlier;
    out.scrollTo = -1;
    if (std::none_of(items.begin(), items.end(), [](const Item &it) { return !it.sent; }))
        return out;
    if (out.earlier > 0)
        out.items.append(truncatedItem(out.earlier, tr));
    out.items.append(items);
    out.issue = card;
    out.markRead = markReadOf(out.items);
    out.scrollTo = int(out.items.size()) - 1;
    return out;
}

} // namespace

int Model::index(const QString &id) const {
    if (id.isEmpty())
        return -1;
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (items.at(i).kind != ItemKind::Truncated && items.at(i).message.id == id)
            return int(i);
    }
    return -1;
}

bool isConversationRow(const ThreadSummary &t) {
    return t.messageCount + std::max(t.sentCount, 0) + std::max(t.draftCount, 0) >= 2;
}

Model build(const ThreadSummary &thread, const QList<MessageSummary> &members, const QList<MessageSummary> &sent,
            const Account &account, const Catalog &tr) {
    Model m;
    m.thread = thread.id;
    const QList<MessageSummary> list = sortedUnique(members);
    QList<MessageSummary> shown = list;
    if (shown.size() > MaxThreadMessages)
        shown = shown.mid(shown.size() - MaxThreadMessages);
    m.earlier = std::max(thread.messageCount, int(list.size())) - int(shown.size());
    QList<Item> items;
    items.reserve(shown.size());
    for (const MessageSummary &s : shown) {
        Item it;
        if (memberItem(s, account, tr, &it))
            items.append(it);
    }
    if (items.isEmpty()) {
        Model empty;
        empty.thread = thread.id;
        return empty;
    }
    items = withSent(items, sent, list, m.earlier > 0, account, tr);
    std::optional<IssueInfo> info = thread.issue;
    for (qsizetype i = shown.size() - 1; !info && i >= 0; --i) {
        if (shown.at(i).issue)
            info = static_cast<const IssueInfo &>(*shown.at(i).issue);
    }
    std::optional<IssueCard> card;
    if (info)
        card = issueCard(*info, nullptr, tr);
    return assemble(m, items, card, tr);
}

Model merge(const Model &m, const MessageSummary &arrived, const Account &account, const Catalog &tr) {
    if (arrived.id.isEmpty() || (!m.thread.isEmpty() && !arrived.threadId.isEmpty() && arrived.threadId != m.thread))
        return m;
    QList<Item> items;
    items.reserve(m.items.size() + 1);
    for (const Item &it : m.items) {
        if (it.kind != ItemKind::Truncated && it.message.id != arrived.id)
            items.append(it);
    }
    Item it;
    if (memberItem(arrived, account, tr, &it)) {
        qsizetype at = items.size();
        for (qsizetype i = 0; i < items.size(); ++i) {
            if (before(arrived, items.at(i).message)) {
                at = i;
                break;
            }
        }
        items.insert(at, it);
    }
    std::optional<IssueCard> card = m.issue;
    if (arrived.issue)
        card = issueCard(*arrived.issue, nullptr, tr);
    return assemble(m, items, card, tr);
}

Model mergeSent(const Model &m, const MessageSummary &arrived, const Account &account, const Catalog &tr) {
    if (arrived.id.isEmpty() || (!m.thread.isEmpty() && !arrived.threadId.isEmpty() && arrived.threadId != m.thread))
        return m;
    const int at = m.index(arrived.id);
    if (at >= 0 && !m.items.at(at).sent)
        return m;
    QList<Item> members;
    QList<MessageSummary> sent;
    for (const Item &it : m.items) {
        if (it.kind == ItemKind::Truncated || it.message.id == arrived.id)
            continue;
        if (it.sent)
            sent.append(it.message);
        else
            members.append(it);
    }
    if (members.isEmpty())
        return m;
    sent.append(arrived);
    QList<MessageSummary> shown;
    shown.reserve(members.size());
    for (const Item &it : members)
        shown.append(it.message);
    const QList<Item> items = withSent(members, sent, shown, m.earlier > 0, account, tr);
    return assemble(m, items, m.issue, tr);
}

Model remove(const Model &m, const QString &id) {
    const int at = m.index(id);
    if (at < 0)
        return m;
    QList<Item> items;
    items.reserve(m.items.size() - 1);
    int members = 0;
    for (qsizetype i = 0; i < m.items.size(); ++i) {
        if (i == at)
            continue;
        const Item &it = m.items.at(i);
        items.append(it);
        if (it.kind != ItemKind::Truncated && !it.sent)
            ++members;
    }
    if (members == 0) {
        Model empty;
        empty.thread = m.thread;
        empty.earlier = m.earlier;
        return empty;
    }
    Model out = m;
    out.items = items;
    out.markRead = markReadOf(items);
    out.scrollTo = int(items.size()) - 1;
    return out;
}

bool isInvitationReply(const MessageSummary &s) {
    return s.invitation && s.invitation->method == QLatin1String("reply");
}

QString invitationReplyLine(const QString &response, const Catalog &tr) {
    if (response == QLatin1String("accepted"))
        // TRANSLATORS: a row of a conversation: someone (named beside it) accepted the invitation.
        return tr.t(QStringLiteral("Invitation accepted"));
    if (response == QLatin1String("tentative"))
        // TRANSLATORS: a row of a conversation: someone (named beside it) answered the invitation with Maybe.
        return tr.t(QStringLiteral("Invitation tentatively accepted"));
    if (response == QLatin1String("declined"))
        // TRANSLATORS: a row of a conversation: someone (named beside it) declined the invitation.
        return tr.t(QStringLiteral("Invitation declined"));
    // TRANSLATORS: a row of a conversation: someone (named beside it) answered the invitation, the answer none of the usual three.
    return tr.t(QStringLiteral("Replied to the invitation"));
}

capabilities::Actions cardActions(const Account &account, const MessageSummary &m, bool composeAccount) {
    if (listjira::isEvent(m.issue) || isInvitationReply(m))
        return capabilities::Actions();
    capabilities::Situation s;
    s.account = account;
    s.selected = true;
    s.outbox = m.outbox.has_value();
    s.composeAccount = composeAccount;
    const capabilities::Actions a = capabilities::available(s);
    capabilities::Actions out;
    out.reply = a.reply;
    out.replyAll = a.replyAll;
    out.forward = a.forward;
    out.comment = a.comment;
    return out;
}

bool mine(const MessageSummary &s, const Account &account) {
    if (s.issue)
        return s.issue->mine && s.issue->via.isEmpty();
    if (s.from.isEmpty())
        return false;
    const QString own = account.config.email.trimmed();
    const QString from = s.from.first().address.trimmed();
    return !own.isEmpty() && !from.isEmpty() && own.toCaseFolded() == from.toCaseFolded();
}

QString sender(const QList<Address> &from) {
    for (const Address &a : from) {
        const QString name = jira::clean(a.name);
        if (!name.isEmpty())
            return name;
        const QString addr = jira::clean(a.address);
        if (!addr.isEmpty())
            return addr;
    }
    return QString();
}

namespace {

bool sameError(const std::optional<ApiError> &a, const std::optional<ApiError> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a || (a->code == b->code && a->message == b->message && a->data == b->data);
}

bool sameOutbox(const std::optional<OutboxInfo> &a, const std::optional<OutboxInfo> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a
           || (a->state == b->state && a->stateName == b->stateName && a->attempts == b->attempts
               && a->nextAttemptAt == b->nextAttemptAt && sameError(a->error, b->error));
}

bool sameInfo(const IssueInfo &a, const IssueInfo &b) {
    return a.key == b.key && a.url == b.url && a.summary == b.summary && a.status == b.status
           && a.statusCategory == b.statusCategory && a.statusCategoryName == b.statusCategoryName && a.type == b.type
           && a.priority == b.priority && a.assignee == b.assignee && a.reporter == b.reporter
           && a.assignedToMe == b.assignedToMe && a.watching == b.watching
           && a.commentVisibilities == b.commentVisibilities;
}

bool sameChanges(const QList<IssueChange> &a, const QList<IssueChange> &b) {
    if (a.size() != b.size())
        return false;
    for (int i = 0; i < a.size(); ++i) {
        if (a.at(i).field != b.at(i).field || a.at(i).from != b.at(i).from || a.at(i).to != b.at(i).to)
            return false;
    }
    return true;
}

bool sameIssue(const std::optional<MessageIssue> &a, const std::optional<MessageIssue> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a
           || (sameInfo(*a, *b) && a->item == b->item && a->itemName == b->itemName && a->visibility == b->visibility
               && sameChanges(a->changes, b->changes) && a->via == b->via && a->edited == b->edited
               && a->mine == b->mine);
}

bool sameBulk(const std::optional<BulkInfo> &a, const std::optional<BulkInfo> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a || (a->kind == b->kind && a->listId == b->listId && a->domain == b->domain);
}

bool sameInvitation(const std::optional<InvitationSummary> &a, const std::optional<InvitationSummary> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a
           || (a->method == b->method && a->kind == b->kind && a->state == b->state && a->title == b->title
               && a->start == b->start && a->end == b->end && a->startDate == b->startDate && a->allDay == b->allDay
               && a->organizer == b->organizer && a->replyFrom == b->replyFrom
               && a->replyResponse == b->replyResponse && a->ownEvent == b->ownEvent);
}

bool sameSignature(const std::optional<MessageSignature> &a, const std::optional<MessageSignature> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a || (a->kind == b->kind && a->status == b->status);
}

bool sameItem(const Item &a, const Item &b) {
    return a.kind == b.kind && sameSummary(a.message, b.message) && a.sender == b.sender && a.unread == b.unread
           && a.sent == b.sent && a.mine == b.mine && a.internal == b.internal && a.internalLabel == b.internalLabel
           && a.via == b.via && a.edited == b.edited && a.eventLines == b.eventLines && a.eventText == b.eventText
           && a.text == b.text;
}

} // namespace

bool sameSummary(const MessageSummary &a, const MessageSummary &b) {
    return a.id == b.id && a.accountId == b.accountId && a.folderId == b.folderId && a.threadId == b.threadId
           && a.from == b.from && a.to == b.to && a.subject == b.subject && a.date == b.date
           && a.snippet == b.snippet && a.flags == b.flags && a.hasAttachments == b.hasAttachments
           && a.size == b.size && sameOutbox(a.outbox, b.outbox) && sameIssue(a.issue, b.issue)
           && sameBulk(a.bulk, b.bulk) && sameInvitation(a.invitation, b.invitation) && a.crmSaved == b.crmSaved
           && sameSignature(a.signature, b.signature);
}

bool sameModel(const Model &a, const Model &b) {
    if (a.thread != b.thread || a.earlier != b.earlier || a.markRead != b.markRead || a.scrollTo != b.scrollTo
        || !(a.issue == b.issue) || a.items.size() != b.items.size())
        return false;
    for (int i = 0; i < a.items.size(); ++i) {
        if (!sameItem(a.items.at(i), b.items.at(i)))
            return false;
    }
    return true;
}

} // namespace conversation
} // namespace malachi
