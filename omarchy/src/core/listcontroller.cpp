// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/listcontroller.h"

#include "core/apimethods.h"
#include "core/connection.h"
#include "core/conversationdrafts.h"
#include "core/listjira.h"
#include "core/pendingdraft.h"
#include "core/readerformat.h"
#include "core/selection.h"
#include "core/settings.h"
#include "core/unified.h"

#include <QJsonArray>
#include <QLocale>
#include <QLoggingCategory>

#include <algorithm>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcList, "malachi.list")

QString T(const char *msgid) {
    return QString::fromUtf8(msgid);
}

// Log lines carry the method and the kind of failure, never a subject or
// an address.
void warn(const char *method, const CallError &error) {
    // A result that did not decode has no error of the call to print.
    if (error.kind == CallError::Kind::Protocol && error.method.isEmpty())
        qCWarning(lcList).noquote() << method << "answered with a result this client does not understand";
    else
        qCWarning(lcList).noquote() << method << error.text();
}

} // namespace

ListController::ListController(Settings *settings, QObject *parent) : QObject(parent), m_settings(settings) {
    m_state.listFilter = QString::fromLatin1(messagefilter::All);
    if (m_settings) {
        m_state.unifiedOn = m_settings->unifiedInbox();
        m_state.search.scope = searchScopeFromName(m_settings->searchScope());
        connect(m_settings, &Settings::groupByConversationChanged, this, [this] {
            // messages.go groupingChanged
            if (!m_state.search.active && m_state.listFolder == m_state.selected
                && groupedListing(m_state.selected) == m_state.grouped)
                return;
            loadMessages();
        });
        connect(m_settings, &Settings::unifiedInboxChanged, this, [this] {
            m_state.unifiedOn = m_settings->unifiedInbox();
            if (unified::isUnified(m_state.selected) && !m_state.unifiedShown()) {
                m_state.selected = FolderKey{};
                loadMessages();
            }
        });
    }
    updatePage();
}

void ListController::attach(Connection *connection) {
    m_client = connection->client();
    connect(connection, &Connection::ready, this, &ListController::connectionReady);
    connect(connection, &Connection::lost, this, &ListController::connectionLost);
    connect(connection, &Connection::notification, this, &ListController::handleNotification);
}

void ListController::setClient(RpcClient *client) {
    m_client = client;
}

void ListController::setCatalog(const Catalog *catalog) {
    m_catalog = catalog;
    updatePage();
    emit itemsChanged();
}

QDateTime ListController::now() const {
    return m_now ? m_now() : QDateTime::currentDateTime();
}

void ListController::call(const char *method, const QJsonObject &params, Reply reply, int timeoutMs) {
    if (!m_client) {
        CallResult r;
        r.error.kind = CallError::Kind::NotConnected;
        r.error.method = QString::fromLatin1(method);
        reply(r);
        return;
    }
    // Bound to the controller: an answer that comes after it went is dropped.
    m_client->call(this, QString::fromLatin1(method), params, std::move(reply), timeoutMs);
}

void ListController::setMailbox(const QList<Account> &accounts, const foldertree::FolderMap &folders) {
    m_state.setAccounts(accounts);
    m_state.folders = folders;
    const FolderKey sel = m_state.selected;
    if (!sel.isNull()) {
        const bool gone = unified::isUnified(sel) ? !m_state.unifiedShown() : !m_state.folder(sel).has_value();
        if (gone) {
            m_state.selected = FolderKey{};
            loadMessages();
            return;
        }
        if (!m_state.search.active && sel == m_state.listFolder && groupedListing(sel) != m_state.grouped) {
            loadMessages();
            return;
        }
    }
    updatePage();
    emit itemsChanged(); // origins and action states read the folders
}

// --- what is listed ----------------------------------------------------------

void ListController::selectFolder(const QString &accountId, const QString &folderId) {
    const FolderKey k{accountId, folderId};
    if (k == m_state.selected && !m_state.search.active)
        return;
    m_state.selected = k;
    setSelection({}, true);
    loadMessages();
}

void ListController::selectUnified() {
    const FolderKey k = unified::key();
    selectFolder(k.account, k.folder);
}

void ListController::revealMessage(const FolderKey &folder, const QString &messageId, const QString &threadId) {
    if (folder.isNull() || messageId.isEmpty())
        return;
    // Its row in a flat list, its own row in an unfolded conversation, its
    // conversation's row.
    QList<ListKey> want{ListKey{QString(), messageId}};
    if (!threadId.isEmpty())
        want << ListKey{threadId, messageId} << ListKey{threadId, QString()};
    if (const std::optional<ListKey> t = m_state.threadKeyOf(messageId))
        want << ListKey{t->thread, messageId} << *t;
    if (folder == m_state.selected && !m_state.search.active) {
        m_reselect = {want};
        takeReselect();
        if (m_selected.size() == 1 && want.contains(m_selected.first()))
            return;
        reloadSelecting({want});
        return;
    }
    m_state.selected = folder;
    setSelection({}, true);
    reloadSelecting({want});
}

void ListController::reload() {
    loadMessages();
}

void ListController::retry() {
    if (m_state.search.active)
        runSearch(true);
    else
        loadMessages();
}

bool ListController::groupedListing(const FolderKey &k) const {
    const bool setting = m_settings && m_settings->groupByConversation();
    return (setting || m_state.alwaysGrouped(k)) && m_state.folderRole(k) != FolderRole::Outbox;
}

void ListController::setFilter(const QString &filter) {
    const QString f = filter.isEmpty() ? QString::fromLatin1(messagefilter::All) : filter;
    if (f == m_state.listFilter)
        return;
    m_state.listFilter = f;
    m_state.clearMessages();
    sync();
    loadMessages();
}

void ListController::listFailed(const CallError &error) {
    m_listError = error;
    m_state.listErr = error.kind == CallError::Kind::Daemon ? error.error : ApiError{};
}

