// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Pure rules of the tasks' entry points outside the Tasks view that live
// only in the Omarchy client's Go bridge (the macOS client's reference):
// omarchy/gobridge/board_tasks.go (a board case's to-dos with their
// marks), assistant_tasks.go (the controls of the proposal card and
// "Show in Tasks"). Nothing here is in ui/internal/tasks.

import Foundation

extension Tasks {
    /// A to-do of a board case's detail with its link to the tasks
    /// (board_tasks.go `BoardTaskItem`).
    public struct CaseTaskItem: Sendable, Equatable {
        /// "• " and the to-do as the detail shows it.
        public var text: String
        /// Its index into the annotation's `tasks` (what board.linkTask
        /// names); nil when the notes do not count.
        public var item: Int?
        /// Add to Tasks… is offered.
        public var offered = false
        /// "In Tasks" / "In Tasks, done" ("" none).
        public var inTasks = ""
    }

    /// The to-dos `detailTasks` of a case's detail (`Board.Detail.tasks`)
    /// with their marks (board_tasks.go caseTaskItems); `canOpen`: the
    /// tasks can be opened at all (the calendar's part runs).
    public static func caseTaskItems(_ detailTasks: [String], case c: Board.Case?, annotated: Bool, canOpen: Bool = true)
        -> [CaseTaskItem]
    {
        let items = c.flatMap { Board.taskItems($0, annotated: annotated) } ?? []
        return detailTasks.enumerated().map { i, t in
            var it = CaseTaskItem(text: "• " + t)
            if let c, i < items.count {
                it.item = items[i]
                let m = caseItemMark(c, annotated: annotated, item: items[i])
                it.offered = m.offered && canOpen
                it.inTasks = markText(m)
            }
            return it
        }
    }

    /// What "Show in Tasks" of a proposal card reveals
    /// (assistant_tasks.go showProposedTask): the list the tasks went to
    /// (nil keeps the scope on show) with the first task added selected;
    /// nil while none was added.
    public static func proposalReveal(_ p: TaskProposal) -> (scope: Scope?, task: TaskID)? {
        guard let it = p.items.first(where: { $0.state == .created && !($0.taskId?.rawValue.isEmpty ?? true) }),
              let id = it.taskId
        else { return nil }
        let scope = p.listId.rawValue.isEmpty ? nil : listScope(p.listId)
        return (scope, id)
    }

    /// What a click on a case's mark In Tasks (In Tasks, done) reveals
    /// (ui/internal/window/tasks_links.go revealCaseTask): the Open group
    /// with the task selected, the Done group for a done one, where it is
    /// listed whatever its list and due date; nil while no task was made.
    public static func caseMarkReveal(_ m: CaseMark) -> (scope: Scope, task: TaskID)? {
        guard let id = m.task, !id.rawValue.isEmpty else { return nil }
        return (groupScope(m.done ? .done : .open), id)
    }

    /// The controls of a proposal card beyond `ProposalCard`
    /// (assistant_tasks.go taskCard).
    public struct ProposalControls: Sendable, Equatable {
        /// The list popup's choices (`proposalListsOf`) and the chosen one.
        public var lists: [TaskList] = []
        public var list: TaskListID?
        /// The popup works: Add works and there is a choice.
        public var listEnabled = false
        /// Add and Dismiss show while they work or the card is busy.
        public var showAdd = false
        public var showDismiss = false
        /// "Show in Tasks" ("" while busy or before a task was added).
        public var showInTasks = ""
    }

    /// The controls of `card` with the task lists known and the list the
    /// user chose (else the proposal's).
    public static func proposalControls(_ card: ProposalCard, lists: [TaskList], chosen: TaskListID?) -> ProposalControls {
        let choices = proposalListsOf(lists, chosen: chosen)
        return ProposalControls(
            lists: choices, list: chosen, listEnabled: card.canAdd && choices.count > 1, showAdd: card.canAdd || card.busy,
            showDismiss: card.canDismiss || card.busy, showInTasks: card.busy ? "" : card.showInTasks)
    }

    /// The scope a click on the board's block of today's tasks reveals
    /// (board_tasks.go openTodayTasks).
    public static var todayScope: Scope { groupScope(.today) }
}
