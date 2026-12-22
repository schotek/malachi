// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/contextmenu (contextmenu.go, rules.go, text.go).
// Swift: macos/Sources/MalachiCore/ContextMenu.
//
// What the right-click menus of the message list and of the sidebar offer:
// which items, in which groups, and which of them are enabled. A right
// click on a message selects it first, so the message menu acts on the
// selection through the window's own actions; the sidebar's menu acts on
// the folder or account clicked and leaves the selection alone. Pure
// logic: the client maps the item ids to its actions and builds its menu
// from the groups (a separator between two).
//
// Not ported: ui/internal/crm, printing and rules, which the Go package
// imports for a few offers and labels. MessageState's eWay-CRM fields are
// set directly (there is no SetCrm, which takes a crm.Offer), and label()
// holds the msgids of those packages' labels itself.
#pragma once

#include "core/apitypes.h"
#include "core/catalog.h"

#include <QList>
#include <QString>

namespace malachi {
namespace contextmenu {

// Names an item of a context menu (Go ItemID; name() is its Go string).
enum class ItemId {
    // No item: an id this client does not know (the Go's any other string).
    None,

    // The items of the message menu.

    // Opens the message in a window of its own, as a double click does;
    // EditDraft is the same for a message of the Drafts folder, which
    // opens in the compose window.
    OpenMessage,
    EditDraft,
    // Prints the selection as the window's Print does; disabled over
    // printing.MaxMessages rows.
    Print,
    // Reply is Comment on an issue tracker's account (Labels::comment).
    Reply,
    ReplyAll,
    Forward,
    // MarkRead and MarkUnread appear only when they apply; a conversation
    // with read and unread members has both.
    MarkRead,
    MarkUnread,
    // Star or Unstar (Labels::flagged).
    ToggleFlag,
    // The submenu of an issue's transitions.
    ChangeStatus,
    Archive,
    // The submenu of the account's folders (moveTargets).
    MoveTo,
    Junk,
    // Move to Trash, or Cancel Sending in the outbox (Labels::outbox).
    Trash,
    // The submenu of the Assistant's actions on the message.
    Assistant,
    // Opens the Save to eWay-CRM dialog over the selection; several rows
    // save together.
    CrmSave,
    // CrmOpen, CrmEditLinks and CrmRemove replace CrmSave for one saved
    // message.
    CrmOpen,
    CrmEditLinks,
    CrmRemove,
    // Opens the rule editor prefilled from the message; one message of a
    // mail account.
    CreateRule,
    // Opens New Task prefilled from the message (tasks.FromMessage); one
    // message outside the outbox and drafts, not a Jira event.
    CreateTask,

    // The items of the sidebar's menus.

    // Synchronises the folder clicked, or the whole account from its
    // heading.
    CheckMail,
    // folder.markRead.
    MarkAllRead,
    // folder.empty: Empty Trash or Empty Junk (Labels::junk), always after
    // a confirmation (emptyQuestion).
    EmptyFolder,
    // Add to or Remove from Favourites (Labels::favourite).
    Favourite,
    // Expand or Collapse (Labels::collapsed).
    Fold,
    // Runs the account's rules on the folder (rules.apply) after a
    // confirmation.
    ApplyRules,
};

// The Go string of an item: "open", "edit", "print", "reply", "replyAll",
// "forward", "markRead", "markUnread", "toggleFlag", "changeStatus",
// "archive", "moveTo", "junk", "trash", "assistant", "crmSave", "crmOpen",
// "crmEditLinks", "crmRemove", "createRule", "checkMail", "markAllRead",
// "empty", "favourite", "fold", "applyRules"; "" for None.
const char *name(ItemId id);
// The item of a Go string; None for any other.
ItemId itemFromName(const QString &name);

// One entry of a menu.
struct Item {
    ItemId id = ItemId::None;
    bool enabled = false;