void ListController::loadMessages() {
    if (m_state.search.active) {
        runSearch(false);
        return;
    }
    const FolderKey k = m_state.selected;
    const quint64 gen = m_state.bumpList();
    m_state.loadingMore = false;
    const bool grouped = groupedListing(k);
    if (k != m_state.listFolder || grouped != m_state.grouped) {
        m_state.listFolder = k;
        m_state.grouped = grouped;
        m_state.clearMessages();
        sync();
    }
    const std::optional<Folder> f = m_state.folder(k);
    if (k.isNull() || (f && !f->synced)) {
        m_state.loading = false;
        m_state.listErr.reset();
        updatePage();
        return;
    }
    m_state.loading = true;
    m_state.listErr.reset();
    updatePage();
    if (grouped) {
        loadThreadPage(k, gen);
        return;
    }
    call(method::MessageList, m_state.messageListParams(k, QString()), [this, gen](const CallResult &r) {
        if (gen != m_state.listGen)
            return;
        m_state.loading = false;
        MessageListResult res;
        CallError error = r.error;
        if (r.ok && !MessageListResult::fromJson(r.result, &res))
            error.kind = CallError::Kind::Protocol;
        if (!r.ok || error.kind == CallError::Kind::Protocol) {
            warn(method::MessageList, error);
            if (m_state.rowCount() > 0) {
                emit toast(reading::rpcErrorText(catalog().t(T("Loading messages")), error, catalog()));
                reloadFailed();
                updatePage();
                return;
            }
            listFailed(error);
            updatePage();
            return;
        }
        // A Drafts folder's drafts whose copy is no row yet: rows of their
        // own (pendingdraft).
        const QList<MessageSummary> pending = takePending(m_state.listFolder, res.drafts);
        m_state.setMessages(pendingdraft::mergeMessages(res.messages, pending), res.page);
        sync();
        takeReselect();
    });
}

// A reading of the list failed and the rows it was to replace stay. What
// was waiting for that reading is over: the rows to select after it, and
// every thread.get that was in flight when it began (its answer is one of
// the list before and is dropped), which is asked again for the
// conversations that are unfolded.
void ListController::reloadFailed() {
    m_reselect.clear();
    for (ThreadMembers &mem : m_state.members) {
        mem.fetching = false;
        mem.again = false;
        mem.waiters.clear(); // a failed reading never runs them
    }
    fetchExpandedMembers();
}

// The rows of the pending drafts a first page of folder k returned
// (message.list and thread.list "drafts", docs/api.md §4.3), remembered by
// their row ids in place of those of the page before. Only a Drafts
// folder's listing has them; a draft of another account, or one without
// an id, is no row.
QList<MessageSummary> ListController::takePending(const FolderKey &k, const QJsonArray &drafts) {
    m_state.pendingDrafts.clear();
    if (drafts.isEmpty() || k.isNull() || m_state.folderRole(k) != FolderRole::Drafts)
        return {};
    Address self;
    if (const std::optional<Account> a = m_state.account(k.account)) {
        self.name = a->config.displayName;
        self.address = a->config.email;
    }
    QList<MessageSummary> out;
    for (Draft d : conversation::draftsOf(drafts)) {
        if (d.id.isEmpty() || (!d.accountId.isEmpty() && d.accountId != k.account))
            continue;
        if (d.accountId.isEmpty())
            d.accountId = k.account;
        const MessageSummary s = pendingdraft::summary(d, k.folder, self);
        if (m_state.pendingDrafts.contains(s.id))
            continue;
        m_state.pendingDrafts.insert(s.id, d);
        out.append(s);
    }
    return out;
}

std::optional<Draft> ListController::pendingDraft(const QString &messageId) const {
    if (!pendingdraft::is(messageId))
        return std::nullopt;
    const auto it = m_state.pendingDrafts.constFind(messageId);
    if (it == m_state.pendingDrafts.constEnd())
        return std::nullopt;
    return *it;
}

bool ListController::pendingSelected() const {
    for (const ListKey &k : m_selected) {
        if (pendingdraft::is(k.message) || pendingdraft::is(k.thread))
            return true;
    }
    return false;
}

void ListController::loadThreadPage(const FolderKey &k, quint64 gen) {
    call(method::ThreadList, m_state.threadListParams(k, QString()), [this, gen](const CallResult &r) {
        if (gen != m_state.listGen)
            return;
        m_state.loading = false;
        ThreadListResult res;
        CallError error = r.error;
        if (r.ok && !ThreadListResult::fromJson(r.result, &res))
            error.kind = CallError::Kind::Protocol;
        if (!r.ok || error.kind == CallError::Kind::Protocol) {
            warn(method::ThreadList, error);
            if (m_state.rowCount() > 0) {
                emit toast(reading::rpcErrorText(catalog().t(T("Loading messages")), error, catalog()));
                reloadFailed();
                updatePage();
                return;
            }
            listFailed(error);
            updatePage();
            return;
        }
        const QList<MessageSummary> pending = takePending(m_state.listFolder, res.drafts);
        m_state.setThreads(pendingdraft::mergeThreads(res.threads, pending), res.page);
        sync();
        fetchExpandedMembers();
        takeReselect();
    });
}

void ListController::loadMore() {
    if (m_state.loading || m_state.loadingMore || m_state.nextCursor.isEmpty() || m_state.listErr)
        return;
    const FolderKey k = m_state.listFolder;
    const quint64 gen = m_state.listGen;
    m_state.loadingMore = true;
    updatePage();
    emit itemsChanged();
    if (m_state.search.active) {
        loadMoreSearch(gen);
        return;
    }
    const bool grouped = m_state.grouped;
    const QJsonObject params = grouped ? m_state.threadListParams(k, m_state.nextCursor)
                                       : m_state.messageListParams(k, m_state.nextCursor);
    const char *method = grouped ? method::ThreadList : method::MessageList;
    call(method, params, [this, gen, grouped, method](const CallResult &r) {
        if (gen != m_state.listGen)
            return;
        m_state.loadingMore = false;
        MessageListResult messages;
        ThreadListResult threads;
        CallError error = r.error;
        const bool decoded = r.ok && (grouped ? ThreadListResult::fromJson(r.result, &threads)
                                              : MessageListResult::fromJson(r.result, &messages));
        if (!decoded) {
            if (r.ok)
                error.kind = CallError::Kind::Protocol;
            warn(method, error);
            emit toast(reading::rpcErrorText(catalog().t(T("Loading more messages")), error, catalog()));
            sync(); // the cursor is still there; the row offers a retry
            return;
        }
        if (grouped)
            m_state.appendThreads(threads.threads, threads.page);
        else
            m_state.appendMessages(messages.messages, messages.page);
        sync();
    });
}

