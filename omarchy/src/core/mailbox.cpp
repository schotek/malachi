// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/mailbox.h"

#include "core/apimethods.h"
#include "core/connection.h"
#include "core/settings.h"
#include "core/sidebarmodel.h"
#include "core/unified.h"

#include <QJsonArray>
#include <QLoggingCategory>

#include <memory>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcMailbox, "malachi.mailbox")

bool isSeen(const QJsonObject &message) {
    const QJsonArray flags = message.value(QLatin1String("flags")).toArray();
    for (const QJsonValue &flag : flags) {
        if (flag.toString() == QLatin1String("seen"))
            return true;
    }
    return false;
}

} // namespace

Mailbox::Mailbox(SidebarModel *sidebar, QObject *parent) : QObject(parent), m_sidebar(sidebar) {}

void Mailbox::attach(Connection *connection) {
    m_client = connection->client();
    connect(connection, &Connection::ready, this, &Mailbox::reload);
    connect(connection, &Connection::lost, this, &Mailbox::connectionLost);
    connect(connection, &Connection::notification, this, &Mailbox::handleNotification);
    if (connection->isReady())
        reload();
}

void Mailbox::setClient(RpcClient *client) {
    m_client = client;
}

void Mailbox::reload() {
    loadAccounts();
    loadSyncStatus();
}

void Mailbox::connectionLost() {
    // What is shown stays; only the answers of the old connection go.
    ++m_generation;
    ++m_syncGeneration;
    for (auto it = m_folderGeneration.begin(); it != m_folderGeneration.end(); ++it)
        ++it.value();
    if (m_syncKnown || m_syncFailed) {
        m_syncKnown = false;
        m_syncFailed = false;
        m_sync.clear();
        emit changed();
        emit syncStatesChanged();
    }
}

void Mailbox::setSample(const QList<Account> &accounts, const foldertree::FolderMap &folders) {
    ++m_generation;
    m_accounts = accounts;
    m_folders = folders;
    m_accountsFailed = false;
    m_foldersFailed = false;
    m_loaded = true;
    rebuild();
}

// --- layout ------------------------------------------------------------------

void Mailbox::setSettings(Settings *settings) {
    if (m_settings)
        disconnect(m_settings, nullptr, this, nullptr);
    m_settings = settings;
    if (settings) {
        connect(settings, &Settings::changed, this, [this](const QString &key) {
            if (key == QLatin1String(Settings::KeyCollapsedAccounts) || key == QLatin1String(Settings::KeyCollapsedFolders)
                || key == QLatin1String(Settings::KeyFavouriteFolders) || key == QLatin1String(Settings::KeyUnifiedInbox))
                readSettings();
        });
    }
    readSettings();
}

void Mailbox::readSettings() {
    CollapseState collapsed;
    FavouriteState favourites;
    bool wanted = false;
    if (m_settings) {
        collapsed = CollapseState::load(m_settings->collapsedFolders(), m_settings->collapsedAccounts());
        favourites = FavouriteState::load(m_settings->favouriteFolders());
        wanted = m_settings->unifiedInbox();
    }
    if (collapsed == m_collapsed && favourites == m_favourites && wanted == m_unifiedWanted)
        return;
    m_collapsed = collapsed;
    m_favourites = favourites;
    m_unifiedWanted = wanted;
    rebuild();
}

void Mailbox::saveCollapse() {
    if (m_settings) {
        QStringList folders, accounts;
        m_collapsed.save(m_accounts, &folders, &accounts);
        // Each setter reports its key, and readSettings then finds the
        // state it already holds.
        m_settings->setCollapsedFolders(folders);
        m_settings->setCollapsedAccounts(accounts);
    }
    rebuild();
}

void Mailbox::setFolderCollapsed(const FolderKey &key, bool collapsed) {
    if (unified::isUnified(key) || m_collapsed.folderCollapsed(key) == collapsed)
        return;
    m_collapsed.setFolder(key, collapsed);
    saveCollapse();
}

void Mailbox::setAccountCollapsed(const QString &accountId, bool collapsed) {
    if (accountId.isEmpty() || m_collapsed.accountCollapsed(accountId) == collapsed)
        return;
    m_collapsed.setAccount(accountId, collapsed);
    saveCollapse();
}

void Mailbox::setFavouritesCollapsed(bool collapsed) {
    if (m_collapsed.favouritesCollapsed() == collapsed)
        return;
    m_collapsed.setFavourites(collapsed);
    saveCollapse();
}

