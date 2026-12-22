// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the message list's part of the GTK window's view model:
// ui/internal/window/model.go (mailModel without the sidebar's entries,
// favourites and folding, which are core/foldertree.h and the sidebar
// model), thread_model.go, search_model.go's methods and the mailModel
// methods of unified.go. Swift: macos/Sources/MalachiCore (MailModel,
// ThreadModel, SearchModel).
//
// ListState mirrors what the daemon returned for the list the window
// shows, so that a view can be rebuilt from it and optimistic updates have
// one place to live: the flat list (messages), the grouped list of
// conversations (threads, their members, the rows), and the search bar's
// side of it. Nothing here decides anything about mail; it only caches API
// data and does the bookkeeping between two loads: a notified arrival, an
// optimistic flag change, a removal and its undo. It holds no widget, no
// timer and runs no call: a controller reads and writes it. The members
// are public, as the Go model's are to its package.
//
// Implemented in liststate.cpp (the flat list, folders, the All Inboxes
// list), listthreads.cpp (the grouped list) and listsearch.cpp (search).
//
// Ids (message, thread, folder, account) are QStrings as the API sends
// them. Hostile input: a list may hold any number of rows, duplicate ids,
// empty ids and summaries without a thread id; nothing here trusts a count
// the daemon sent to index anything.
#pragma once

#include "core/apicompose.h"
#include "core/apierror.h"
#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/foldertree.h"
#include "core/listrows.h"
#include "core/listsearch.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace malachi {

// Addresses one row of the message list (thread_model.go listKey). A
// conversation row has message empty; a member row (and a single-message
// conversation, which is shown as a plain row) has both; a flat-mode row
// has thread empty. thread is the model's key of the conversation
// (ListState::threadKey), not always the daemon's id.
struct ListKey {
    QString thread;
    QString message;

    bool isNull() const { return thread.isEmpty() && message.isEmpty(); }
    bool operator==(const ListKey &o) const { return thread == o.thread && message == o.message; }
    bool operator!=(const ListKey &o) const { return !(*this == o); }
};

inline size_t qHash(const ListKey &k, size_t seed = 0) noexcept {
    return qHashMulti(seed, k.thread, k.message);
}

// What one row of the list stands for (thread_model.go listRow).
struct ListRow {
    ListKey key;
    // A folded conversation: two or more members, or one and the user's
    // replies in Sent or drafts (isConversationRow).
    bool thread = false;
    // An expanded member, indented under its conversation row.
    bool member = false;
    // The message the row shows; on a conversation row its newest folder
    // member.
    MessageSummary message;
    // Conversation rows: the aggregates the row shows.
    ThreadSummary summary;
    // Conversation-row state: unfolded, and unfolded while thread.get has
    // not answered yet.
    bool expanded = false;
    bool loading = false;
};

// Whether the selection of the row shows the whole conversation in the
// reading pane (conversation_controller.go rowShowsConversation): a
// conversation row, not a member row and not a single-message row. Every
// other row shows its message alone.
bool rowShowsConversation(const ListRow &row);

// What the window knows of one conversation's folder members, oldest
// first: only the newest one (from thread.list) until thread.get answers,
// then all of them. sent are the user's replies in Sent that the folder
// lacks, as thread.get with withSent returned them (oldest first): never
// members, so no action, count or mark-as-read of the conversation takes
// them; only the conversation view shows them. drafts are the user's
// unsent replies (thread.get with withDrafts; api.Draft objects as sent,
// newest first): no members either. complete covers both: a conversation
// the listing says has some is not complete before thread.get answered.
struct ThreadMembers {
    QList<MessageSummary> list;
    QList<MessageSummary> sent;
    QJsonArray drafts;
    bool complete = false;
    // A controller's: thread.get is in flight, and is asked once more when
    // the one in flight answers.
    bool fetching = false;
    bool again = false;
    // A controller's: run once the members are known.
    QList<std::function<void()>> waiters;
};

// One conversation's whole state, for undoing a removal.
struct ThreadSnapshot {
    // The position the conversation had in the list before the removal.
    int index = 0;
    ThreadSummary summary;
    ThreadMembers members;
    bool expanded = false;
    bool dropped = false; // the removal took the last member; the row went away
};

// What removeMessages leaves behind for restoreRemoval.
struct ListRemoval {
    QList<ThreadSnapshot> threads;
};

// model.go applyFlagChange: flags with set added and clear removed (a flag
// in both ends up set); *changed says whether anything changed.
QStringList applyFlagChange(const QStringList &flags, const QStringList &set, const QStringList &clear,
                            bool *changed = nullptr);