// --- search ------------------------------------------------------------------

void ListController::setSearchActive(bool on) {
    SearchState &st = m_state.search;
    if (on == st.active)
        return;
    st.active = on;
    st.shown = false;
    st.focusFirst = false;
    st.params = SearchParams{};
    st.server = ServerSearch{};
    m_state.bumpList();
    m_state.loading = false;
    m_state.loadingMore = false;
    m_state.listErr.reset();
    m_state.clearSearchResults();
    if (on) {
        m_state.listFolder = FolderKey{};
        m_state.grouped = false;
        if (m_settings)
            st.scope = searchScopeFromName(m_settings->searchScope());
        loadOfflineDays();
        sync();
        st.text = st.text.trimmed();
        runSearch(false);
    } else {
        st.text.clear();
        st.hits.clear();
        sync();
        loadMessages();
    }
    updatePage();
}

void ListController::setSearchText(const QString &text) {
    SearchState &st = m_state.search;
    // The entry's text is the user's; bounded all the same, the daemon
    // refuses a longer query anyway.
    const QString trimmed = text.left(4 * MaxSearchQueryBytes).trimmed();
    if (!st.active) {
        st.text = trimmed;
        return;
    }
    st.text = trimmed;
    runSearch(false);
    emit stateChanged();
}

void ListController::setSearchScope(const QString &scope, bool remember) {
    if (scope != QLatin1String(Settings::SearchFolder) && scope != QLatin1String(Settings::SearchAccount)
        && scope != QLatin1String(Settings::SearchAll))
        return;
    const SearchScope sc = searchScopeFromName(scope);
    SearchState &st = m_state.search;
    if (sc == st.scope)
        return;
    st.scope = sc;
    if (m_settings && remember)
        m_settings->setSearchScope(scope);
    runSearch(false);
    emit stateChanged();
}

void ListController::activateSearch() {
    SearchState &st = m_state.search;
    if (!st.active)
        return;
    if (st.shown && !m_state.loading) {
        selectFirstResult();
        return;
    }
    st.focusFirst = true;
    runSearch(false);
}

void ListController::selectFirstResult() {
    if (!m_visible.isEmpty())
        setSelection({m_visible.first()}, true);
}

void ListController::runSearch(bool force) {
    SearchState &st = m_state.search;
    if (!st.active)
        return;
    if (!searchReady(st.text)) {
        m_state.bumpList();
        st.params = SearchParams{};
        st.shown = false;
        st.focusFirst = false;
        st.server = ServerSearch{};
        m_state.loading = false;
        m_state.listErr.reset();
        if (m_state.rowCount() > 0) {
            m_state.clearSearchResults();
            sync();
        }
        updatePage();
        return;
    }
    SearchScope effective = st.scope;
    const SearchParams params = m_state.searchRequest(st.text, st.scope, &effective);
    if (!force && params == st.params && (st.shown || m_state.loading))
        return;
    st.params = params;
    st.effective = effective;
    st.shown = false;
    st.server = ServerSearch{};
    const quint64 gen = m_state.bumpList();
    m_state.loading = true;
    m_state.loadingMore = false;
    m_state.listErr.reset();
    updatePage();
    call(method::SearchQuery, params.queryJson(), [this, gen](const CallResult &r) {
        SearchState &st = m_state.search;
        if (gen != m_state.listGen || !st.active)
            return;
        m_state.loading = false;
        SearchQueryResult res;
        CallError error = r.error;
        if (r.ok && !SearchQueryResult::fromJson(r.result, &res))
            error.kind = CallError::Kind::Protocol;
        if (!r.ok || error.kind == CallError::Kind::Protocol) {
            warn(method::SearchQuery, error);
            m_state.clearSearchResults();
            listFailed(error);
            sync();
            return;
        }
        st.shown = true;
        m_state.setSearchResults(res);
        sync();
        if (st.focusFirst) {
            st.focusFirst = false;
            selectFirstResult();
        }
    });
}

void ListController::loadMoreSearch(quint64 gen) {
    SearchParams params = m_state.search.params;
    params.cursor = m_state.nextCursor;
    params.limit = DefaultPageLimit;
    call(method::SearchQuery, params.queryJson(), [this, gen](const CallResult &r) {
        if (gen != m_state.listGen || !m_state.search.active)
            return;
        m_state.loadingMore = false;
        SearchQueryResult res;
        CallError error = r.error;
        if (r.ok && !SearchQueryResult::fromJson(r.result, &res))
            error.kind = CallError::Kind::Protocol;
        if (!r.ok || error.kind == CallError::Kind::Protocol) {
            warn(method::SearchQuery, error);
            emit toast(reading::rpcErrorText(catalog().t(T("Loading more results")), error, catalog()));
            sync();
            return;
        }
        m_state.appendSearchResults(res);
        sync();
    });
}

void ListController::loadOfflineDays() {
    call(method::ConfigGet, QJsonObject(), [this](const CallResult &r) {
        if (!r.ok)
            return;
        const QJsonValue days = r.object().value(QLatin1String("preferences")).toObject().value(QLatin1String("offlineDays"));
        SearchState &st = m_state.search;
        st.offlineDays = days.isDouble() ? std::clamp(days.toInt(), 0, 100000) : 0;
        st.offlineKnown = true;
        if (st.active)
            updatePage();
    });
}

void ListController::searchServer() {
    SearchState &st = m_state.search;
    if (m_state.serverSearchOffer() != ServerOffer::Button)
        return;
    const quint64 gen = m_state.listGen;
    st.server = ServerSearch{};
    st.server.phase = ServerPhase::Searching;
    updatePage();
    call(
        method::SearchServer, st.params.serverJson(),
        [this, gen](const CallResult &r) {
            SearchState &st = m_state.search;
            if (gen != m_state.listGen || !st.active || st.server.phase != ServerPhase::Searching)
                return;
            SearchServerResult res;
            CallError error = r.error;
            if (r.ok && !SearchServerResult::fromJson(r.result, &res))
                error.kind = CallError::Kind::Protocol;
            if (!r.ok || error.kind == CallError::Kind::Protocol) {
                st.server = ServerSearch{};
                // A daemon that cannot search the server now says so by
                // unavailable; nothing to tell.
                if (!reading::isCode(error, ErrorCode::Unavailable)) {
                    warn(method::SearchServer, error);
                    emit toast(reading::rpcErrorText(catalog().t(T("Searching on the server")), error, catalog()));
                }
            } else {
                m_state.appendServerResults(res);
                st.server.phase = ServerPhase::Done;
                st.server.found = int(res.results.size());
                st.server.truncated = res.truncated;
                st.server.failed = int(res.failed.size());
            }
            sync();
        },
        ServerSearchTimeoutMs);
}

