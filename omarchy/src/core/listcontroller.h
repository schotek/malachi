// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The message list of the main window: which folder (or All Inboxes, or a
// search) is listed, its pages, its rows, its selection, and how the
// daemon's notifications keep it current. A port of the list parts of the
// GTK window (ui/internal/window: messages.go, threads.go, selection.go,
// search.go, notify.go, unified.go, date_groups.go, folders.go
// onNewMessage and onSyncFinished, conversation_draft.go onDraftsChanged)
// over ListState, which holds the data and the rules.
//
// Nothing here decides anything about mail: the daemon lists, groups,
// searches and counts; the controller asks, shows what came and drops the
// answers that came too late (ListState::listGen). The window's widgets of
// the Go are here an ordered list of items (date headings, rows, the
// load-more row) a QAbstractListModel shows (MessageListModel), a
// selection of row keys, and a description of the page to show in place
// of an empty list. Texts for the user are plain text; every string of a
// message is hostile input and is never interpreted.
#pragma once

#include "core/actionrules.h"
#include "core/apimessages.h"
#include "core/catalog.h"
#include "core/dategroups.h"
#include "core/liststate.h"
#include "core/rpcclient.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace malachi {

class Connection;
class Settings;

class ListController : public QObject {
    Q_OBJECT

    // What stands in place of the rows: "rows" when there are rows, else
    // one of "selectFolder", "notSynced", "error", "loading", "noUnread",
    // "noFlagged", "empty", "searchPrompt", "searchFailed", "searching",
    // "noResults" (messages.go showListState, search.go showSearchState).
    Q_PROPERTY(QString page READ page NOTIFY stateChanged)
    Q_PROPERTY(QString pageTitle READ pageTitle NOTIFY stateChanged)
    Q_PROPERTY(QString pageDescription READ pageDescription NOTIFY stateChanged)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY stateChanged)
    Q_PROPERTY(bool loading READ isLoading NOTIFY stateChanged)
    Q_PROPERTY(bool loadingMore READ isLoadingMore NOTIFY stateChanged)
    Q_PROPERTY(bool canLoadMore READ canLoadMore NOTIFY stateChanged)
    // The note under a search's last result, "" when there is none, and
    // what the server search offers: "none", "button" or "searching".
    Q_PROPERTY(QString searchNote READ searchNote NOTIFY stateChanged)
    Q_PROPERTY(QString serverOffer READ serverOffer NOTIFY stateChanged)
    // The title over the list and the line under it.
    Q_PROPERTY(QString title READ title NOTIFY stateChanged)
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY stateChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY stateChanged)
    Q_PROPERTY(bool grouped READ isGrouped NOTIFY stateChanged)
    Q_PROPERTY(bool searchActive READ isSearchActive WRITE setSearchActive NOTIFY stateChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY stateChanged)
    Q_PROPERTY(QString searchScope READ searchScope WRITE setSearchScope NOTIFY stateChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    // "N messages selected" for several rows, "" otherwise.
    Q_PROPERTY(QString selectedText READ selectedText NOTIFY selectionChanged)

public:
    // user-triggered calls (actions.go rpcTimeout) and search.server
    static constexpr int CallTimeoutMs = 5000;
    static constexpr int ServerSearchTimeoutMs = 45000;

    enum class ItemKind { DateHeader, Message, Thread, Member, LoadMore };

    // One line of the list, in order.
    struct Item {
        ItemKind kind = ItemKind::Message;
        ListKey key;            // rows
        maildate::Group group;  // headings, and the section of a row under date sections
        bool collapsed = false; // headings
        bool flaggedSection = false;

        bool isRow() const { return kind == ItemKind::Message || kind == ItemKind::Thread || kind == ItemKind::Member; }
        // Whether the two are the same line (not whether it shows the same).
        bool sameAs(const Item &o) const { return kind == o.kind && key == o.key && group == o.group; }
    };

    explicit ListController(Settings *settings, QObject *parent = nullptr);

    // Listens to the connection: asks again once it is ready, takes its
    // notifications. The alternative for tests is setClient plus calls of
    // handleNotification.
    void attach(Connection *connection);
    void setClient(RpcClient *client);
    RpcClient *client() const { return m_client; }
    // The catalog of the texts; not owned, outlives the controller. Without
    // one the texts are the msgids.
    void setCatalog(const Catalog *catalog);
    const Catalog &catalog() const { return m_catalog ? *m_catalog : m_english; }
    // The clock and the first day of the week (0 = Sunday), for the date
    // sections; tests set both.
    void setClock(std::function<QDateTime()> now) { m_now = std::move(now); }
    void setWeekStart(int day) { m_weekStart = day; }
    QDateTime now() const;
    Settings *settings() const { return m_settings; }

    // What account.list and folder.list said (Mailbox::accounts, folders),
    // whenever they changed. A selected folder that is gone is unselected;
    // one whose kind of listing changed is listed again.
    void setMailbox(const QList<Account> &accounts, const foldertree::FolderMap &folders);

    ListState &state() { return m_state; }
    const ListState &state() const { return m_state; }

    // --- what is listed

    Q_INVOKABLE void selectFolder(const QString &accountId, const QString &folderId);
    Q_INVOKABLE void selectUnified();
    // A message to show (a click on its desktop notification): its folder
    // is listed and the message's row, or its conversation's, selected
    // once it is; selected at once when the folder is listed already.
    void revealMessage(const FolderKey &folder, const QString &messageId, const QString &threadId);
    FolderKey selectedFolder() const { return m_state.selected; }
    // Lists the selected folder (or runs the search) again; stale answers
    // are dropped (messages.go loadMessages).
    Q_INVOKABLE void reload();
    Q_INVOKABLE void loadMore();
    // The Retry of the error page.
    Q_INVOKABLE void retry();
    QString filter() const { return m_state.listFilter; }
    void setFilter(const QString &filter);
    bool isGrouped() const { return m_state.grouped; }
    // Whether folder k is listed by conversation (messages.go
    // groupedListing): the setting or a Jira folder, never the outbox.
    bool groupedListing(const FolderKey &k) const;

    // --- search (search.go)

    bool isSearchActive() const { return m_state.search.active; }
    void setSearchActive(bool on);
    QString searchText() const { return m_state.search.text; }
    void setSearchText(const QString &text);
    QString searchScope() const { return searchScopeName(m_state.search.scope); }
    void setSearchScope(const QString &scope) { setSearchScope(scope, true); }
    // remember false: the scope for this search only, the stored choice
    // stays the user's (GTK showMailSearch, the Contacts window's Show
    // Mail).
    void setSearchScope(const QString &scope, bool remember);
    // Enter in the entry: the first result is selected once it is there.
    Q_INVOKABLE void activateSearch();
    Q_INVOKABLE void searchServer();

    // --- conversations (threads.go)

    Q_INVOKABLE void toggleThread(const QString &threadKey);
    // Runs `then` once the members of the conversation are known (at once
    // when they are); a failed thread.get never runs it.
    void ensureMembers(const QString &threadKey, std::function<void()> then);
    void refetchMembers(const QString &threadKey);

    // --- the items and the selection

    const QList<Item> &items() const { return m_items; }
    int indexOfKey(const ListKey &key) const { return m_itemIndex.value(key, -1); }
    // The row of an item; nothing for a heading or an index out of range.
    std::optional<ListRow> rowOf(int itemIndex) const;
    Q_INVOKABLE void toggleDateGroup(int itemIndex);

    QList<ListKey> selectedKeys() const { return m_selected; }
    // The pending draft (core/pendingdraft.h) a row of a Drafts folder
    // shows under messageId; nothing for a message's id.
    std::optional<Draft> pendingDraft(const QString &messageId) const;
    // Whether a selected row is a pending draft's.
    bool pendingSelected() const;
    QList<ListRow> selectedRows() const;
    std::optional<ListRow> selectedRow() const; // exactly one row selected
    bool isSelected(const ListKey &key) const { return m_selectedSet.contains(key); }
    int selectedCount() const { return int(m_selected.size()); }
    QString selectedText() const;
    // A click, a Ctrl-click, a Shift-click on the item at index; rows of
    // another account leave a selection that is one account's
    // (selection::restrictIn). Headings and the load-more row are ignored.
    Q_INVOKABLE void select(int itemIndex);
    Q_INVOKABLE void toggleSelected(int itemIndex);
    Q_INVOKABLE void extendSelection(int itemIndex);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    void selectKeys(const QList<ListKey> &keys);

    // The actions the selection allows, combined over its rows
    // (selection.go selectionState); `on` false: as with nothing selected.
    ActionState selectionState(bool on = true) const;
    // The messages the selected rows stand for, once every conversation
    // row among them knows its members (selection.go selectedIDs). Not
    // called when the selection changed meanwhile or nothing is selected.
    void selectedIds(std::function<void(const QList<ListRow> &, const QStringList &)> fn);
    bool flagTargetOf(const QList<ListRow> &rows) const;

    // --- for the actions (actions.go, messages.go)

    // What the list knows of a message: a row, a member, a sent reply.
    std::optional<MessageSummary> summary(const QString &id) const;
    QList<MessageSummary> summaries(const QStringList &ids) const;
    // Takes the rows of the messages away at once and returns what puts
    // them back (after a failed call); the selection moves to a neighbour.
    // Putting back does nothing once the list was loaded again.
    std::function<void()> removeRows(const QStringList &ids);
    // The flags of the messages changed in the state: the rows follow.
    void refreshRows();
    // Folder counts change optimistically: in the state here, and told to
    // whoever holds the sidebar's (countsAdjusted).
    void adjustCounts(const FolderKey &k, int dUnread, int dTotal);
    void moveCounts(const FolderKey &src, const FolderKey &target, int unread, int n);
    // After Undo: the messages that came back are selected once the list
    // was read again (undo.go takeUndoReselect).
    // Each entry names one message by the keys its row may have, the
    // first that is listed wins.
    void reloadSelecting(const QList<QList<ListKey>> &candidates);
    void showToast(const QString &text) { emit toast(text); }

    // --- the page in place of the rows, and the texts around the list

    QString page() const { return m_page; }
    QString pageTitle() const { return m_pageTitle; }
    QString pageDescription() const { return m_pageDescription; }
    bool canRetry() const { return m_canRetry; }
    bool isLoading() const { return m_state.loading; }
    bool isLoadingMore() const { return m_state.loadingMore; }
    bool canLoadMore() const;
    QString searchNote() const { return m_searchNote; }
    QString serverOffer() const;
    QString title() const;
    QString subtitle() const;

    void handleNotification(const QString &method, const QJsonObject &params);
    void connectionReady();
    void connectionLost();

signals:
    // The items changed: other lines, or other content of the same lines.
    void itemsChanged();
    void selectionChanged();
    // The lines stayed and these of them are selected now, or no longer:
    // what a step of the selection costs is these rows, not the list.
    void selectedItemsChanged(const QList<int> &items);
    void stateChanged();
    // A short sentence to show for a few seconds.
    void toast(const QString &text);
    // A folder's cached counts changed here ahead of the daemon; the
    // holder of the sidebar's counts applies the same.
    void countsAdjusted(const QString &accountId, const QString &folderId, int dUnread, int dTotal);
    // The account's folders should be read again (folder.list).
    void foldersStale(const QString &accountId);
    // The messages of the account were rebuilt or changed in place
    // (notify.messagesChanged): whatever shows one of them reads it again.
    void messagesChanged(const QString &accountId);

private:
    using Reply = std::function<void(const CallResult &)>;
    void call(const char *method, const QJsonObject &params, Reply reply, int timeoutMs = CallTimeoutMs);
    void loadMessages();
    void loadThreadPage(const FolderKey &k, quint64 gen);
    void runSearch(bool force);
    void loadMoreSearch(quint64 gen);
    void loadOfflineDays();
    void listFailed(const CallError &error);
    void reloadFailed();
    QList<MessageSummary> takePending(const FolderKey &k, const QJsonArray &drafts);
    void fetchMembers(const QString &threadKey, bool quiet);
    void refetchReplies(const QString &threadKey);
    void fetchExpandedMembers();
    void applyNewMessageElsewhere(const MessageSummary &s);
    void refreshShownSent(const QString &accountId);
    void refreshShown(const QString &accountId);
    void onNewMessage(const NewMessage &n);
    void onMessagesChanged(const MessagesChangedNotification &n);
    void onSyncState(const SyncState &cur);
    void onDraftsChanged(const DraftsChangedNotification &n);
    void takeReselect();
    void selectFirstResult();

    // Builds the items from the state, keeps the selection on what is still
    // there (or moves it to a neighbour) and tells (threads.go
    // reconcileRows, date_groups.go syncDateRows).
    void sync(bool neighbour = false);
    void setSelection(const QList<ListKey> &keys, bool tell);
    QList<ListKey> restricted(const QList<ListKey> &keys, const ListKey &latest) const;
    void updatePage();

    Settings *m_settings = nullptr;
    RpcClient *m_client = nullptr;
    const Catalog *m_catalog = nullptr;
    Catalog m_english;
    std::function<QDateTime()> m_now;
    int m_weekStart = -1;

    ListState m_state;
    CallError m_listError; // of the listing, while m_state.listErr is set
    dategroups::State m_dates;
    QList<Item> m_items;
    QHash<ListKey, int> m_itemIndex;
    QList<ListKey> m_visible; // the keys of the rows on show, in order
    QList<ListKey> m_selected;
    QSet<ListKey> m_selectedSet;
    ListKey m_anchor;
    QList<QList<ListKey>> m_reselect;
    QHash<QString, SyncStatus> m_syncStatus;

    QString m_page;
    QString m_pageTitle;
    QString m_pageDescription;
    QString m_searchNote;
    bool m_canRetry = false;
};

} // namespace malachi