// a ∪ b in a's order, then b's.
QStringList unionFlags(const QStringList &a, const QStringList &b);
// Places s among list (oldest first) by date: before the first later one.
void insertByDate(QList<MessageSummary> *list, const MessageSummary &s);
// Moves the senders of the newest message to the front of a participant
// list, each address once, compared case-insensitively (an entry without
// an address by its name; one with neither is dropped), at most
// MaxThreadParticipants.
QList<Address> frontParticipants(const QList<Address> &list, const QList<Address> &from);
// What thread.list tells of a conversation's folder members: the newest
// one, which for a single-message conversation is all of them, unless the
// user's replies in Sent or unsent drafts are part of it.
ThreadMembers membersFromListing(const ThreadSummary &t);
// Whether a conversation's listing has not changed in what would
// invalidate its fetched members: the counts (members, unread, sent,
// drafts), the latest member and its date, and the issue of a Jira
// conversation, whose status can move without a new member.
bool sameShape(const ThreadSummary &a, const ThreadSummary &b);

class ListState {
public:
    // --- what the caller sets ------------------------------------------------

    // Copies of account.list and folder.list (by account id): the caller
    // sets them whenever they change. adjustCounts and moveCounts change
    // the counts of `folders` here; the sidebar's own copy is the caller's
    // to keep in step.
    QList<Account> accounts;
    foldertree::FolderMap folders;
    // The folder selected in the sidebar (the All Inboxes item:
    // unified::key()).
    FolderKey selected;
    // The unified-inbox setting; the All Inboxes item is shown when it is
    // on and there are two mail accounts.
    bool unifiedOn = false;

    // The folder messages belong to (or are being loaded for); it lags
    // selected between selecting a folder and loading it, and is null
    // while search results are on show.
    FolderKey listFolder;
    // Narrows the listing (a name of messagefilter). One setting for the
    // whole window; empty is read as all.
    QString listFilter;

    // --- the flat list -------------------------------------------------------

    QList<MessageSummary> messages;
    QHash<QString, int> index; // message id -> position in messages
    QString nextCursor;        // empty on the last page
    int total = 0;             // -1 when the backend could not compute it
    std::optional<ApiError> listErr;

    // The drafts a Drafts folder's first page returned beside its rows
    // (core/pendingdraft.h), by the id of the row each is shown as, in
    // either mode. Such a row is the draft, not a message: no message.*
    // call takes its id. Replaced with every first page; cleared with the
    // list.
    QHash<QString, Draft> pendingDrafts;

    // --- the grouped list ----------------------------------------------------
    // The conversations of listFolder and what is known of their members;
    // rows is what a view mirrors. messages stays empty then, and the
    // other way round. Every map is keyed by the model's thread key
    // (threadKey).

    bool grouped = false;
    QList<ThreadSummary> threads;
    QHash<QString, int> tindex;            // thread key -> position in threads
    QHash<QString, ThreadMembers> members; // thread key -> its members
    QHash<QString, QString> memberOf;      // message id -> thread key
    QSet<QString> expanded;                // unfolded thread keys
    QList<ListRow> rows;
    QHash<ListKey, int> rowIdx;

    // The search bar's side of the list.
    SearchState search;

    // The generation counters guard asynchronous replies: a caller bumps
    // the counter before starting a request and ignores the reply when the
    // counter moved on (folder changed, connection dropped, …).
    quint64 listGen = 0;
    quint64 bodyGen = 0;
    quint64 foldersGen = 0;
    bool loading = false;
    bool loadingMore = false;

    void setAccounts(const QList<Account> &list) { accounts = list; }
    void setFolders(const QString &accountId, const QList<Folder> &list) { folders.insert(accountId, list); }

    // Invalidate in-flight message.list / thread.list, message.get /
    // message.body and account.list / folder.list replies; each returns
    // the new generation.
    quint64 bumpList() { return ++listGen; }
    quint64 bumpBody() { return ++bodyGen; }
    quint64 bumpFolders() { return ++foldersGen; }
    // Invalidates every in-flight reply and clears the loading flags
    // (connection lost).
    void bumpAll();

    // --- the flat list (model.go) --------------------------------------------