// --- conversations -----------------------------------------------------------

void ListController::toggleThread(const QString &threadKey) {
    if (!m_state.grouped || !m_state.tindex.contains(threadKey))
        return;
    const bool on = !m_state.expanded.contains(threadKey);
    m_state.setExpanded(threadKey, on);
    if (on)
        ensureMembers(threadKey, nullptr);
    sync();
}

void ListController::ensureMembers(const QString &threadKey, std::function<void()> then) {
    ThreadMembers *mem = m_state.membersOf(threadKey);
    if (!mem)
        return;
    if (mem->complete) {
        if (then)
            then();
        return;
    }
    if (then)
        mem->waiters.append(std::move(then));
    if (mem->fetching)
        return;
    fetchMembers(threadKey, false);
}

void ListController::refetchMembers(const QString &threadKey) {
    ThreadMembers *mem = m_state.membersOf(threadKey);
    if (!mem)
        return;
    if (mem->fetching) {
        mem->again = true;
        return;
    }
    fetchMembers(threadKey, true);
}

void ListController::fetchMembers(const QString &threadKey, bool quiet) {
    ThreadMembers *mem = m_state.membersOf(threadKey);
    if (!mem)
        return;
    mem->fetching = true;
    const FolderKey k = m_state.membersFolder(threadKey);
    const quint64 gen = m_state.listGen;
    const QJsonObject params = threadGetParams(k.account, m_state.rawThread(threadKey), k.folder, true, true);
    call(method::ThreadGet, params, [this, gen, threadKey, quiet](const CallResult &r) {
        if (gen != m_state.listGen)
            return;
        ThreadMembers *mem = m_state.membersOf(threadKey);
        if (!mem)
            return;
        mem->fetching = false;
        const QList<std::function<void()>> waiters = mem->waiters;
        mem->waiters.clear();
        const bool again = mem->again;
        mem->again = false;
        ThreadGetResult res;
        CallError error = r.error;
        if (r.ok && !ThreadGetResult::fromJson(r.result, &res))
            error.kind = CallError::Kind::Protocol;
        if (!r.ok || error.kind == CallError::Kind::Protocol) {
            warn(method::ThreadGet, error);
            if (quiet && waiters.isEmpty())
                return;
            emit toast(reading::rpcErrorText(catalog().t(T("Loading the conversation")), error, catalog()));
            m_state.setExpanded(threadKey, false);
            sync();
            return;
        }
        m_state.setMembers(threadKey, res.thread, res.messages, res.sent, res.drafts);
        sync();
        for (const ListKey &key : std::as_const(m_selected)) {
            if (key.thread == threadKey) {
                emit selectionChanged(); // the actions of the row may differ now
                break;
            }
        }
        for (const std::function<void()> &fn : waiters)
            fn();
        if (again)
            refetchMembers(threadKey);
    });
}

void ListController::refetchReplies(const QString &threadKey) {
    if (threadKey.isEmpty())
        return;
    bool replies = false;
    const int i = m_state.tindex.value(threadKey, -1);
    if (i >= 0 && i < m_state.threads.size())
        replies = m_state.threads.at(i).sentCount > 0;
    const ThreadMembers *mem = m_state.membersOf(threadKey);
    if (replies || (mem && !mem->sent.isEmpty()))
        refetchMembers(threadKey);
}

void ListController::applyNewMessageElsewhere(const MessageSummary &s) {
    const FolderKey k = m_state.listFolder;
    if (!m_state.grouped || m_state.loading || k.account != s.accountId || k.folder == s.folderId || s.threadId.isEmpty())
        return;
    if (!m_state.tindex.contains(s.threadId))
        return;
    if (m_state.folderRole(FolderKey{s.accountId, s.folderId}) != FolderRole::Sent)
        return;
    const FolderRole role = m_state.folderRole(k);
    if (role == FolderRole::Sent || role == FolderRole::Outbox)
        return;
    refetchMembers(s.threadId);
}

void ListController::refreshShownSent(const QString &accountId) {
    if (!m_state.grouped)
        return;
    const std::optional<ListRow> row = selectedRow();
    if (!row || row->message.accountId != accountId || !rowShowsConversation(*row))
        return;
    refetchMembers(row->key.thread);
}

void ListController::refreshShown(const QString &accountId) {
    const std::optional<ListRow> row = selectedRow();
    if (!row || row->message.accountId != accountId)
        return;
    if (rowShowsConversation(*row)) {
        m_state.forgetMembers(row->key.thread);
        sync();
    }
}

void ListController::fetchExpandedMembers() {
    const QStringList keys(m_state.expanded.cbegin(), m_state.expanded.cend());
    for (const QString &key : keys) {
        const ThreadMembers *mem = m_state.membersOf(key);
        if (mem && !mem->complete)
            ensureMembers(key, nullptr);
    }
}

// --- the items and the selection -----------------------------------------------

std::optional<ListRow> ListController::rowOf(int itemIndex) const {
    if (itemIndex < 0 || itemIndex >= m_items.size() || !m_items.at(itemIndex).isRow())
        return std::nullopt;
    return m_state.rowAt(m_state.rowIndexOf(m_items.at(itemIndex).key));
}

QList<ListRow> ListController::selectedRows() const {
    QList<ListRow> out;
    out.reserve(m_selected.size());
    for (const ListKey &k : m_selected) {
        if (const std::optional<ListRow> r = m_state.rowAt(m_state.rowIndexOf(k)))
            out.append(*r);
    }
    return out;
}

std::optional<ListRow> ListController::selectedRow() const {
    if (m_selected.size() != 1)
        return std::nullopt;
    return m_state.rowAt(m_state.rowIndexOf(m_selected.first()));
}

QString ListController::selectedText() const {
    return m_selected.size() > 1 ? selection::selectedText(catalog(), int(m_selected.size())) : QString();
}

