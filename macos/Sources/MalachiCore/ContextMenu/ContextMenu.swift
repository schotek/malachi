// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// What the right-click menus of the message list and of the sidebar
/// offer, in all three clients (ui/internal/contextmenu, ported 1:1): which
/// items, in which groups, and which of them are enabled. A right click on
/// a message selects it first, so the message menu acts on the selection
/// through the window's own actions; the sidebar's menu acts on the folder
/// or account clicked and leaves the selection alone. The views map the
/// item ids to their actions and put a separator between two groups.
public enum ContextMenu {
    /// contextmenu.ItemID (the Go ids "open", "edit" and "empty" are the
    /// case names here).
    public enum ItemID: String, Sendable, Hashable, CaseIterable {
        // The message menu.
        /// Opens the message in a window of its own, as a double click
        /// does; `edit` is the same for a message of the Drafts folder,
        /// which opens in the compose window.
        case openMessage
        case editDraft
        /// Prints the selection as the window's Print does (`Printing`; a
        /// conversation as one, several rows page by page); disabled over
        /// `Printing.maxMessages` rows.
        case print
        /// Comment on an issue tracker's account (`Labels.comment`).
        case reply
        case replyAll
        case forward
        /// Only when they apply; a conversation with read and unread
        /// members has both.
        case markRead
        case markUnread
        /// Star or Unstar (`Labels.flagged`).
        case toggleFlag
        /// The submenu of an issue's transitions.
        case changeStatus
        case archive
        /// The submenu of the account's folders (`moveTargets`).
        case moveTo
        case junk
        /// Move to Trash, or Cancel Sending in the outbox (`Labels.outbox`).
        case trash
        /// The submenu of the Assistant's actions on the message.
        case assistant
        /// Opens the Save to eWay-CRM dialog over the selection
        /// (`CRM.Dialog`); several rows save together.
        case crmSave
        /// `crmOpen`, `crmEditLinks` and `crmRemove` replace `crmSave` for
        /// one saved message: `CRM.savedMenu()`'s items, Remove after
        /// `CRM.removeQuestion`.
        case crmOpen
        case crmEditLinks
        case crmRemove
        /// Opens the rule editor prefilled from the message
        /// (`Rules.fromMessage`); one message of a mail account.
        case createRule
        /// Opens New Task prefilled from the message (`Tasks.fromMessage`);
        /// one message, not a Jira event.
        case createTask
        // The sidebar's menus.
        /// Synchronises the folder clicked, or the account from its heading.
        case checkMail
        /// folder.markRead.
        case markAllRead
        /// folder.empty: Empty Trash or Empty Junk (`Labels.junk`), always
        /// after `emptyQuestion`.
        case emptyFolder
        /// Add to or Remove from Favourites (`Labels.favourite`).
        case favourite
        /// Expand or Collapse (`Labels.collapsed`).
        case fold
        /// Runs the account's rules on the folder (rules.apply) after
        /// `Rules.applyQuestion`.
        case applyRules
    }

    /// contextmenu.Item.
    public struct Item: Sendable, Equatable {
        public var id: ItemID
        public var enabled: Bool

        public init(_ id: ItemID, _ enabled: Bool) {
            self.id = id
            self.enabled = enabled
        }
    }

    /// contextmenu.MessageState: what the window knows of the message row
    /// clicked (by then the selected one).
    public struct MessageState: Sendable, Equatable {
        /// How many rows are selected (0 and 1: one); `open`: Open in New
        /// Window can open them (several: at most `Selection.maxOpen`).
        public var count = 0
        public var open = false
        public var draft = false
        /// contextmenu.MessageState OfferPrint and Print: the client prints,
        /// and the selection can be printed now (at most
        /// `Printing.maxMessages` rows).
        public var offerPrint = false, print = false
        public var outbox = false
        /// What the account offers at all (`Capabilities.supported`, the
        /// outbox always offering Trash): the others are left out.
        public var offerReply = false, offerReplyAll = false, offerForward = false
        public var offerArchive = false, offerMove = false, offerJunk = false
        public var offerTrash = false
        /// What can be done now (the window's action rules): an offered item
        /// that cannot is disabled.
        public var reply = false, replyAll = false, forward = false
        public var markRead = false, markUnread = false
        public var toggleFlag = false
        public var archive = false, move = false, junk = false
        public var trash = false
        public var changeStatus = false
        public var assistant = false
        /// `CRM.offer(for:rows:)` of the selected rows (`shown`, `enabled`,
        /// `saved`; `setCrm`): the eWay-CRM items are left out unless
        /// offered, Save is disabled unless `crm`, and one saved message
        /// has the saved-state items instead of Save.
        public var offerCrm = false, crm = false, crmSaved = false
        /// Create Rule from Message… applies (a mail account's message
        /// outside the outbox, drafts and sent mail: `Rules.canCreateFrom`);
        /// it is offered for one row only.
        public var offerRule = false
        /// Create Task… applies (a message, not an issue's event:
        /// `Tasks.offersFromMessage`); it is offered for one row outside
        /// the outbox and the drafts only.
        public var offerTask = false
        /// contextmenu.MessageState.MixedAccounts: several rows of more
        /// than one account, which only the All Inboxes list allows
        /// (`Selection.combineAccounts`, `Unified`). Forward, Move To and
        /// Save to eWay-CRM, which need one account, stay in the menu but
        /// are disabled; the other items act per account.
        public var mixedAccounts = false

