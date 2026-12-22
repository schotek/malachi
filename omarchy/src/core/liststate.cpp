// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the message list's part of ui/internal/window/model.go and of the
// mailModel methods of unified.go. The grouped list is listthreads.cpp,
// search listsearch.cpp.

#include "core/liststate.h"

#include "core/unified.h"

#include <limits>

namespace malachi {

void ListState::bumpAll() {
    bumpList();
    bumpBody();
    bumpFolders();
    loading = false;
    loadingMore = false;
}

void ListState::clearMessages() {
    PageInfo page;
    page.total = -1;
    setMessages({}, page);
    clearThreads();
    pendingDrafts.clear();
}

void ListState::setMessages(const QList<MessageSummary> &list, const PageInfo &page) {
    messages.clear();
    index.clear();
    messages.reserve(list.size());
    index.reserve(list.size());
    for (const MessageSummary &s : list) {
        if (index.contains(s.id))
            continue;
        index.insert(s.id, int(messages.size()));
        messages.append(s);
    }
    nextCursor = page.nextCursor;
    total = page.total;
    listErr.reset();
}

int ListState::appendMessages(const QList<MessageSummary> &list, const PageInfo &page) {
    int added = 0;
    for (const MessageSummary &s : list) {
        if (index.contains(s.id))
            continue;
        index.insert(s.id, int(messages.size()));
        messages.append(s);
        added++;
    }
    nextCursor = page.nextCursor;
    total = page.total;
    return added;
}

bool ListState::insertMessage(int idx, const MessageSummary &s) {
    if (index.contains(s.id))
        return false;
    if (idx < 0)
        idx = 0;
    if (idx > messages.size())
        idx = int(messages.size());
    messages.insert(idx, s);
    reindex(idx);
    if (total >= 0 && total < std::numeric_limits<int>::max())
        total++;
    return true;
}

std::optional<MessageSummary> ListState::removeMessage(const QString &id, int *idx) {
    const auto it = index.constFind(id);
    if (it == index.constEnd()) {
        if (idx)
            *idx = -1;
        return std::nullopt;
    }
    const int at = *it;
    const MessageSummary s = messages.at(at);
    messages.removeAt(at);
    index.remove(id);
    reindex(at);
    if (total > 0)
        total--;
    if (idx)
        *idx = at;
    return s;
}

void ListState::reindex(int from) {
    for (int i = from; i < messages.size(); i++)
        index.insert(messages.at(i).id, i);
}

std::optional<MessageSummary> ListState::messageAt(int idx) const {
    if (idx < 0 || idx >= messages.size())
        return std::nullopt;
    return messages.at(idx);
}

std::optional<MessageSummary> ListState::message(const QString &id, int *idx) const {
    const auto it = index.constFind(id);
    if (it != index.constEnd()) {
        if (idx)
            *idx = *it;
        return messages.at(*it);
    }
    const auto owner = memberOf.constFind(id);
    if (owner != memberOf.constEnd()) {
        if (const ThreadMembers *mem = membersOf(*owner)) {
            for (const MessageSummary &s : mem->list) {
                if (s.id == id) {
                    if (idx)
                        *idx = rowIndexOf(ListKey{*owner, id});
                    return s;
                }
            }
        }
    }
    if (idx)
        *idx = -1;
    return std::nullopt;
}

bool ListState::updateFlags(const QString &id, const QStringList &set, const QStringList &clear) {
    const auto it = index.constFind(id);
    if (it == index.constEnd())
        return false;
    bool changed = false;
    const QStringList out = applyFlagChange(messages.at(*it).flags, set, clear, &changed);
    if (changed)
        messages[*it].flags = out;
    return changed;
}

void ListState::setOutbox(const QString &id, const std::optional<OutboxInfo> &outbox) {
    const auto it = index.constFind(id);
    if (it != index.constEnd())
        messages[*it].outbox = outbox;
}

std::optional<Account> ListState::account(const QString &id) const {
    for (const Account &a : accounts) {
        if (a.id == id)
            return a;
    }
    return std::nullopt;
}

std::optional<Folder> ListState::folder(const FolderKey &k) const {
    if (unified::isUnified(k)) {
        if (!unifiedShown())
            return std::nullopt;
        return unifiedFolder();
    }
    const auto it = folders.constFind(k.account);
    if (it == folders.constEnd())
        return std::nullopt;
    for (const Folder &f : *it) {
        if (f.id == k.folder)
            return f;
    }
    return std::nullopt;
}

bool ListState::folderListed(const FolderKey &k) const {
    if (k.isNull())
        return false;
    if (unified::isUnified(k))
        return unifiedShown();
    const std::optional<Account> a = account(k.account);
    if (!a || !a->enabled)
        return false;
    const auto it = folders.constFind(k.account);
    if (it == folders.constEnd())
        return false;
    for (const Folder &f : *it) {
        // foldertree::visibleFolders: an empty outbox has no row.
        if (f.id == k.folder && !(f.role == FolderRole::Outbox && f.total == 0))
            return true;
    }
    return false;
}

std::optional<Folder> ListState::folderByRole(const QString &accountId, FolderRole role) const {
    const auto it = folders.constFind(accountId);
    if (it == folders.constEnd())
        return std::nullopt;
    for (const Folder &f : *it) {
        if (f.role == role)
            return f;
    }
    return std::nullopt;
}

FolderRole ListState::folderRole(const FolderKey &k) const {
    if (const std::optional<Folder> f = folder(k))
        return f->role;
    return FolderRole::None;
}

bool ListState::inOutbox(const MessageSummary &s) const {
    return s.outbox.has_value() || folderRole(FolderKey{s.accountId, s.folderId}) == FolderRole::Outbox;
}

bool ListState::inDrafts(const MessageSummary &s) const {
    return folderRole(FolderKey{s.accountId, s.folderId}) == FolderRole::Drafts;
}

bool ListState::canMoveToRole(const MessageSummary &s, FolderRole role) const {
    const std::optional<Folder> f = folderByRole(s.accountId, role);
    return f && f->id != s.folderId;
}

void ListState::adjustCounts(const FolderKey &k, int dUnread, int dTotal) {
    foldertree::adjustCounts(&folders, k, dUnread, dTotal);
}

void ListState::moveCounts(const FolderKey &src, const FolderKey &target, int unread, int n) {
    // -n and -unread of the smallest int would overflow; such a count is
    // nobody's.
    if (unread == std::numeric_limits<int>::min() || n == std::numeric_limits<int>::min())
        return;
    int srcTotal = -n;
    if (folderRole(src) == FolderRole::Outbox)
        srcTotal = 0;
    adjustCounts(src, -unread, srcTotal);
    if (target.folder.isEmpty())
        return;
    const std::optional<Folder> f = folder(target);
    if (f && !f->synced)
        return;
    adjustCounts(target, unread, n);
}

std::optional<FolderKey> ListState::outboxKey(const QString &accountId) const {
    const std::optional<Account> a = account(accountId);
    if (!a || !a->enabled)
        return std::nullopt;
    const std::optional<Folder> f = folderByRole(accountId, FolderRole::Outbox);
    if (!f)
        return std::nullopt;
    return FolderKey{accountId, f->id};
}

bool ListState::alwaysGrouped(const FolderKey &k) const {
    const std::optional<Account> a = account(k.account);
    return a && listjira::alwaysThreaded(*a);
}

// --- unified.go ----------------------------------------------------------------

bool ListState::unifiedShown() const {
    return unified::shown(accounts, unifiedOn);
}

QList<Folder> ListState::unifiedInboxes() const {
    return unified::inboxes(accounts, folders);
}

Folder ListState::unifiedFolder() const {
    const QList<Folder> in = unifiedInboxes();
    Folder f;
    f.id = QLatin1String(unified::KeyFolder);
    f.role = FolderRole::Inbox;
    f.roleName = QLatin1String(unified::RoleName);
    f.selectable = true;
    f.synced = true;
    f.unread = unified::unread(in);
    f.total = unified::total(in);
    return f;
}

bool ListState::selectedUnified() const {
    return unified::isUnified(selected);
}

bool ListState::listIsUnified() const {
    return unified::isUnified(listFolder);
}

bool ListState::listCovers(const FolderKey &k) const {
    if (k == listFolder)
        return true;
    if (!listIsUnified())
        return false;
    return unified::covers(true, k.account, k.folder, unifiedInboxes());
}

QJsonObject ListState::messageListParams(const FolderKey &k, const QString &cursor) const {
    QJsonObject p = unified::isUnified(k) ? unified::messageParams(listFilter, cursor)
                                          : malachi::messageListParams(k.account, k.folder, cursor, DefaultPageLimit,
                                                                       listFilter);
    p.insert(QLatin1String("sort"), listSort(k));
    return p;
}

QJsonObject ListState::threadListParams(const FolderKey &k, const QString &cursor) const {
    QJsonObject p = unified::isUnified(k) ? unified::threadParams(listFilter, cursor)
                                          : malachi::messageListParams(k.account, k.folder, cursor, DefaultPageLimit,
                                                                       listFilter);
    p.insert(QLatin1String("sort"), listSort(k));
    return p;
}

bool ListState::usesDateSections(const FolderKey &k) const {
    return folderRole(k) == FolderRole::Inbox;
}

QString ListState::listSort(const FolderKey &k) const {
    return QLatin1String(usesDateSections(k) ? sortorder::FlaggedFirst : sortorder::DateDesc);
}

FolderKey ListState::membersFolder(const QString &threadKey) const {
    if (listIsUnified()) {
        const auto it = tindex.constFind(threadKey);
        if (it != tindex.constEnd() && *it >= 0 && *it < threads.size()) {
            const ThreadSummary &t = threads.at(*it);
            return FolderKey{t.accountId, t.latest.folderId};
        }
    }
    return listFolder;
}

QString ListState::unifiedOrigin(const MessageSummary &s, QString *tooltip) const {
    if (tooltip)
        tooltip->clear();
    if (!listIsUnified())
        return QString();
    const std::optional<Account> a = account(s.accountId);
    if (!a)
        return QString();
    if (tooltip)
        *tooltip = a->config.email;
    return foldertree::accountLabel(*a);
}

QString ListState::threadKey(const QString &accountId, const QString &threadId) const {
    if (threadId.isEmpty() || !listIsUnified())
        return threadId;
    return accountId + QChar(u'\0') + threadId;
}

QString ListState::rawThread(const QString &key) const {
    if (!listIsUnified())
        return key;
    const qsizetype cut = key.indexOf(QChar(u'\0'));
    if (cut >= 0)
        return key.mid(cut + 1);
    return key;
}

QList<ThreadSummary> ListState::keyThreads(const QList<ThreadSummary> &list) const {
    if (!listIsUnified())
        return list;
    QList<ThreadSummary> out = list;
    for (ThreadSummary &t : out)
        t.id = threadKey(t.accountId, t.id);
    return out;
}

} // namespace malachi
