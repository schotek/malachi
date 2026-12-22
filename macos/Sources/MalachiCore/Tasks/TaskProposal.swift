// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// proposal.go: the card of tasks the assistant proposed (U17, W4;
// docs/api.md §4.18): what the assistant panel shows for a propose_task
// result, from the daemon's proposal (assistant.taskProposalGet), never
// from the model's words. Nothing is created before Add (or Save in the
// editor Edit… opens). The card of events (`Cal.proposalCardOf`) is its
// model.

extension Tasks {
    /// The whole card.
    public struct ProposalCard: Sendable, Equatable {
        public var title: String
        /// The assistant's sentence of what this is ("" none).
        public var note: String
        /// Heads the list popup ("List:").
        public var listLabel: String
        public var items: [ProposalItemView] = []
        /// The primary button's title; `canAdd`: an open item and nothing
        /// being added.
        public var add = ""
        public var canAdd = false
        public var dismiss: String
        public var canDismiss = false
        /// Tasks are being added.
        public var busy = false
        /// The line of a card with nothing open, "" while something is.
        public var status = ""
        /// The button of a card with an added task ("" none).
        public var showInTasks = ""
    }

    /// One task of the card.
    public struct ProposalItemView: Sendable, Equatable {
        /// The item's index in the proposal (Edit…).
        public var index: Int
        public var title = ""
        /// The due date ("Fri 18 Dec"), "" none; `quote` the sentence it
        /// comes from, quoted ("" none), shown with the date.
        public var due = ""
        public var quote = ""
        /// "High" for an important task, "" otherwise.
        public var importance = ""
        /// The item's line after the user acted, "" while pending;
        /// `failed`: it is an error.
        public var state = ""
        public var failed = false
        /// Edit… is offered.
        public var canEdit = false
        /// The added task.
        public var taskId: TaskID?
    }

    /// An item's Edit… (the event card's msgid).
    public static var proposalEdit: String { Cal.proposalEdit }

    /// The card of a proposal the daemon no longer has.
    public static var proposalExpired: String { Cal.proposalExpired }

    /// The card's button to the first task added.
    public static var showInTasks: String { L10n.T("Show in Tasks") }

    /// The card of `p`; `now` and `env` give the due dates.
    public static func proposalCardOf(_ p: TaskProposal, now: Date, env: Env) -> ProposalCard {
        var c = ProposalCard(
            title: L10n.T("The assistant suggests adding to your tasks:"),
            note: Board.cleanLine(p.note ?? "", max: API.Limits.maxTaskProposalNote * 4),
            listLabel: L10n.T("List:"), dismiss: L10n.T("Dismiss"))
        var open = 0
        var busy = false
        var added = 0
        var edited = 0
        for (i, it) in p.items.enumerated() {
            switch it.state {
            case .pending, .failed: open += 1
            case .creating: busy = true
            case .created: added += 1
            case .edited: edited += 1
            default: break
            }
            c.items.append(proposalItem(i, it, now: now, env: env))
        }
        for i in c.items.indices {
            c.items[i].canEdit = c.items[i].canEdit && !busy
        }
        c.busy = busy
        c.canAdd = open > 0 && !busy
        c.canDismiss = c.canAdd
        c.add = open <= 1 ? L10n.T("Add to Tasks") : L10n.N("Add %d Task", "Add %d Tasks", open)
        if open == 0 && !busy {
            if added > 0 {
                c.status = L10n.T("Added to your tasks.")
            } else if edited > 0 {
                c.status = L10n.T("Created in the task editor.")
            } else {
                c.status = L10n.T("Dismissed.")
            }
        }
        if added > 0 {
            c.showInTasks = showInTasks
        }
        return c
    }

    static func proposalItem(_ i: Int, _ it: TaskProposalItem, now: Date, env: Env) -> ProposalItemView {
        let t = it.task
        var v = ProposalItemView(index: i, taskId: it.taskId)
        v.title = Board.cleanLine(t.title ?? "", max: API.Limits.maxTaskTitleBytes)
        v.due = dueText(t.due, now: now, env: env)
        let q = Board.cleanLine(it.quote ?? "", max: 1024)
        if !q.isEmpty && !v.due.isEmpty {
            v.quote = Board.Text.quoted(q)
        }
        if t.importance == .high {
            v.importance = importanceTitle(.high)
        }
        switch it.state {
        case .pending: v.canEdit = true
        case .creating: v.state = L10n.T("Adding…")
        case .created: v.state = L10n.T("Added")
        case .edited: v.state = L10n.T("Created in the task editor")
        case .dismissed: v.state = L10n.T("Dismissed")
        case .failed:
            v.canEdit = true
            v.failed = true
            v.state = L10n.T("Not added: %s", proposalError(it.error))
        default: break
        }
        return v
    }

    /// Why an item was not added, in the user's words.
    static func proposalError(_ e: EventProposalError?) -> String {
        if let e, let s = errorText(RPCError(code: e.code, message: "")) {
            return s
        }
        return L10n.T("The task list refused it.")
    }

    /// The lists the card's popup offers: the writable lists, with
    /// `chosen` kept first when it is not among them (yet).
    public static func proposalListsOf(_ lists: [TaskList], chosen: TaskListID?) -> [TaskList] {
        let out = writableLists(lists)
        guard let chosen, !chosen.rawValue.isEmpty, !out.contains(where: { $0.id == chosen }) else { return out }
        return [TaskList(id: chosen, kind: TaskListKind(""), name: chosen.rawValue, visible: false)] + out
    }

    /// New Task for item `index` of `p` (the card's Edit…): its title,
    /// notes, due date, reminder and importance, in `list` (the card's
    /// choice), linked to the message the assistant named. Nil when `p` has
    /// no such item.
    public static func fromProposalItem(_ p: TaskProposal, index: Int, list: TaskListID, now: Date, env: Env) -> Form? {
        guard index >= 0, index < p.items.count else { return nil }
        let it = p.items[index]
        var t = TaskItem(id: "", listId: list, title: it.task.title ?? "", notes: it.task.notes,
                         importance: it.task.importance ?? TaskImportance(""))
        if let d = it.task.due, !d.date.rawValue.isEmpty {
            t.due = d
        }
        t.remindAt = it.task.reminder?.at
        var f = formOf(t, now: now, env: env)
        f.listId = list
        if let m = it.message, !m.messageId.rawValue.isEmpty {
            f.message = m
            // The message's subject is not in the proposal: the quote
            // names it, else the chip's word.
            let q = Board.cleanLine(it.quote ?? "", max: API.Limits.maxTaskLinkSubjectBytes)
            f.messageSubject = q.isEmpty ? chipText(.message) : Board.Text.quoted(q)
        }
        return f
    }
}