void Mailbox::setFavourite(const FolderKey &key, bool on) {
    if (unified::isUnified(key) || key.account.isEmpty() || key.folder.isEmpty() || m_favourites.has(key) == on)
        return;
    m_favourites.set(key, on);
    if (m_settings)
        m_settings->setFavouriteFolders(m_favourites.save(m_accounts));
    rebuild();
}

bool Mailbox::unifiedShown() const {
    return unified::shown(m_accounts, m_unifiedWanted);
}

const Folder *Mailbox::folder(const FolderKey &key) const {
    const auto it = m_folders.constFind(key.account);
    if (it == m_folders.constEnd())
        return nullptr;
    for (const Folder &f : *it)
        if (f.id == key.folder)
            return &f;
    return nullptr;
}

void Mailbox::adjustCounts(const QString &accountId, const QString &folderId, int dUnread, int dTotal) {
    if (foldertree::adjustCounts(&m_folders, FolderKey{accountId, folderId}, dUnread, dTotal))
        rebuild();
}

void Mailbox::reloadFolders(const QString &accountId) {
    loadFolders(accountId);
}

const Account *Mailbox::account(const QString &id) const {
    for (const Account &a : m_accounts) {
        if (a.id == id)
            return &a;
    }
    return nullptr;
}

// --- loading -----------------------------------------------------------------

void Mailbox::loadAccounts() {
    if (!m_client)
        return;
    const quint64 generation = ++m_generation;
    m_client->call(
        this, QLatin1String(method::AccountList), QJsonObject(),
        [this, generation](const CallResult &result) { accountsAnswered(result, generation); }, CallTimeoutMs);
}

void Mailbox::accountsAnswered(const CallResult &result, quint64 generation) {
    if (generation != m_generation)
        return;
    AccountListResult list;
    QString problem;
    if (!result.ok || !AccountListResult::fromJson(result.result, &list, &problem)) {
        qCWarning(lcMailbox, "account.list: %s", qPrintable(result.ok ? problem : result.error.text()));
        // The last good list stays; without one the sidebar says so.
        m_accountsFailed = true;
        m_loaded = true;
        rebuild();
        return;
    }
    m_accountsFailed = false;
    m_accounts = list.accounts;
    // Folders of accounts that are gone are dropped; those of accounts that
    // stay are kept until their new list arrives, so a failure leaves the
    // last good one.
    for (auto it = m_folders.begin(); it != m_folders.end();) {
        if (account(it.key()))
            ++it;
        else
            it = m_folders.erase(it);
    }
    m_foldersFailed = false;

    const QList<Account> shown = foldertree::mailSidebarAccounts(m_accounts);
    if (shown.isEmpty()) {
        m_loaded = true;
        rebuild();
        return;
    }
    // One rebuild once every account answered.
    auto waiting = std::make_shared<int>(int(shown.size()));
    for (const Account &a : shown) {
        fetchFolders(a.id, generation, [this, waiting, generation] {
            if (--*waiting > 0 || generation != m_generation)
                return;
            m_loaded = true;
            rebuild();
        });
    }
}

void Mailbox::fetchFolders(const QString &accountId, quint64 generation, std::function<void()> done) {
    if (!m_client) {
        if (done)
            done();
        return;
    }
    const quint64 own = ++m_folderGeneration[accountId];
    m_client->call(
        this, QLatin1String(method::FolderList), folderListParams(accountId),
        [this, accountId, generation, own, done = std::move(done)](const CallResult &result) {
            const bool stale = generation != m_generation || own != m_folderGeneration.value(accountId);
            if (!stale) {
                FolderListResult list;
                QString problem;
                if (result.ok && FolderListResult::fromJson(result.result, &list, &problem)) {
                    m_folders.insert(accountId, list.folders);
                } else {
                    // The last good list of the account stays.
                    qCWarning(lcMailbox, "folder.list: %s", qPrintable(result.ok ? problem : result.error.text()));
                    m_foldersFailed = true;
                }
            }
            if (done)
                done();
        },
        CallTimeoutMs);
}

void Mailbox::loadFolders(const QString &accountId) {
    const Account *a = account(accountId);
    if (!a || !a->enabled || !a->showsInMail())
        return;
    const quint64 generation = m_generation;
    fetchFolders(accountId, generation, [this, generation] {
        if (generation == m_generation)
            rebuild();
    });
}