QList<ListKey> ListController::restricted(const QList<ListKey> &keys, const ListKey &latest) const {
    if (keys.size() < 2)
        return keys;
    QList<selection::Row<ListKey>> rows;
    rows.reserve(keys.size());
    for (const ListKey &k : keys) {
        const std::optional<ListRow> r = m_state.rowAt(m_state.rowIndexOf(k));
        if (r)
            rows.append(selection::Row<ListKey>{k, r->message.accountId});
    }
    return selection::restrictIn(rows, latest, m_state.listIsUnified());
}

void ListController::setSelection(const QList<ListKey> &keys, bool tell) {
    if (keys == m_selected)
        return;
    const QSet<ListKey> before = m_selectedSet;
    m_selected = keys;
    m_selectedSet = QSet<ListKey>(keys.cbegin(), keys.cend());
    if (!m_selectedSet.contains(m_anchor))
        m_anchor = keys.isEmpty() ? ListKey{} : keys.last();
    if (!tell)
        return;
    // A selected row unfolds its date section: the lines change only when
    // one of the selected rows is in a folded one, that is, not on show.
    bool folded = false;
    if (dategroups::used(m_state)) {
        for (const ListKey &key : keys) {
            if (!m_itemIndex.contains(key)) {
                folded = true;
                break;
            }
        }
    }
    if (folded) {
        sync();
        emit selectionChanged();
        emit itemsChanged();
        return;
    }
    QList<int> items;
    const auto note = [&](const QSet<ListKey> &of, const QSet<ListKey> &notIn) {
        for (const ListKey &key : of) {
            if (notIn.contains(key))
                continue;
            if (const int item = m_itemIndex.value(key, -1); item >= 0)
                items.append(item);
        }
    };
    note(before, m_selectedSet);
    note(m_selectedSet, before);
    std::sort(items.begin(), items.end());
    emit selectionChanged();
    emit selectedItemsChanged(items);
}

void ListController::select(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= m_items.size() || !m_items.at(itemIndex).isRow())
        return;
    m_anchor = m_items.at(itemIndex).key;
    setSelection({m_anchor}, true);
}

void ListController::toggleSelected(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= m_items.size() || !m_items.at(itemIndex).isRow())
        return;
    const ListKey key = m_items.at(itemIndex).key;
    QList<ListKey> keys = m_selected;
    if (keys.contains(key)) {
        keys.removeAll(key);
        setSelection(keys, true);
        return;
    }
    keys.append(key);
    m_anchor = key;
    setSelection(restricted(keys, key), true);
}

void ListController::extendSelection(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= m_items.size() || !m_items.at(itemIndex).isRow())
        return;
    const ListKey key = m_items.at(itemIndex).key;
    const qsizetype from = m_visible.indexOf(m_anchor);
    const qsizetype to = m_visible.indexOf(key);
    if (from < 0 || to < 0) {
        select(itemIndex);
        return;
    }
    const ListKey anchor = m_anchor;
    QList<ListKey> keys;
    for (qsizetype i = std::min(from, to); i <= std::max(from, to); ++i)
        keys.append(m_visible.at(i));
    keys = restricted(keys, key);
    setSelection(keys, true);
    if (m_selectedSet.contains(anchor))
        m_anchor = anchor;
}

void ListController::selectAll() {
    if (m_visible.isEmpty())
        return;
    const ListKey latest = m_selected.isEmpty() ? m_visible.first() : m_selected.last();
    setSelection(restricted(m_visible, latest), true);
}

void ListController::clearSelection() {
    setSelection({}, true);
}

void ListController::selectKeys(const QList<ListKey> &keys) {
    QList<ListKey> known;
    for (const ListKey &k : keys) {
        if (m_state.rowIndexOf(k) >= 0 && !known.contains(k))
            known.append(k);
    }
    setSelection(known.isEmpty() ? known : restricted(known, known.last()), true);
}

ActionState ListController::selectionState(bool on) const {
    const QList<ListRow> rows = selectedRows();
    if (!on || rows.isEmpty())
        return messageActionState(m_state, ListRow{}, false);
    QList<ActionState> states;
    QList<selection::Flags> flags;
    QStringList accounts;
    bool pending = false;
    for (const ListRow &r : rows) {
        states.append(messageActionState(m_state, r, true));
        flags.append(states.last().flags());
        accounts.append(r.message.accountId);
        pending = pending || pendingdraft::is(r.message.id);
    }
    if (pending) {
        // A pending draft's row is the draft, not a message: one alone
        // opens (draft.get) and goes to Trash (draft.delete), nothing else;
        // among other rows nothing at all.
        const ActionState first = states.first();
        ActionState st;
        st.on = true;
        st.count = int(rows.size());
        st.mixed = first.mixed;
        st.supported = first.supported;
        st.comment = first.comment;
        if (rows.size() == 1) {
            st.open = true;
            st.trash = first.supported.trash;
        }
        return st;
    }
    return states.first().with(selection::combineAccounts(flags, accounts));
}

void ListController::selectedIds(std::function<void(const QList<ListRow> &, const QStringList &)> fn) {
    const QList<ListRow> rows = selectedRows();
    if (rows.isEmpty() || !fn)
        return;
    QStringList missing;
    for (const ListRow &r : rows) {
        bool known = false;
        m_state.rowIds(r, &known);
        if (!known)
            missing.append(r.key.thread);
    }
    const QList<ListKey> keys = m_selected;
    const auto run = [this, keys, fn] {
        if (m_selected != keys)
            return;
        const QList<ListRow> now = selectedRows();
        QStringList ids;
        for (const ListRow &r : now) {
            bool known = false;
            const QStringList got = m_state.rowIds(r, &known);
            if (!known)
                return;
            ids.append(got);
        }
        fn(now, ids);
    };
    if (missing.isEmpty()) {
        run();
        return;
    }
    auto left = std::make_shared<int>(int(missing.size()));
    for (const QString &tid : std::as_const(missing)) {
        ensureMembers(tid, [left, run] {
            if (--*left == 0)
                run();
        });
    }
}

bool ListController::flagTargetOf(const QList<ListRow> &rows) const {
    if (rows.size() == 1)
        return m_state.flagTarget(rows.first());
    return selection::flagTarget(selectionState(true).flags());
}