    // Empties the list (folder switch, disconnect), flat and grouped,
    // without touching the generation counters. total becomes -1.
    void clearMessages();
    // Replaces the list with a first page and clears listErr. Duplicate
    // ids (which a well-behaved backend never sends) keep their first
    // occurrence.
    void setMessages(const QList<MessageSummary> &list, const PageInfo &page);
    // Adds a further page, skipping messages already listed (a message
    // inserted from notify.newMessage may show up again in a page).
    // Returns how many rows were added.
    int appendMessages(const QList<MessageSummary> &list, const PageInfo &page);
    // Places s at idx (clamped to the list bounds) and reports whether it
    // was inserted; an id already in the list is left alone. A known total
    // grows by one.
    bool insertMessage(int idx, const MessageSummary &s);
    // Drops id from the list and returns the removed summary; *idx is the
    // position it had (the natural place to select a neighbour
    // afterwards), -1 when it was not listed.
    std::optional<MessageSummary> removeMessage(const QString &id, int *idx = nullptr);
    // The summary at list position idx of the flat list.
    std::optional<MessageSummary> messageAt(int idx) const;
    // The summary with the given id; *idx is its list position. In grouped
    // mode a member of a listed conversation is found too; *idx is then
    // the row it has (-1 while the conversation is folded), never a
    // position in messages. -1 when not found.
    std::optional<MessageSummary> message(const QString &id, int *idx = nullptr) const;
    // Applies a flag change to the cached summary of the flat list
    // (optimistic update or server notification) and reports whether
    // anything changed. A flag in both set and clear ends up set.
    bool updateFlags(const QString &id, const QStringList &set, const QStringList &clear);
    // Replaces the outbox state of a listed message (flat mode; the outbox
    // folder is never grouped).
    void setOutbox(const QString &id, const std::optional<OutboxInfo> &outbox);

    // --- accounts and folders (model.go) -------------------------------------

    std::optional<Account> account(const QString &id) const;
    // A folder by key. The All Inboxes key gives the item's pseudo folder
    // (unifiedFolder) while the item is shown, nothing otherwise.
    std::optional<Folder> folder(const FolderKey &k) const;
    // Whether the sidebar still lists k, whether or not a fold currently
    // hides its row: the test for keeping a selection. False for a null
    // key, an account switched off, a folder gone from the server, an
    // outbox that has just drained, and the All Inboxes key while the item
    // is not shown.
    bool folderListed(const FolderKey &k) const;
    // The account's folder with the given special-use role (the first one
    // when a server reports several).
    std::optional<Folder> folderByRole(const QString &accountId, FolderRole role) const;
    // The special-use role of folder k; None when the folder is unknown or
    // plain.
    FolderRole folderRole(const FolderKey &k) const;
    // Whether s is a queued outgoing message: the backend marks it with
    // outbox, or its folder is the account's outbox.
    bool inOutbox(const MessageSummary &s) const;
    // Whether s lies in its account's Drafts folder: such a message opens
    // in the compose window (draft.open) rather than as mail.
    bool inDrafts(const MessageSummary &s) const;
    // Whether s can go to its account's role folder: the folder exists and
    // s is not in it (action_rules.go canMoveToRole).
    bool canMoveToRole(const MessageSummary &s, FolderRole role) const;
    // Changes the cached unread and total counts of a folder by dUnread
    // and dTotal, neither below zero; the next folder.list brings the
    // daemon's numbers back. An unknown folder: nothing.
    void adjustCounts(const FolderKey &k, int dUnread, int dTotal);
    // Shifts the cached counts for n messages, unread of them unread,
    // leaving src for target (a null target: leaving the store, as when
    // Trash expunges or a send is cancelled); negative numbers put them
    // back. The total is left alone where an optimistic change would
    // mislead: in an outbox source (whose row would go at zero, taking the
    // selection with it), and in a target the daemon never downloads
    // (synced false, Gmail's All Mail), which gets neither count.
    void moveCounts(const FolderKey &src, const FolderKey &target, int unread, int n);
    // The account's outbox folder while the window can show it: the
    // account is enabled and its outbox is known.
    std::optional<FolderKey> outboxKey(const QString &accountId) const;
    // The enabled accounts Mail lists, and those its sidebar shows, in
    // list order (foldertree).
    QList<Account> enabledAccounts() const { return foldertree::enabledAccounts(accounts); }
    QList<Account> mailSidebarAccounts() const { return foldertree::mailSidebarAccounts(accounts); }
    // Whether folder k is listed as conversations whatever the "group by
    // conversation" setting: a folder of a Jira account. False for no
    // folder or an unknown account. The outbox stays flat all the same
    // (the caller's rule, as for mail).
    bool alwaysGrouped(const FolderKey &k) const;

    // --- the All Inboxes list (unified.go) -----------------------------------