void Mailbox::loadSyncStatus() {
    if (!m_client)
        return;
    const quint64 generation = ++m_syncGeneration;
    m_client->call(
        this, QLatin1String(method::SyncStatus), QJsonObject(),
        [this, generation](const CallResult &result) {
            if (generation != m_syncGeneration)
                return;
            SyncStatusResult status;
            QString problem;
            if (!result.ok || !SyncStatusResult::fromJson(result.result, &status, &problem)) {
                qCWarning(lcMailbox, "sync.status: %s", qPrintable(result.ok ? problem : result.error.text()));
                m_syncFailed = true;
                emit changed();
                return;
            }
            m_syncFailed = false;
            m_sync.clear();
            for (const SyncState &s : status.accounts)
                m_sync.insert(s.accountId, s);
            m_syncKnown = true;
            emit changed();
            emit syncStatesChanged();
        },
        CallTimeoutMs);
}

// --- notifications -----------------------------------------------------------

void Mailbox::handleNotification(const QString &method, const QJsonObject &params) {
    if (method == QLatin1String(notify::AccountsChanged)) {
        loadAccounts();
        return;
    }
    if (method == QLatin1String(notify::SyncState)) {
        SyncStateNotification n;
        if (SyncStateNotification::fromJson(params, &n))
            applySyncState(n.state);
        return;
    }
    if (method == QLatin1String(notify::NewMessage)) {
        NewMessageNotification n;
        if (!NewMessageNotification::fromJson(params, &n))
            return;
        // The counts move here; the daemon is not asked for one message.
        const FolderKey key{n.accountId, n.folderId};
        if (m_known && m_known(key, n.message.value(QLatin1String("id")).toString()))
            return; // delivered twice; the folder was counted the first time
        if (foldertree::adjustCounts(&m_folders, key, isSeen(n.message) ? 0 : 1, 1))
            rebuild();
        return;
    }
    if (method == QLatin1String(notify::MessagesChanged)) {
        MessagesChangedNotification n;
        if (MessagesChangedNotification::fromJson(params, &n))
            loadFolders(n.accountId);
        return;
    }
}

void Mailbox::applySyncState(const SyncState &state) {
    const auto previous = m_sync.constFind(state.accountId);
    const bool known = previous != m_sync.constEnd();
    const bool finished = known && previous->status == SyncStatus::Syncing && state.status != SyncStatus::Syncing;
    const bool outboxMoved = known
                             && (previous->pendingOutbox != state.pendingOutbox || previous->failedOutbox != state.failedOutbox);
    const bool wasSyncing = isSyncing();
    m_sync.insert(state.accountId, state);
    if (wasSyncing != isSyncing())
        emit changed();
    emit syncStatesChanged();
    // A pass that ended may have changed any count; an outbox that filled
    // or emptied changes whether its folder is listed.
    if (finished || outboxMoved)
        loadFolders(state.accountId);
}

bool Mailbox::isSyncing() const {
    for (const Account &a : m_accounts) {
        if (!a.enabled)
            continue;
        const auto it = m_sync.constFind(a.id);
        if (it != m_sync.constEnd() && it->status == SyncStatus::Syncing)
            return true;
    }
    return false;
}

// --- rows --------------------------------------------------------------------

void Mailbox::rebuild() {
    m_sidebar->setEntries(
        foldertree::sidebarEntries(m_accounts, m_folders, m_collapsed, m_favourites, unifiedShown()));
    setEmptyReason();
    emit changed();
    emit rebuilt();
}

// window.go showEmptySidebarStatus: which of the empty states applies.
void Mailbox::setEmptyReason() {
    QString reason;
    if (m_sidebar->rowCount() > 0) {
        reason = QString();
    } else if (!m_loaded) {
        reason = QStringLiteral("loading");
    } else if (m_accountsFailed) {
        reason = QStringLiteral("foldersUnavailable");
    } else if (!foldertree::hasMailAccount(m_accounts)) {
        reason = QStringLiteral("noAccounts");
    } else if (foldertree::mailSidebarAccounts(m_accounts).isEmpty()) {
        reason = QStringLiteral("noEnabledAccounts");
    } else if (m_foldersFailed) {
        reason = QStringLiteral("foldersUnavailable");
    } else {
        reason = QStringLiteral("noFolders");
    }
    m_emptyReason = reason;
}

} // namespace malachi