void ListController::toggleDateGroup(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= m_items.size() || m_items.at(itemIndex).kind != ItemKind::DateHeader)
        return;
    const QList<ListKey> left = m_dates.toggle(m_items.at(itemIndex).group, m_state, m_selected, now(), m_weekStart);
    const bool changed = left != m_selected;
    setSelection(left, false);
    sync();
    if (changed)
        emit selectionChanged();
}

void ListController::sync(bool neighbour) {
    const QList<ListKey> prev = m_selected;
    const int prevItem = prev.isEmpty() ? -1 : m_itemIndex.value(prev.first(), -1);
    const qsizetype prevVisible = prev.isEmpty() ? -1 : m_visible.indexOf(prev.first());

    if (m_weekStart < 0)
        m_weekStart = int(QLocale().firstDayOfWeek()) % 7;
    const bool dates = dategroups::used(m_state);
    const auto build = [&](const QList<ListKey> &selected) -> dategroups::Layout {
        dategroups::Layout layout;
        m_items.clear();
        m_itemIndex.clear();
        m_visible.clear();
        const auto add = [&](const ListKey &key, const dategroups::Item *from) {
            const std::optional<ListRow> row = m_state.rowAt(m_state.rowIndexOf(key));
            if (!row)
                return;
            Item it;
            it.kind = row->thread ? ItemKind::Thread : row->member ? ItemKind::Member : ItemKind::Message;
            it.key = key;
            if (from) {
                it.group = from->group;
                it.flaggedSection = from->flaggedSection;
            }
            m_itemIndex.insert(key, int(m_items.size()));
            m_items.append(it);
            m_visible.append(key);
        };
        if (dates) {
            layout = m_dates.sync(m_state, selected, now(), m_weekStart);
            m_items.reserve(layout.items.size() + 1);
            for (const dategroups::Item &d : std::as_const(layout.items)) {
                if (d.header) {
                    Item it;
                    it.kind = ItemKind::DateHeader;
                    it.group = d.group;
                    it.collapsed = d.collapsed;
                    m_items.append(it);
                } else {
                    add(d.key, &d);
                }
            }
        } else {
            m_dates.reset();
            const int n = m_state.rowCount();
            m_items.reserve(n + 1);
            for (int i = 0; i < n; ++i) {
                if (const std::optional<ListRow> row = m_state.rowAt(i))
                    add(row->key, nullptr);
            }
        }
        if (!m_state.nextCursor.isEmpty() && !m_state.listErr && m_state.rowCount() > 0) {
            Item more;
            more.kind = ItemKind::LoadMore;
            m_items.append(more);
        }
        return layout;
    };
    dategroups::Layout layout = build(prev);

    // threads.go restoreSelection: a row that is gone gives way to its
    // conversation's row, a selection that went entirely to a neighbour.
    const auto resolve = [this](const ListKey &k) -> std::optional<ListKey> {
        if (m_state.rowIndexOf(k) >= 0)
            return k;
        const ListKey conversation{k.thread, QString()};
        if (!k.thread.isEmpty() && m_state.rowIndexOf(conversation) >= 0)
            return conversation;
        return std::nullopt;
    };
    const auto next = [&]() -> std::optional<ListKey> {
        if (!neighbour)
            return std::nullopt;
        if (dates)
            return dategroups::neighbour(layout, prevItem);
        const qsizetype at = std::min(prevVisible, m_visible.size() - 1);
        if (at < 0)
            return std::nullopt;
        return m_visible.at(at);
    };
    const QList<ListKey> keys = selection::reconcile<ListKey>(prev, resolve, next);
    const bool changed = keys != prev;
    if (changed) {
        setSelection(keys, false);
        if (dates)
            build(keys); // the selected rows unfold their sections
    }
    updatePage();
    emit itemsChanged();
    if (changed)
        emit selectionChanged();
}

// --- for the actions -----------------------------------------------------------

std::optional<MessageSummary> ListController::summary(const QString &id) const {
    if (const std::optional<MessageSummary> s = m_state.message(id))
        return s;
    return m_state.sentMessage(id);
}

QList<MessageSummary> ListController::summaries(const QStringList &ids) const {
    QList<MessageSummary> out;
    out.reserve(ids.size());
    for (const QString &id : ids) {
        if (const std::optional<MessageSummary> s = summary(id))
            out.append(*s);
    }
    return out;
}

std::function<void()> ListController::removeRows(const QStringList &ids) {
    if (m_state.grouped) {
        const std::optional<ListRemoval> removal = m_state.removeMessages(ids);
        if (!removal) {
            loadMessages();
            return [] {};
        }
        const quint64 gen = m_state.listGen;
        sync(true);
        return [this, gen, removal] {
            if (m_state.listGen != gen)
                return;
            m_state.restoreRemoval(*removal);
            sync();
        };
    }
    struct Gone {
        MessageSummary s;
        int idx = 0;
    };
    QList<Gone> gone;
    for (const QString &id : ids) {
        int idx = -1;
        if (const std::optional<MessageSummary> s = m_state.removeMessage(id, &idx))
            gone.append(Gone{*s, idx});
    }
    if (gone.isEmpty())
        return [] {};
    const quint64 gen = m_state.listGen;
    sync(true);
    return [this, gen, gone] {
        if (m_state.listGen != gen)
            return;
        for (qsizetype i = gone.size() - 1; i >= 0; --i)
            m_state.insertMessage(gone.at(i).idx, gone.at(i).s);
        sync();
    };
}

void ListController::refreshRows() {
    sync();
    emit selectionChanged(); // the flags of the selected rows feed the actions
}

void ListController::adjustCounts(const FolderKey &k, int dUnread, int dTotal) {
    if (dUnread == 0 && dTotal == 0)
        return;
    m_state.adjustCounts(k, dUnread, dTotal);
    emit countsAdjusted(k.account, k.folder, dUnread, dTotal);
    emit stateChanged();
}

void ListController::moveCounts(const FolderKey &src, const FolderKey &target, int unread, int n) {
    // The state knows where the totals stay put (ListState::moveCounts);
    // what it changed is told folder by folder.
    const auto counts = [this](const FolderKey &k) {
        const std::optional<Folder> f = unified::isUnified(k) ? std::nullopt : m_state.folder(k);
        return f ? std::pair<int, int>{f->unread, f->total} : std::pair<int, int>{0, 0};
    };
    const auto before = std::pair{counts(src), counts(target)};
    m_state.moveCounts(src, target, unread, n);
    const auto after = std::pair{counts(src), counts(target)};
    if (after.first != before.first)
        emit countsAdjusted(src.account, src.folder, after.first.first - before.first.first,
                            after.first.second - before.first.second);
    if (!target.isNull() && target != src && after.second != before.second)
        emit countsAdjusted(target.account, target.folder, after.second.first - before.second.first,
                            after.second.second - before.second.second);
    emit stateChanged();
}