        public init() {}

        /// contextmenu.MessageState.SetCrm.
        public mutating func setCrm(_ o: CRM.Offer) {
            offerCrm = o.shown
            crm = o.enabled
            crmSaved = o.saved
        }

        /// The state of the window's action flags (`messageActionState`).
        public init(flags f: ActionFlags, draft: Bool, changeStatus: Bool, assistant: Bool) {
            count = f.count
            open = f.open
            self.draft = draft
            outbox = f.outbox
            offerReply = !f.unsupported.contains(.reply)
            offerReplyAll = !f.unsupported.contains(.replyAll)
            offerForward = !f.unsupported.contains(.forward)
            offerArchive = !f.unsupported.contains(.archive)
            offerMove = !f.unsupported.contains(.move)
            offerJunk = !f.unsupported.contains(.junk)
            offerTrash = !f.unsupported.contains(.trash)
            reply = f.reply
            replyAll = f.replyAll
            forward = f.forward
            markRead = f.markRead
            markUnread = f.markUnread
            toggleFlag = f.toggleFlag
            archive = f.archive
            move = f.move
            junk = f.junk
            trash = f.trash
            self.changeStatus = changeStatus
            self.assistant = assistant
            mixedAccounts = f.mixedAccounts
        }
    }

    /// contextmenu.MessageItems: opening and printing; answering; eWay-CRM; read, star
    /// and status; Create Task…; where the message goes; Create Rule from Message…; the
    /// Assistant. Empty groups are
    /// left out. For several rows Open opens each, Forward forwards them in
    /// one message, Save to eWay-CRM saves them together, and Reply, Reply
    /// All, Change Status and the saved-state eWay-CRM items are not
    /// offered. Several rows of several accounts (`mixedAccounts`) have
    /// Forward, Move To and Save to eWay-CRM disabled.
    public static func messageItems(_ state: MessageState) -> [[Item]] {
        var s = state
        let several = s.count > 1
        if several, s.mixedAccounts {
            s.forward = false
            s.move = false
            s.crm = false
        }
        let open = Item(s.draft && !several ? .editDraft : .openMessage, !several || s.open)
        var opening = [open]
        if s.offerPrint { opening.append(Item(.print, s.print)) }
        var answer: [Item] = []
        if s.offerReply, !several { answer.append(Item(.reply, s.reply)) }
        if s.offerReplyAll, !several { answer.append(Item(.replyAll, s.replyAll)) }
        if s.offerForward { answer.append(Item(.forward, s.forward)) }
        var crmItems: [Item] = []
        if s.offerCrm {
            crmItems = s.crmSaved && !several
                ? [Item(.crmOpen, true), Item(.crmEditLinks, true), Item(.crmRemove, true)]
                : [Item(.crmSave, s.crm)]
        }
        var mark: [Item] = []
        if s.markRead { mark.append(Item(.markRead, true)) }
        if s.markUnread { mark.append(Item(.markUnread, true)) }
        mark.append(Item(.toggleFlag, s.toggleFlag))
        if s.changeStatus, !several { mark.append(Item(.changeStatus, true)) }
        let task = s.offerTask && !several && !s.outbox && !s.draft ? [Item(.createTask, true)] : []
        var move: [Item] = []
        if s.offerArchive { move.append(Item(.archive, s.archive)) }
        if s.offerMove { move.append(Item(.moveTo, s.move)) }
        if s.offerJunk { move.append(Item(.junk, s.junk)) }
        if s.offerTrash || s.outbox { move.append(Item(.trash, s.trash)) }
        let rule = s.offerRule && !several && !s.outbox && !s.draft ? [Item(.createRule, true)] : []
        let assistant = s.assistant ? [Item(.assistant, true)] : []
        return [opening, answer, crmItems, mark, task, move, rule, assistant].filter { !$0.isEmpty }
    }