    // Whether the sidebar has the item (unified::shown).
    bool unifiedShown() const;
    // The folders the item covers (unified::inboxes).
    QList<Folder> unifiedInboxes() const;
    // The item's pseudo folder: id unified::KeyFolder, role inbox,
    // selectable and synced, the sums of the covered inboxes' counts. Its
    // name is empty: folderTitle names it.
    Folder unifiedFolder() const;
    // Whether the item is the selected sidebar row.
    bool selectedUnified() const;
    // Whether the list shows the item (a search shows its results, not the
    // item: listFolder is null then).
    bool listIsUnified() const;
    // Whether a change in folder k (a new message, a sync, an undone move)
    // belongs to the list shown: the folder itself, or an inbox the item
    // covers.
    bool listCovers(const FolderKey &k) const;
    // The params of message.list of folder k, first page (cursor empty) or
    // the page after cursor: the default page size, listFilter, listSort.
    QJsonObject messageListParams(const FolderKey &k, const QString &cursor) const;
    // The params of thread.list of folder k, as messageListParams.
    QJsonObject threadListParams(const FolderKey &k, const QString &cursor) const;
    // Whether folder k is listed in date sections with Flagged first: an
    // account's inbox and All Inboxes.
    bool usesDateSections(const FolderKey &k) const;
    // The order folder k is listed in (a name of sortorder): the lists
    // with date sections ask for the flagged rows first, every other
    // folder newest first.
    QString listSort(const FolderKey &k) const;
    // The folder thread.get reads conversation `key` in: the listed
    // folder, and in the All Inboxes list the row's own account and the
    // folder of its latest member (the conversation's inbox).
    FolderKey membersFolder(const QString &threadKey) const;
    // The origin of a row in the All Inboxes list: the name of its account
    // (*tooltip: its address). Empty in any other list.
    QString unifiedOrigin(const MessageSummary &s, QString *tooltip = nullptr) const;
    // The key the model holds a conversation under: its thread id, and in
    // the All Inboxes list the account's as well (account, U+0000, id),
    // because thread ids are unique only within an account. ListKey's
    // thread, tindex, members, memberOf and expanded all use it; the
    // daemon and everything outside the list take rawThread.
    QString threadKey(const QString &accountId, const QString &threadId) const;
    // The thread id the daemon knows for a model key.
    QString rawThread(const QString &key) const;
    // list with each conversation's id turned into its model key.
    QList<ThreadSummary> keyThreads(const QList<ThreadSummary> &list) const;

    // --- the grouped list (thread_model.go) ----------------------------------

    // Replaces the list with the first page of thread.list and clears
    // listErr. A conversation that was listed before with the same shape
    // keeps its fetched members, so a reload does not blink an expanded
    // conversation through the spinner. Duplicate ids keep the first.
    void setThreads(const QList<ThreadSummary> &list, const PageInfo &page);
    // Adds a further page and returns how many conversations it added.
    int appendThreads(const QList<ThreadSummary> &list, const PageInfo &page);
    // Forgets the grouped list (folder switch, disconnect).
    void clearThreads();
    // Forgets the fetched folder members of a conversation: what the
    // listing tells of them takes their place (the daemon rebuilt the
    // conversation's messages, notify.messagesChanged).
    void forgetMembers(const QString &threadKey);
    // Folds or unfolds a conversation row.
    void setExpanded(const QString &threadKey, bool on);
    // Stores the thread.get answer: the folder members, oldest first, the
    // user's replies in Sent the folder lacks, the user's drafts replying
    // to it and the summary as the daemon aggregated it (its id becomes
    // the model's key). An empty list means the conversation left the
    // folder meanwhile; its row goes.
    void setMembers(const QString &threadKey, const ThreadSummary &t, const QList<MessageSummary> &list,
                    const QList<MessageSummary> &sent = {}, const QJsonArray &drafts = {});
    // Removes a conversation from the list (the rows are not rebuilt).
    void dropThread(const QString &threadKey);
    // Folds every conversation whose members never arrived (the connection
    // dropped), so no spinner outlives its reply; nothing is fetching
    // afterwards.
    void collapseLoading();
    // Folds a notified arrival into the grouped list. A listed
    // conversation takes the message (aggregates bumped, moved to the top;
    // when `selectedRow` is its single-message row it unfolds so what the
    // user is reading stays a row); an unlisted one is added at the top
    // when `filter` would list it. The filter is not applied to a listed
    // conversation. False means the message carries no thread id and the
    // list has to be loaded again. A message of an issue brings the issue
    // as it is now, and an event of it never counts as unread.
    bool applyNewMessage(const MessageSummary &s, const QString &filter, const ListKey &selectedRow);
    // Changes the flags of the given messages in whichever mode the list
    // is in and returns the ids that actually changed. In grouped mode the
    // conversation's aggregates follow: recomputed from the members when
    // they are all known, adjusted by the change otherwise.
    QStringList applyFlags(const QStringList &ids, const QStringList &set, const QStringList &clear);
    // Derives a conversation's aggregates from its members when they are
    // all known.
    void recomputeThread(const QString &threadKey);
    // Drops the given messages from the grouped list and returns what
    // restoreRemoval needs. A conversation whose members are not all known
    // cannot be edited in place: nothing is removed, the result is empty
    // and the caller loads the list again.
    std::optional<ListRemoval> removeMessages(const QStringList &ids);
    // Puts the conversations of a failed removal back as they were: the
    // dropped ones at the positions they had, in their order.
    void restoreRemoval(const ListRemoval &removal);
    // Lays the grouped list out into rows: a conversation with one member
    // is a plain row; one with more (isConversationRow) is a conversation
    // row, followed by its members (oldest first) when unfolded and known.
    // Every method above that changes the grouped list calls it but
    // dropThread.
    void rebuildRows();