void ListController::reloadSelecting(const QList<QList<ListKey>> &candidates) {
    m_reselect = candidates;
    loadMessages();
}

void ListController::takeReselect() {
    const QList<QList<ListKey>> back = m_reselect;
    m_reselect.clear();
    QList<ListKey> keys;
    for (const QList<ListKey> &alternatives : back) {
        for (const ListKey &k : alternatives) {
            if (k.isNull() || m_state.rowIndexOf(k) < 0)
                continue;
            if (!keys.contains(k))
                keys.append(k);
            break;
        }
    }
    if (!keys.isEmpty())
        setSelection(restricted(keys, keys.first()), true);
}

// --- the page and the texts ------------------------------------------------------

bool ListController::canLoadMore() const {
    return !m_state.loadingMore && !m_state.nextCursor.isEmpty() && !m_state.listErr;
}

QString ListController::serverOffer() const {
    const SearchState &st = m_state.search;
    const bool note = st.active && st.shown && m_state.nextCursor.isEmpty() && !m_state.loadingMore;
    if (!note || m_state.loading || m_state.listErr)
        return QStringLiteral("none");
    switch (m_state.serverSearchOffer()) {
    case ServerOffer::Button:
        return QStringLiteral("button");
    case ServerOffer::Searching:
        return QStringLiteral("searching");
    case ServerOffer::None:
        break;
    }
    return QStringLiteral("none");
}

QString ListController::title() const {
    const Catalog &tr = catalog();
    if (m_state.search.active)
        return tr.t(T("Search"));
    if (const std::optional<Folder> f = m_state.folder(m_state.selected))
        return folderTitle(tr, *f);
    return tr.t(T("Messages"));
}

QString ListController::subtitle() const {
    const Catalog &tr = catalog();
    if (m_state.search.active)
        return searchTotalText(tr, m_state.total, m_state.search.shown);
    if (const std::optional<Folder> f = m_state.folder(m_state.selected))
        return folderCountsText(tr, *f);
    return QString();
}

void ListController::updatePage() {
    const Catalog &tr = catalog();
    const SearchState &st = m_state.search;
    m_canRetry = false;
    m_searchNote.clear();
    const auto set = [&](const char *page, const QString &title, const QString &description) {
        m_page = QString::fromLatin1(page);
        m_pageTitle = title;
        m_pageDescription = description;
    };
    if (m_state.rowCount() > 0) {
        set("rows", QString(), QString());
        if (st.active && st.shown && m_state.nextCursor.isEmpty() && !m_state.loadingMore) {
            m_searchNote = st.server.phase == ServerPhase::Done ? serverSearchText(tr, st.server)
                                                                : searchRetentionText(tr, st.offlineDays, st.offlineKnown);
        }
    } else if (st.active) {
        if (!searchReady(st.text)) {
            set("searchPrompt", tr.t(T("Search Mail")), searchRetentionText(tr, st.offlineDays, st.offlineKnown));
        } else if (m_state.listErr) {
            m_canRetry = true;
            set("searchFailed", tr.t(T("Search Failed")), reading::rpcErrorText(tr.t(T("Searching")), m_listError, tr));
        } else if (m_state.loading || !st.shown) {
            set("searching", tr.t(T("Searching…")), QString());
        } else {
            QString description = searchEmptyText(tr, st.effective);
            if (st.server.phase == ServerPhase::Done)
                description += QLatin1Char('\n') + serverSearchText(tr, st.server);
            set("noResults", tr.t(T("No Results")), description);
        }
    } else {
        const std::optional<Folder> f = m_state.folder(m_state.selected);
        if (m_state.selected.isNull()) {
            set("selectFolder", tr.t(T("Select a folder")), tr.t(T("Choose a folder in the sidebar to see its messages.")));
        } else if (f && !f->synced) {
            set("notSynced", tr.t(T("Not Synchronised")),
                tr.t(T("Messages moved here are archived on the server; the folder itself is not downloaded.")));
        } else if (m_state.listErr) {
            m_canRetry = true;
            set("error", tr.t(T("Messages Unavailable")),
                reading::rpcErrorText(tr.t(T("Loading messages")), m_listError, tr));
        } else if (m_state.loading) {
            set("loading", tr.t(T("Loading…")), QString());
        } else if (m_state.listFilter == QLatin1String(messagefilter::Unread)) {
            set("noUnread", tr.t(T("No Unread Messages")), tr.t(T("Everything in this folder has been read.")));
        } else if (m_state.listFilter == QLatin1String(messagefilter::Flagged)) {
            set("noFlagged", tr.t(T("No Flagged Messages")), tr.t(T("No message in this folder carries a flag.")));
        } else {
            set("empty", tr.t(T("No Messages")), tr.t(T("This folder is empty.")));
        }
    }
    emit stateChanged();
}

// --- notifications ---------------------------------------------------------------

void ListController::connectionReady() {
    if (!m_state.selected.isNull() || m_state.search.active)
        loadMessages();
}

void ListController::connectionLost() {
    // The rows stay; what was on its way will not come.
    if (!m_state.loading && !m_state.loadingMore)
        return;
    m_state.bumpList();
    m_state.loading = false;
    m_state.loadingMore = false;
    if (m_state.rowCount() == 0) {
        CallError error;
        error.kind = CallError::Kind::Disconnected;
        listFailed(error);
    }
    for (auto it = m_state.members.begin(); it != m_state.members.end(); ++it) {
        it->fetching = false;
        it->again = false;
        it->waiters.clear();
    }
    m_state.collapseLoading();
    sync();
}

