// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The accounts and folders of the sidebar, loaded from the daemon and kept
// current: the port of the loading half of the GTK window
// (ui/internal/window: loadAccounts, fetchFolders, loadFolders,
// rebuildFolderList, showEmptySidebarStatus of folders.go and window.go;
// handleNotification, applySyncState and onSyncFinished of notify.go and
// status.go, as far as they concern the sidebar).
//
// Once the connection is ready: account.list, then folder.list for every
// account the sidebar shows, and one rebuild of the rows when all of them
// answered. Afterwards the daemon's notifications keep it current:
//
//   notify.accountsChanged   everything again
//   notify.syncState         an account that finished a pass, or whose
//                            outbox changed: its folders again
//   notify.newMessage        the folder's counts move, nothing is asked
//   notify.messagesChanged   the account's folders again
//
// A lost connection changes nothing that is shown; late answers of the old
// connection are dropped (a generation counter), and the next ready loads
// everything again.
//
// The rows are built by core/foldertree and held by a SidebarModel. No Qt
// Gui and no text for the user: emptyReason names why there are no rows
// and a window writes the sentence.
#pragma once

#include "core/apitypes.h"
#include "core/collapse.h"
#include "core/favourites.h"
#include "core/foldertree.h"
#include "core/rpcclient.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

namespace malachi {

class Connection;
class Settings;
class SidebarModel;

class Mailbox : public QObject {
    Q_OBJECT
    // Why the sidebar has no rows: "" (it has some), "loading",
    // "noAccounts", "noEnabledAccounts", "foldersUnavailable", "noFolders".
    Q_PROPERTY(QString emptyReason READ emptyReason NOTIFY changed)
    // The first load ended, with rows or without.
    Q_PROPERTY(bool loaded READ isLoaded NOTIFY changed)
    // An enabled account is synchronising.
    Q_PROPERTY(bool syncing READ isSyncing NOTIFY changed)
    // sync.status answered, so that syncing means something.
    Q_PROPERTY(bool syncKnown READ isSyncKnown NOTIFY changed)
    // sync.status failed on this connection.
    Q_PROPERTY(bool syncFailed READ isSyncFailed NOTIFY changed)

public:
    // actions.go rpcTimeout: bounds account.list, folder.list and
    // sync.status.
    static constexpr int CallTimeoutMs = 5000;

    explicit Mailbox(SidebarModel *sidebar, QObject *parent = nullptr);

    // Loads over this connection whenever it becomes ready and listens to
    // its notifications. One connection per mailbox.
    void attach(Connection *connection);
    // Whether a message of a folder is one the list already shows. A
    // notify.newMessage for such a message was delivered twice and its
    // folder was counted the first time (folders.go onNewMessage); without
    // an answer every delivery counts.
    using KnownMessage = std::function<bool(const FolderKey &folder, const QString &messageId)>;
    void setKnownMessage(KnownMessage known) { m_known = std::move(known); }
    // Loads over a client that is already connected, without a Connection;
    // for tests of the loading alone.
    void setClient(RpcClient *client);
    void reload();
    void handleNotification(const QString &method, const QJsonObject &params);
    // The connection ended: answers still on their way are dropped.
    void connectionLost();

    // Shows these accounts and folders as if the daemon had listed them,
    // with no daemon: the window's sample mode.
    void setSample(const QList<Account> &accounts, const foldertree::FolderMap &folders);

    // The preferences behind the sidebar's layout: what is folded
    // (collapsed-accounts, collapsed-folders), what is pinned
    // (favourite-folders) and whether the All Inboxes item is wanted
    // (unified-inbox). Read now and whenever one of them changes; the
    // toggles below write them. Without settings nothing is folded or
    // pinned, there is no item, and the toggles last as long as the object.
    void setSettings(Settings *settings);

    // collapse.go toggleFolder, toggleAccount, and the Favourites heading.
    void setFolderCollapsed(const FolderKey &key, bool collapsed);
    void setAccountCollapsed(const QString &accountId, bool collapsed);
    void setFavouritesCollapsed(bool collapsed);
    // favourites.go toggleFavourite. The All Inboxes item is never pinned.
    void setFavourite(const FolderKey &key, bool on);
    bool isFavourite(const FolderKey &key) const { return m_favourites.has(key); }
    // Whether the sidebar has the All Inboxes item (unified::shown).
    bool unifiedShown() const;

    // The sync state of every account the daemon reported one for.
    const QHash<QString, SyncState> &syncStates() const { return m_sync; }
    // The display name of a folder as the server gave it; empty when the
    // folder is not known.
    const Folder *folder(const FolderKey &key) const;

    QString emptyReason() const { return m_emptyReason; }
    bool isLoaded() const { return m_loaded; }
    bool isSyncing() const;
    bool isSyncKnown() const { return m_syncKnown; }
    bool isSyncFailed() const { return m_syncFailed; }

    const QList<Account> &accounts() const { return m_accounts; }
    const foldertree::FolderMap &folders() const { return m_folders; }

public slots:
    // The counts of a folder moved by an action of this client (model.go
    // adjustCounts): the rows follow at once, the daemon is not asked.
    void adjustCounts(const QString &accountId, const QString &folderId, int dUnread, int dTotal);
    // An account's folders again (folder.list), as after a sync.
    void reloadFolders(const QString &accountId);

signals:
    void changed();
    // A sync state arrived or went (the status line reads them all).
    void syncStatesChanged();
    // The rows were rebuilt after a load (the first one, or a later one).
    void rebuilt();

private:
    void loadAccounts();
    void accountsAnswered(const CallResult &result, quint64 generation);
    // Asks for one account's folders; `done` runs once the answer was
    // taken, or dropped as stale.
    void fetchFolders(const QString &accountId, quint64 generation, std::function<void()> done);
    void loadFolders(const QString &accountId);
    void loadSyncStatus();
    void applySyncState(const SyncState &state);
    void rebuild();
    void setEmptyReason();
    const Account *account(const QString &id) const;

    void readSettings();
    void saveCollapse();

    SidebarModel *m_sidebar;
    QPointer<RpcClient> m_client;
    QPointer<Settings> m_settings;
    CollapseState m_collapsed;
    FavouriteState m_favourites;
    bool m_unifiedWanted = false;

    QList<Account> m_accounts;
    foldertree::FolderMap m_folders;
    QHash<QString, SyncState> m_sync;
    // Moves with every load of everything and with a lost connection.
    quint64 m_generation = 0;
    // Moves with every sync.status asked and with a lost connection; apart
    // from m_generation, which a notify.accountsChanged moves while the
    // answer of sync.status is still on its way.
    quint64 m_syncGeneration = 0;
    // Per account, moves with every folder.list asked for it.
    QHash<QString, quint64> m_folderGeneration;
    bool m_loaded = false;
    bool m_accountsFailed = false;
    bool m_foldersFailed = false;
    bool m_syncKnown = false;
    bool m_syncFailed = false;
    QString m_emptyReason = QStringLiteral("loading");
    KnownMessage m_known;
};

} // namespace malachi