    bool operator==(const Item &o) const { return id == o.id && enabled == o.enabled; }
    bool operator!=(const Item &o) const { return !(*this == o); }
};

// What the window knows of the message row clicked (by then the selected
// one; a folded conversation stands for its members in the folder, as for
// the window's other actions), or of the selection of several rows it
// belongs to (count).
struct MessageState {
    // How many rows are selected (0 and 1: one).
    int count = 0;
    // Open in New Window can open them (several: at most selection.MaxOpen);
    // one row always can.
    bool open = false;
    // A message of the Drafts folder, which opens in the compose window.
    bool draft = false;
    // offerPrint: the client prints; print: the selection can be printed
    // now (at most printing.MaxMessages rows).
    bool offerPrint = false;
    bool print = false;
    // A queued message (Trash cancels its sending).
    bool outbox = false;
    // What the account offers at all (capabilities::supported, the outbox
    // always offering Trash): an item it does not offer is left out.
    bool offerReply = false;
    bool offerReplyAll = false;
    bool offerForward = false;
    bool offerArchive = false;
    bool offerMove = false;
    bool offerJunk = false;
    bool offerTrash = false;
    // What can be done now (the window's action rules): an offered item
    // that cannot is disabled.
    bool reply = false;
    bool replyAll = false;
    bool forward = false;
    bool markRead = false;
    bool markUnread = false;
    bool toggleFlag = false;
    bool archive = false;
    bool move = false;
    bool junk = false;
    bool trash = false;
    // The message is an issue's and its account can change the status.
    bool changeStatus = false;
    // The Assistant is shown (its submenu says what can run).
    bool assistant = false;
    // crm.OfferFor of the selected rows (its Shown, Enabled and Saved,
    // which the Go's SetCrm copies here): the eWay-CRM items are left out
    // unless offered, Save is disabled unless crm, and one saved message
    // has the saved-state items instead of Save.
    bool offerCrm = false;
    bool crm = false;
    bool crmSaved = false;
    // Create Rule from Message… applies (a mail account's message outside
    // the outbox, drafts and sent mail); it is offered for one row only.
    bool offerRule = false;
    // Create Task… applies (the client has tasks; not a Jira event); it is
    // offered for one row outside the outbox and drafts only.
    bool offerTask = false;
    // Several rows of more than one account, which only the All Inboxes
    // list allows. Forward, Move To and Save to eWay-CRM, which need one
    // account, stay in the menu but are disabled; the other items act per
    // account.
    bool mixedAccounts = false;
};

// The message menu in its groups: opening and printing; answering;
// eWay-CRM; read, star and status; where the message goes; Create Rule
// from Message…; the Assistant. Empty groups are left out. For several
// rows Open opens each (Labels::count), Forward forwards them in one
// message, Save to eWay-CRM saves them together, and Reply, Reply All,
// Change Status and the saved-state eWay-CRM items, which are for one
// message, are not offered. Several rows of several accounts
// (mixedAccounts) have Forward, Move To and Save to eWay-CRM disabled.
QList<QList<Item>> messageItems(MessageState s);

// What the sidebar knows of the folder clicked.
struct FolderState {
    // The folder holds messages (not a mere container).
    bool selectable = false;
    FolderRole role = FolderRole::None;
    // The folder's own counts (folder.list), not the badge, which adds a
    // folded folder's descendants.
    int unread = 0;
    int total = 0;
    // The account has the delete capability.
    bool canDelete = false;
    // The folder has subfolders to expand or collapse.
    bool foldable = false;
    // offerRules: Apply Rules… applies (a mail account's folder that holds
    // messages); rules: an enabled rule runs on the account's mail, else
    // it is disabled.
    bool offerRules = false;
    bool rules = false;
};

// A folder's menu: checking it; marking it read, emptying it or applying
// the rules to it; its place in Favourites and its folding. Empty groups
// are left out; nothing at all opens no menu.
QList<QList<Item>> folderItems(const FolderState &f);

// An account heading's menu: checking the account, and its folding when
// the heading folds.
QList<QList<Item>> accountItems(bool foldable);

// The menu of the Favourites heading: its folding.
QList<QList<Item>> favouritesItems();

// A folder of the account in the sidebar's order (its tree with nothing
// folded and no Favourites), with its depth in the tree.
struct Entry {
    Folder folder;
    int depth = 0;
};

// An entry of the Move To submenu.
struct Target {
    Folder folder;
    int depth = 0;
    // A message can go there (a selectable folder other than the current
    // one); a container stays as a disabled heading over its subfolders.
    bool enabled = false;
};

// The Move To submenu of a message in folder `current`, from its account's
// folders in the sidebar's order: everything but the outbox, the Drafts,
// an \All folder (role all) and an issue tracker's views (and entries
// without a folder, such as headings); the current folder and the
// containers disabled, and a container left out when none of its
// subfolders is listed.
QList<Target> moveTargets(const QList<Entry> &entries, const QString &current);

// The states that choose an item's label.
struct Labels {
    // Reply is Comment (an issue tracker's account).
    bool comment = false;
    // ToggleFlag is Unstar.
    bool flagged = false;
    // Trash is Cancel Sending.
    bool outbox = false;
    // EmptyFolder is Empty Junk.
    bool junk = false;
    // Favourite is Remove from Favourites.
    bool favourite = false;
    // Fold is Expand.
    bool collapsed = false;
    // OpenMessage opens, and CrmSave saves, this many rows (2 or more).
    int count = 0;
};

// An item's text; empty for None. Some carry a mnemonic underscore, as the
// same items do in the other clients' menus; the client shows it its own
// way.
QString label(const Catalog &tr, ItemId id, const Labels &l = Labels());

// A confirmation: its heading, its text and the label of the button that
// goes ahead.
struct Question {
    QString heading;
    QString body;
    QString confirm;
};

// Asks before EmptyFolder deletes the n messages the folder shows
// (folder.empty): for good, and only what Malachi Mail keeps, so it says
// that older messages kept on the server only stay there.
Question emptyQuestion(const Catalog &tr, bool junk, int n);

// The action of Move To in an error toast ("Could not …").
QString movingText(const Catalog &tr, int n);
// The action of Mark All as Read in an error toast.
QString markingReadText(const Catalog &tr);
// The action of EmptyFolder in an error toast.
QString emptyingText(const Catalog &tr, bool junk);

} // namespace contextmenu
} // namespace malachi