void ListController::handleNotification(const QString &method, const QJsonObject &params) {
    if (method == QLatin1String(notify::NewMessage)) {
        NewMessage n;
        if (!NewMessage::fromJson(params, &n)) {
            qCWarning(lcList) << "bad notify.newMessage payload";
            return;
        }
        onNewMessage(n);
    } else if (method == QLatin1String(notify::MessagesChanged)) {
        MessagesChangedNotification n;
        if (!MessagesChangedNotification::fromJson(params, &n)) {
            qCWarning(lcList) << "bad notify.messagesChanged payload";
            return;
        }
        onMessagesChanged(n);
    } else if (method == QLatin1String(notify::SyncState)) {
        SyncStateNotification n;
        if (!SyncStateNotification::fromJson(params, &n)) {
            qCWarning(lcList) << "bad notify.syncState payload";
            return;
        }
        onSyncState(n.state);
    } else if (method == QLatin1String(notify::DraftsChanged)) {
        DraftsChangedNotification n;
        if (!DraftsChangedNotification::fromJson(params, &n)) {
            qCWarning(lcList) << "bad notify.draftsChanged payload";
            return;
        }
        onDraftsChanged(n);
    }
}

// folders.go onNewMessage, without the folder counts: those are the
// sidebar's (Mailbox counts the folder again).
void ListController::onNewMessage(const NewMessage &n) {
    const FolderKey k{n.accountId, n.folderId};
    MessageSummary s = n.message;
    if (s.accountId.isEmpty())
        s.accountId = n.accountId;
    if (s.folderId.isEmpty())
        s.folderId = n.folderId;
    if (s.id.isEmpty() || m_state.search.active)
        return;
    if (m_state.listCovers(k)) {
        if (m_state.message(s.id))
            return; // delivered twice
        // While the page is (re)loading the reply will include the message.
        if (m_state.loading || m_state.listErr)
            return;
        // A copy arriving in a Drafts folder that shows pending drafts
        // takes the place of one of them: the folder is listed again (the
        // daemon no longer returns that draft).
        if (!m_state.pendingDrafts.isEmpty() && m_state.folderRole(k) == FolderRole::Drafts) {
            loadMessages();
            return;
        }
        if (m_state.grouped) {
            const ListKey sel = m_selected.size() == 1 ? m_selected.first() : ListKey{};
            if (m_state.applyNewMessage(s, m_state.listFilter, sel)) {
                sync();
                refetchReplies(m_state.threadKey(s.accountId, s.threadId));
            } else {
                loadMessages();
            }
        } else if (matchesFilter(s, m_state.listFilter) && m_state.insertMessage(0, s)) {
            sync();
        }
    } else if (n.accountId == m_state.listFolder.account && !m_state.listIsUnified()) {
        // A reply the user sent may belong to a listed conversation.
        applyNewMessageElsewhere(s);
    }
}

// notify.go handleMessagesChanged and unified.go unifiedMessagesChanged.
void ListController::onMessagesChanged(const MessagesChangedNotification &n) {
    const std::optional<Account> a = m_state.account(n.accountId);
    if (!a || !a->enabled)
        return;
    emit messagesChanged(n.accountId);
    const auto namesSent = [&] {
        for (const QString &id : n.folderIds) {
            if (m_state.folderRole(FolderKey{n.accountId, id}) == FolderRole::Sent)
                return true;
        }
        return false;
    };
    if (m_state.selectedUnified()) {
        if (unified::coversAny(true, n.accountId, n.folderIds, m_state.unifiedInboxes())) {
            refreshShown(n.accountId);
            loadMessages();
        } else if (namesSent()) {
            refreshShownSent(n.accountId);
        }
        return;
    }
    const FolderKey sel = m_state.selected;
    if (sel.account != n.accountId)
        return;
    const std::optional<Folder> f = m_state.folder(sel);
    const bool isVirtual = f && f->virtualFolder != VirtualFolder::None;
    if (!n.folderIds.isEmpty() && !n.folderIds.contains(sel.folder) && !isVirtual) {
        if (namesSent())
            refreshShownSent(n.accountId);
        return;
    }
    refreshShown(n.accountId);
    loadMessages();
}

// folders.go onSyncFinished: a pass that ended lists the folder again.
void ListController::onSyncState(const SyncState &cur) {
    const SyncStatus prev = m_syncStatus.value(cur.accountId, SyncStatus::Unknown);
    if (m_syncStatus.size() < 4096 || m_syncStatus.contains(cur.accountId))
        m_syncStatus.insert(cur.accountId, cur.status);
    if (prev != SyncStatus::Syncing || cur.status == SyncStatus::Syncing)
        return;
    if (m_state.selectedUnified()) {
        const QStringList ids = cur.folderId.isEmpty() ? QStringList() : QStringList{cur.folderId};
        if (unified::coversAny(true, cur.accountId, ids, m_state.unifiedInboxes()))
            loadMessages();
        return;
    }
    const FolderKey sel = m_state.selected;
    if (sel.account != cur.accountId || sel.isNull())
        return;
    const std::optional<Folder> f = m_state.folder(sel);
    if (cur.folderId.isEmpty() || cur.folderId == sel.folder || (f && f->virtualFolder != VirtualFolder::None))
        loadMessages();
}

// conversation_draft.go onDraftsChanged.
void ListController::onDraftsChanged(const DraftsChangedNotification &n) {
    // The account's Drafts folder on show lists its pending drafts again
    // (whatever the threads and listOnly). The reload replaces the
    // conversations' rows, and a thread.get in flight is dropped with it.
    if (!m_state.search.active && m_state.listFolder.account == n.accountId && m_state.listFolder == m_state.selected
        && m_state.folderRole(m_state.listFolder) == FolderRole::Drafts) {
        if (!m_state.loading)
            loadMessages();
        return;
    }
    if (n.listOnly)
        return;
    if (!m_state.grouped || m_state.loading || (m_state.listFolder.account != n.accountId && !m_state.listIsUnified()))
        return;
    QString shown;
    if (const std::optional<ListRow> row = selectedRow(); row && (rowShowsConversation(*row) || row->thread))
        shown = row->key.thread;
    QSet<QString> want;
    if (n.threadIds.isEmpty()) {
        if (!shown.isEmpty())
            want.insert(shown);
        for (const ThreadSummary &t : std::as_const(m_state.threads)) {
            if (t.draftCount > 0)
                want.insert(t.id);
        }
    }
    for (const QString &tid : n.threadIds)
        want.insert(m_state.threadKey(n.accountId, tid));
    for (const QString &tid : std::as_const(want)) {
        if (m_state.tindex.contains(tid))
            refetchMembers(tid);
    }
}

} // namespace malachi
