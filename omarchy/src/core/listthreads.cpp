// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/thread_model.go: the grouped message list.
// The daemon computes the conversations and their aggregates; what happens
// here is bookkeeping between two loads.

#include "core/liststate.h"

#include <algorithm>
#include <limits>

namespace malachi {

namespace {

// Go's time.Time.Before with the zero time for an absent date: an invalid
// date is before every valid one and not before another invalid one.
bool before(const QDateTime &a, const QDateTime &b) {
    if (!a.isValid())
        return b.isValid();
    if (!b.isValid())
        return false;
    return a < b;
}

bool sameDate(const QDateTime &a, const QDateTime &b) {
    return !before(a, b) && !before(b, a);
}

bool sameIssue(const std::optional<IssueInfo> &a, const std::optional<IssueInfo> &b) {
    if (a.has_value() != b.has_value())
        return false;
    if (!a)
        return true;
    return a->key == b->key && a->url == b->url && a->summary == b->summary && a->status == b->status
           && a->statusCategory == b->statusCategory && a->statusCategoryName == b->statusCategoryName
           && a->type == b->type && a->priority == b->priority && a->assignee == b->assignee
           && a->reporter == b->reporter && a->assignedToMe == b->assignedToMe && a->watching == b->watching
           && a->commentVisibilities == b->commentVisibilities;
}

std::optional<IssueInfo> issueOf(const MessageSummary &s) {
    if (!s.issue)
        return std::nullopt;
    return static_cast<const IssueInfo &>(*s.issue);
}

} // namespace

bool rowShowsConversation(const ListRow &row) {
    return row.thread && !row.member;
}

QStringList applyFlagChange(const QStringList &flags, const QStringList &set, const QStringList &clear,
                            bool *changed) {
    bool did = false;
    QStringList out;
    out.reserve(flags.size() + set.size());
    for (const QString &f : flags) {
        if (clear.contains(f) && !set.contains(f)) {
            did = true;
            continue;
        }
        out.append(f);
    }
    for (const QString &f : set) {
        if (!out.contains(f)) {
            out.append(f);
            did = true;
        }
    }
    if (changed)
        *changed = did;
    return out;
}

QStringList unionFlags(const QStringList &a, const QStringList &b) {
    QStringList out = a;
    for (const QString &f : b) {
        if (!out.contains(f))
            out.append(f);
    }
    return out;
}

void insertByDate(QList<MessageSummary> *list, const MessageSummary &s) {
    qsizetype at = list->size();
    for (qsizetype i = 0; i < list->size(); i++) {
        if (before(s.date, list->at(i).date)) {
            at = i;
            break;
        }
    }
    list->insert(at, s);
}

QList<Address> frontParticipants(const QList<Address> &list, const QList<Address> &from) {
    QList<Address> out;
    QSet<QString> seen;
    const auto take = [&](const Address &a) {
        if (out.size() >= MaxThreadParticipants)
            return;
        QString key = a.address.trimmed().toLower();
        if (key.isEmpty()) {
            const QString name = a.name.trimmed().toLower();
            if (name.isEmpty())
                return;
            key = QLatin1String("name:") + name;
        }
        if (seen.contains(key))
            return;
        seen.insert(key);
        out.append(a);
    };
    for (const Address &a : from) {
        if (out.size() >= MaxThreadParticipants)
            break;
        take(a);
    }
    for (const Address &a : list) {
        if (out.size() >= MaxThreadParticipants)
            break;
        take(a);
    }
    return out;
}

ThreadMembers membersFromListing(const ThreadSummary &t) {
    ThreadMembers mem;
    mem.list.append(t.latest);
    mem.complete = t.messageCount <= 1 && t.sentCount <= 0 && t.draftCount <= 0;
    return mem;
}

bool sameShape(const ThreadSummary &a, const ThreadSummary &b) {
    return a.messageCount == b.messageCount && a.unreadCount == b.unreadCount
           && sameDate(a.latestDate, b.latestDate) && a.latest.id == b.latest.id && sameIssue(a.issue, b.issue)
           && a.sentCount == b.sentCount && a.draftCount == b.draftCount;
}

void ListState::setThreads(const QList<ThreadSummary> &in, const PageInfo &page) {
    const QList<ThreadSummary> list = keyThreads(in);
    QHash<QString, ThreadSummary> prevSummary;
    prevSummary.reserve(threads.size());
    for (const ThreadSummary &t : threads)
        prevSummary.insert(t.id, t);
    QHash<QString, ThreadMembers> prevMembers;
    prevMembers.swap(members);
    threads.clear();
    tindex.clear();
    threads.reserve(list.size());
    tindex.reserve(list.size());
    members.reserve(list.size());
    for (const ThreadSummary &t : list) {
        if (tindex.contains(t.id))
            continue;
        tindex.insert(t.id, int(threads.size()));
        threads.append(t);
        const auto prev = prevMembers.find(t.id);
        if (prev != prevMembers.end() && prev->complete && sameShape(prevSummary.value(t.id), t)) {
            // A thread.get of the list before (a refetch) answers into a
            // list that is gone: nothing is in flight for this one.
            prev->fetching = false;
            prev->again = false;
            members.insert(t.id, *prev);
        } else {
            members.insert(t.id, membersFromListing(t));
        }
    }
    nextCursor = page.nextCursor;
    total = page.total;
    listErr.reset();
    reindexMembers();
    rebuildRows();
}

void ListState::forgetMembers(const QString &tid) {
    const auto it = tindex.constFind(tid);
    if (it == tindex.constEnd())
        return;
    members.insert(tid, membersFromListing(threads.at(*it)));
    reindexMembers();
    rebuildRows();
}

int ListState::appendThreads(const QList<ThreadSummary> &in, const PageInfo &page) {
    const QList<ThreadSummary> list = keyThreads(in);
    int added = 0;
    for (const ThreadSummary &t : list) {
        if (tindex.contains(t.id))
            continue;
        tindex.insert(t.id, int(threads.size()));
        threads.append(t);
        members.insert(t.id, membersFromListing(t));
        added++;
    }
    nextCursor = page.nextCursor;
    total = page.total;
    reindexMembers();
    rebuildRows();
    return added;
}

void ListState::clearThreads() {
    threads.clear();
    tindex.clear();
    members.clear();
    memberOf.clear();
    expanded.clear();
    rows.clear();
    rowIdx.clear();
}

// The Go walks the members map, whose order is random; here the
// conversations go in list order, so a message id two conversations claim
// (which a well-behaved daemon never sends) belongs to the later one,
// every time.
void ListState::reindexMembers() {
    memberOf.clear();
    memberOf.reserve(threads.size());
    for (const ThreadSummary &t : std::as_const(threads)) {
        const auto mem = members.constFind(t.id);
        if (mem == members.constEnd())
            continue;
        for (const MessageSummary &s : mem->list)
            memberOf.insert(s.id, t.id);
    }
}

void ListState::setExpanded(const QString &tid, bool on) {
    if (on)
        expanded.insert(tid);
    else
        expanded.remove(tid);
    rebuildRows();
}

void ListState::setMembers(const QString &tid, const ThreadSummary &summary, const QList<MessageSummary> &list,
                           const QList<MessageSummary> &sent, const QJsonArray &drafts) {
    const auto it = tindex.constFind(tid);
    if (it == tindex.constEnd())
        return;
    if (list.isEmpty()) {
        dropThread(tid);
        rebuildRows();
        return;
    }
    ThreadSummary t = summary;
    t.id = tid; // the model's key (threadKey)
    threads[*it] = t;
    ThreadMembers mem;
    mem.list = list;
    mem.sent = sent;
    mem.drafts = drafts;
    mem.complete = true;
    members.insert(tid, mem);
    reindexMembers();
    rebuildRows();
}

void ListState::dropThread(const QString &tid) {
    const auto it = tindex.constFind(tid);
    if (it == tindex.constEnd())
        return;
    threads.removeAt(*it);
    members.remove(tid);
    expanded.remove(tid);
    reindexThreads();
    reindexMembers();
    if (total > 0)
        total--;
}

void ListState::reindexThreads() {
    tindex.clear();
    tindex.reserve(threads.size());
    for (int i = 0; i < threads.size(); i++)
        tindex.insert(threads.at(i).id, i);
}

void ListState::collapseLoading() {
    for (auto it = expanded.begin(); it != expanded.end();) {
        const ThreadMembers *mem = membersOf(*it);
        if (!mem || !mem->complete)
            it = expanded.erase(it);
        else
            ++it;
    }
    for (ThreadMembers &mem : members)
        mem.fetching = false;
    rebuildRows();
}

bool ListState::applyNewMessage(const MessageSummary &s, const QString &filter, const ListKey &selectedRow) {
    if (s.threadId.isEmpty())
        return false;
    if (memberOf.contains(s.id))
        return true;
    const QString tk = threadKey(s.accountId, s.threadId);
    const auto found = tindex.constFind(tk);
    if (found == tindex.constEnd()) {
        if (!matchesFilter(s, filter))
            return true;
        ThreadSummary t;
        t.id = tk;
        t.accountId = s.accountId;
        t.subject = s.subject;
        t.participants = s.from;
        t.messageCount = 1;
        t.latestDate = s.date;
        t.latest = s;
        t.snippet = s.snippet;
        t.flags = s.flags;
        t.hasAttachments = s.hasAttachments;
        t.folderIds = QStringList{s.folderId};
        if (countsUnread(s))
            t.unreadCount = 1;
        t.issue = issueOf(s);
        threads.prepend(t);
        ThreadMembers mem;
        mem.list.append(s);
        mem.complete = true;
        members.insert(t.id, mem);
        reindexThreads();
        reindexMembers();
        if (total >= 0 && total < std::numeric_limits<int>::max())
            total++;
        rebuildRows();
        return true;
    }
    const int i = *found;
    ThreadSummary t = threads.at(i);
    // The row the user is reading was this conversation's only message:
    // keep it as a member row rather than jumping to the reply.
    if (selectedRow.thread == t.id && !selectedRow.message.isEmpty() && t.messageCount <= 1)
        setExpanded(t.id, true);
    if (ThreadMembers *mem = membersOf(t.id)) {
        if (mem->list.isEmpty() || !before(s.date, mem->list.constLast().date))
            mem->list.append(s);
        else
            insertByDate(&mem->list, s);
    }
    memberOf.insert(s.id, t.id);
    if (t.messageCount < std::numeric_limits<int>::max())
        t.messageCount++;
    if (countsUnread(s) && t.unreadCount < std::numeric_limits<int>::max())
        t.unreadCount++;
    // A message of an issue brings the issue as it is now: its status may
    // have moved.
    if (s.issue)
        t.issue = issueOf(s);
    if (!before(s.date, t.latestDate)) {
        t.latestDate = s.date;
        t.latest = s;
        t.snippet = s.snippet;
    }
    t.flags = unionFlags(t.flags, s.flags);
    t.hasAttachments = t.hasAttachments || s.hasAttachments;
    t.participants = frontParticipants(t.participants, s.from);
    // To the top.
    threads.removeAt(i);
    threads.prepend(t);
    reindexThreads();
    rebuildRows();
    return true;
}

QStringList ListState::applyFlags(const QStringList &ids, const QStringList &set, const QStringList &clear) {
    QStringList changed;
    if (!grouped) {
        for (const QString &id : ids) {
            if (updateFlags(id, set, clear))
                changed.append(id);
        }
        return changed;
    }
    QStringList touched; // in the order touched, each once
    QSet<QString> touchedSet;
    for (const QString &id : ids) {
        const auto owner = memberOf.constFind(id);
        if (owner == memberOf.constEnd())
            continue;
        const QString tid = *owner;
        ThreadMembers *mem = membersOf(tid);
        if (!mem)
            continue;
        for (MessageSummary &m : mem->list) {
            if (m.id != id)
                continue;
            bool did = false;
            const QStringList flags = applyFlagChange(m.flags, set, clear, &did);
            if (!did)
                break;
            const bool wasUnread = !hasFlag(m.flags, flag::Seen);
            m.flags = flags;
            changed.append(id);
            if (!touchedSet.contains(tid)) {
                touchedSet.insert(tid);
                touched.append(tid);
            }
            const auto ti = tindex.constFind(tid);
            if (ti != tindex.constEnd() && !mem->complete) {
                ThreadSummary &t = threads[*ti];
                if (t.latest.id == id)
                    t.latest.flags = flags;
                const bool nowUnread = !hasFlag(flags, flag::Seen);
                if (wasUnread && !nowUnread && t.unreadCount > 0)
                    t.unreadCount--;
                else if (!wasUnread && nowUnread && t.unreadCount < t.messageCount)
                    t.unreadCount++;
                t.flags = unionFlags(t.flags, set);
                if (t.messageCount <= 1)
                    t.flags = flags;
            }
            break;
        }
    }
    for (const QString &tid : std::as_const(touched))
        recomputeThread(tid);
    if (!changed.isEmpty())
        rebuildRows();
    return changed;
}

void ListState::recomputeThread(const QString &tid) {
    const auto ti = tindex.constFind(tid);
    const ThreadMembers *mem = membersOf(tid);
    if (ti == tindex.constEnd() || !mem || !mem->complete || mem->list.isEmpty())
        return;
    ThreadSummary &t = threads[*ti];
    t.messageCount = int(qMin<qsizetype>(mem->list.size(), std::numeric_limits<int>::max()));
    t.unreadCount = 0;
    t.hasAttachments = false;
    t.flags.clear();
    // Newest message first; only as many senders as a row can name are
    // looked at, each message's list cut at what can still matter.
    QList<Address> participants;
    for (qsizetype j = mem->list.size() - 1; j >= 0; j--) {
        const MessageSummary &s = mem->list.at(j);
        if (!hasFlag(s.flags, flag::Seen))
            t.unreadCount++;
        t.hasAttachments = t.hasAttachments || s.hasAttachments;
        t.flags = unionFlags(t.flags, s.flags);
        if (participants.size() < MaxThreadParticipants)
            participants = frontParticipants(s.from, participants);
    }
    t.participants = participants;
    const MessageSummary &latest = mem->list.constLast();
    t.latest = latest;
    t.latestDate = latest.date;
    t.snippet = latest.snippet;
}

// Unlike the Go, which drops the emptied conversations one by one (each
// time indexing the whole list again), they all go in one pass here: a
// selection of every row of a long list is removed in linear time.
std::optional<ListRemoval> ListState::removeMessages(const QStringList &ids) {
    QHash<QString, QSet<QString>> byThread;
    QStringList order;
    for (const QString &id : ids) {
        const auto owner = memberOf.constFind(id);
        if (owner == memberOf.constEnd())
            continue;
        if (!byThread.contains(*owner))
            order.append(*owner);
        byThread[*owner].insert(id);
    }
    for (const QString &tid : std::as_const(order)) {
        const ThreadMembers *mem = membersOf(tid);
        if (!mem || !mem->complete)
            return std::nullopt;
    }
    ListRemoval r;
    QSet<QString> dropped;
    for (const QString &tid : std::as_const(order)) {
        const auto ti = tindex.constFind(tid);
        ThreadMembers *mem = membersOf(tid);
        if (ti == tindex.constEnd() || !mem)
            continue;
        ThreadSnapshot snap;
        snap.index = *ti;
        snap.summary = threads.at(*ti);
        snap.expanded = expanded.contains(tid);
        snap.members.list = mem->list;
        snap.members.sent = mem->sent;
        snap.members.drafts = mem->drafts;
        snap.members.complete = true;
        const QSet<QString> gone = byThread.value(tid);
        QList<MessageSummary> kept;
        for (const MessageSummary &s : std::as_const(mem->list)) {
            if (!gone.contains(s.id))
                kept.append(s);
        }
        if (kept.isEmpty()) {
            snap.dropped = true;
            r.threads.append(snap);
            dropped.insert(tid);
            continue;
        }
        mem->list = kept;
        r.threads.append(snap);
        recomputeThread(tid);
    }
    if (!dropped.isEmpty()) {
        QList<ThreadSummary> left;
        left.reserve(threads.size() - dropped.size());
        for (const ThreadSummary &t : std::as_const(threads)) {
            if (!dropped.contains(t.id))
                left.append(t);
        }
        threads = left;
        for (const QString &tid : std::as_const(dropped)) {
            members.remove(tid);
            expanded.remove(tid);
        }
        if (total > 0)
            total = int(qMax<qint64>(qint64(total) - dropped.size(), 0));
        reindexThreads();
    }
    reindexMembers();
    rebuildRows();
    return r;
}

// A dropped conversation comes back at the position it had before the
// removal (ThreadSnapshot::index), all of them in one pass. (The Go puts
// them back one by one at the index each had when it was taken out, which
// leaves several dropped conversations in reverse order.) When the list
// changed in between, the positions are the nearest that still exist.
void ListState::restoreRemoval(const ListRemoval &r) {
    QList<const ThreadSnapshot *> back;
    for (const ThreadSnapshot &snap : r.threads) {
        if (snap.dropped && !tindex.contains(snap.summary.id))
            back.append(&snap);
    }
    if (!back.isEmpty()) {
        std::stable_sort(back.begin(), back.end(),
                         [](const ThreadSnapshot *a, const ThreadSnapshot *b) { return a->index < b->index; });
        QList<ThreadSummary> merged;
        merged.reserve(threads.size() + back.size());
        qsizetype next = 0;
        QSet<QString> added;
        for (const ThreadSummary &t : std::as_const(threads)) {
            while (next < back.size() && back.at(next)->index <= merged.size()) {
                const ThreadSnapshot *snap = back.at(next++);
                if (added.contains(snap->summary.id))
                    continue;
                added.insert(snap->summary.id);
                merged.append(snap->summary);
            }
            merged.append(t);
        }
        for (; next < back.size(); next++) {
            const ThreadSnapshot *snap = back.at(next);
            if (added.contains(snap->summary.id))
                continue;
            added.insert(snap->summary.id);
            merged.append(snap->summary);
        }
        threads = merged;
        reindexThreads();
        if (total >= 0)
            total = int(qMin<qint64>(qint64(total) + added.size(), std::numeric_limits<int>::max()));
    }
    for (const ThreadSnapshot &snap : r.threads) {
        const QString tid = snap.summary.id;
        const auto ti = tindex.constFind(tid);
        if (ti == tindex.constEnd())
            continue;
        if (!snap.dropped)
            threads[*ti] = snap.summary;
        members.insert(tid, snap.members);
        if (snap.expanded)
            expanded.insert(tid);
    }
    reindexMembers();
    rebuildRows();
}

void ListState::rebuildRows() {
    rows.clear();
    for (const ThreadSummary &t : std::as_const(threads)) {
        const ThreadMembers *mem = membersOf(t.id);
        const MessageSummary &latest = (mem && !mem->list.isEmpty()) ? mem->list.constLast() : t.latest;
        if (!isConversationRow(t)) {
            ListRow row;
            row.key = ListKey{t.id, latest.id};
            row.message = latest;
            rows.append(row);
            continue;
        }
        const bool exp = expanded.contains(t.id);
        ListRow row;
        row.key = ListKey{t.id, QString()};
        row.thread = true;
        row.summary = t;
        row.message = latest;
        row.expanded = exp;
        row.loading = exp && (!mem || !mem->complete);
        rows.append(row);
        if (exp && mem && mem->complete) {
            for (const MessageSummary &s : mem->list) {
                ListRow member;
                member.key = ListKey{t.id, s.id};
                member.member = true;
                member.message = s;
                rows.append(member);
            }
        }
    }
    rowIdx.clear();
    rowIdx.reserve(rows.size());
    for (int i = 0; i < rows.size(); i++)
        rowIdx.insert(rows.at(i).key, i);
}

ThreadMembers *ListState::membersOf(const QString &tid) {
    const auto it = members.find(tid);
    return it == members.end() ? nullptr : &*it;
}

const ThreadMembers *ListState::membersOf(const QString &tid) const {
    const auto it = members.constFind(tid);
    return it == members.constEnd() ? nullptr : &*it;
}

std::optional<ListRow> ListState::rowAt(int idx) const {
    if (grouped) {
        if (idx < 0 || idx >= rows.size())
            return std::nullopt;
        return rows.at(idx);
    }
    const std::optional<MessageSummary> s = messageAt(idx);
    if (!s)
        return std::nullopt;
    ListRow row;
    row.key = ListKey{QString(), s->id};
    row.message = *s;
    return row;
}

int ListState::rowCount() const {
    return int(grouped ? rows.size() : messages.size());
}

int ListState::rowIndexOf(const ListKey &k) const {
    if (grouped)
        return rowIdx.value(k, -1);
    return index.value(k.message, -1);
}

ListKey ListState::keyFor(const QString &id) const {
    if (!grouped)
        return ListKey{QString(), id};
    return ListKey{memberOf.value(id), id};
}

std::optional<ListKey> ListState::threadKeyOf(const QString &id) const {
    const auto it = memberOf.constFind(id);
    if (it == memberOf.constEnd())
        return std::nullopt;
    return ListKey{*it, QString()};
}

QStringList ListState::rowIds(const ListRow &row, bool *known) const {
    if (known)
        *known = true;
    if (!row.thread)
        return QStringList{row.message.id};
    const ThreadMembers *mem = membersOf(row.key.thread);
    if (!mem || !mem->complete) {
        if (known)
            *known = false;
        return {};
    }
    QStringList out;
    out.reserve(mem->list.size());
    for (const MessageSummary &s : mem->list)
        out.append(s.id);
    return out;
}

QList<MessageSummary> ListState::rowMessages(const ListRow &row, bool *known) const {
    if (known)
        *known = true;
    if (!row.thread)
        return QList<MessageSummary>{row.message};
    const ThreadMembers *mem = membersOf(row.key.thread);
    if (!mem || !mem->complete) {
        if (known)
            *known = false;
        return {};
    }
    return mem->list;
}

std::optional<MessageSummary> ListState::sentMessage(const QString &id) const {
    for (const ThreadSummary &t : threads) {
        const ThreadMembers *mem = membersOf(t.id);
        if (!mem)
            continue;
        for (const MessageSummary &s : mem->sent) {
            if (s.id == id)
                return s;
        }
    }
    return std::nullopt;
}

bool ListState::flagTarget(const ListRow &row) const {
    if (row.thread)
        return !hasFlag(row.summary.flags, flag::Flagged);
    return !hasFlag(row.message.flags, flag::Flagged);
}

} // namespace malachi