    /// contextmenu.FolderState: what the sidebar knows of the folder
    /// clicked.
    public struct FolderState: Sendable, Equatable {
        public var selectable = false
        public var role: FolderRole = .none
        /// The folder's own counts, not the badge.
        public var unread = 0, total = 0
        public var canDelete = false
        public var foldable = false
        /// Apply Rules… applies (a mail account's folder that holds
        /// messages, `Rules.canApplyIn`); `rules`: an enabled rule runs on
        /// the account's mail (`Rules.appliesToAccount`), else it is
        /// disabled.
        public var offerRules = false, rules = false

        public init(selectable: Bool = false, role: FolderRole = .none, unread: Int = 0, total: Int = 0,
                    canDelete: Bool = false, foldable: Bool = false, offerRules: Bool = false, rules: Bool = false) {
            self.selectable = selectable
            self.role = role
            self.unread = unread
            self.total = total
            self.canDelete = canDelete
            self.foldable = foldable
            self.offerRules = offerRules
            self.rules = rules
        }
    }

    /// contextmenu.FolderItems: checking it; marking it read, emptying it
    /// or applying the rules to it; its place in Favourites and its
    /// folding.
    public static func folderItems(_ f: FolderState) -> [[Item]] {
        let holds = f.selectable && f.role != .outbox
        var check: [Item] = [], act: [Item] = [], place: [Item] = []
        if holds {
            check.append(Item(.checkMail, true))
            act.append(Item(.markAllRead, f.unread > 0))
        }
        if f.selectable, f.role == .trash || f.role == .junk, f.canDelete {
            act.append(Item(.emptyFolder, f.total > 0))
        }
        if holds, f.offerRules, f.role != .drafts {
            act.append(Item(.applyRules, f.rules && f.total > 0))
        }
        if f.selectable { place.append(Item(.favourite, true)) }
        if f.foldable { place.append(Item(.fold, true)) }
        return [check, act, place].filter { !$0.isEmpty }
    }

    /// contextmenu.AccountItems: checking the account, and its folding when
    /// the heading folds.
    public static func accountItems(foldable: Bool) -> [[Item]] {
        [[Item(.checkMail, true)], foldable ? [Item(.fold, true)] : []].filter { !$0.isEmpty }
    }

    /// contextmenu.FavouritesItems: the Favourites heading's menu: its
    /// folding, the one thing the heading does (the section has no account
    /// to check, and its rows have menus of their own).
    public static func favouritesItems() -> [[Item]] {
        [[Item(.fold, true)]]
    }

    /// contextmenu.Entry: a folder of the account in the sidebar's order.
    public struct Entry: Sendable, Equatable {
        public var folder: Folder
        public var depth: Int

        public init(folder: Folder, depth: Int) {
            self.folder = folder
            self.depth = depth
        }
    }

    /// contextmenu.Target: an entry of the Move To submenu.
    public struct Target: Sendable, Equatable {
        public var folder: Folder
        public var depth: Int
        public var enabled: Bool
    }

    /// contextmenu.MoveTargets: everything but the outbox, the Drafts, an
    /// \All folder and an issue tracker's views; the current folder and the
    /// containers disabled, and a container left out when none of its
    /// subfolders is listed.
    public static func moveTargets(_ entries: [Entry], current: FolderID) -> [Target] {
        var kept: [Target] = []
        for e in entries {
            let f = e.folder
            if f.id.rawValue.isEmpty || f.virtual != nil { continue }
            if f.role == .outbox || f.role == .drafts || f.role == .all { continue }
            kept.append(Target(folder: f, depth: e.depth, enabled: f.selectable && f.id != current))
        }
        var out: [Target] = []
        var next = -1
        for t in kept.reversed() {
            if !t.folder.selectable && next <= t.depth { continue }
            out.append(t)
            next = t.depth
        }
        return out.reversed()
    }
}