    // The members record of a conversation; null when it has none. The
    // pointer is good until the list changes.
    ThreadMembers *membersOf(const QString &threadKey);
    const ThreadMembers *membersOf(const QString &threadKey) const;

    // --- rows in either mode -------------------------------------------------

    // The row at list position idx.
    std::optional<ListRow> rowAt(int idx) const;
    // How many rows the list has.
    int rowCount() const;
    // The list position of key, -1 when absent.
    int rowIndexOf(const ListKey &k) const;
    // The row key a message has in the current mode. In grouped mode a
    // conversation's newest member has a row of its own only while the
    // conversation is unfolded (or has one member); the conversation row
    // is keyed by the thread alone.
    ListKey keyFor(const QString &messageId) const;
    // The conversation row's key for a message, if listed.
    std::optional<ListKey> threadKeyOf(const QString &messageId) const;
    // Every message a row stands for: all known folder members of a
    // conversation row (*known false while they are not all known, and the
    // result empty), else the one message.
    QStringList rowIds(const ListRow &row, bool *known = nullptr) const;
    // rowIds with the summaries.
    QList<MessageSummary> rowMessages(const ListRow &row, bool *known = nullptr) const;
    // The user's reply in Sent that a listed conversation shows besides
    // its folder members (ThreadMembers::sent), for the actions of its
    // card in the conversation view: never a member, never in rowIds.
    std::optional<MessageSummary> sentMessage(const QString &id) const;
    // The flagged state toggle-flag moves a row to: a conversation with no
    // flagged member gets every member flagged, one with any flagged
    // member gets them all unflagged.
    bool flagTarget(const ListRow &row) const;

    // --- search (search_model.go) --------------------------------------------

    // The first-page search.query for text in scope; *effective is the
    // scope it actually covers: without a selected folder, and with the
    // All Inboxes item selected, there is nothing to narrow Folder or
    // Account to, so every account is searched.
    SearchParams searchRequest(const QString &text, SearchScope scope, SearchScope *effective = nullptr) const;
    // Replaces the list with the first page of results.
    void setSearchResults(const SearchQueryResult &result);
    // Adds a further page and returns how many results were new. A result
    // listed already keeps the excerpt it came with.
    int appendSearchResults(const SearchQueryResult &result);
    // What the list offers of the search on the server. The button is
    // there once every local result is listed, when the store holds a
    // window only (so that older mail exists on the servers) and an
    // enabled mail account is in the scope; never before config.get said
    // how long the window is.
    ServerOffer serverSearchOffer() const;
    // Adds what the servers found under the local results and returns how
    // many of them were new to the list. A known total grows by them.
    int appendServerResults(const SearchServerResult &result);
    // Empties the list of results.
    void clearSearchResults();
    // What the list row of s displays: its summary; in search the excerpt
    // with the matched words and where the message lies (searchOrigin); in
    // the All Inboxes list its account (unifiedOrigin).
    RowMessage rowMessage(const Catalog &tr, const MessageSummary &s) const;
    // Where a result lies when it may be outside the folder
    // (searchOutside): the folder, and its account as well when every
    // account is searched and there is more than one. *tooltip has the
    // folder's path and the account on two lines.
    QString searchOrigin(const Catalog &tr, const MessageSummary &s, QString *tooltip = nullptr) const;
    // Whether a result may lie outside the searched folder, so its row
    // names where it lies: always in the Account and All scopes, and in
    // the Folder scope only for a row of another folder (the user's reply
    // in Sent that withSent adds).
    bool searchOutside(const MessageSummary &s) const;

private:
    void reindex(int from);
    void reindexThreads();
    void reindexMembers();
    QList<MessageSummary> takeHits(const QList<SearchResult> &results);
};

} // namespace malachi
