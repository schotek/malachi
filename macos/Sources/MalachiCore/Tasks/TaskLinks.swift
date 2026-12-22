// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// links.go: what a board case shows of the tasks made of it (U11, U16):
// beside each to-do the assistant noted, Add to Tasks… until the user made
// a task of it, then In Tasks (or In Tasks, done); beside the deadline To
// Tasks… next to Add to Calendar…, then the same mark. The case and the
// task are never kept in step. A done case offers nothing new.

extension Tasks {
    /// The state of a to-do or of the deadline of a case.
    public struct CaseMark: Sendable, Equatable {
        /// Add to Tasks… (To Tasks… at the deadline) is offered.
        public var offered = false
        /// The task made of it (nil none); `done` says it is done.
        public var task: TaskID?
        public var done = false

        public init(offered: Bool = false, task: TaskID? = nil, done: Bool = false) {
            self.offered = offered
            self.task = task
            self.done = done
        }
    }

    /// The mark of the case's to-do number `item` (an index into its
    /// annotation's tasks, `Board.taskItems`); the zero mark when the notes
    /// do not count or have no such item.
    public static func caseItemMark(_ c: Board.Case, annotated: Bool, item: Int) -> CaseMark {
        guard let a = Board.annotation(of: c, annotated: annotated), item >= 0, item < a.tasks.count else {
            return CaseMark()
        }
        if let l = a.taskLinks.first(where: { $0.item == item && !$0.taskId.rawValue.isEmpty }) {
            return CaseMark(task: l.taskId, done: l.done)
        }
        return CaseMark(offered: !c.visibility.isDone
            && !Board.cleanLine(a.tasks[item], max: API.Limits.maxTaskTitleBytes).isEmpty)
    }

    /// The mark of the case's deadline; the zero mark when the notes do
    /// not count or have no deadline.
    public static func caseDueMark(_ c: Board.Case, annotated: Bool) -> CaseMark {
        guard let a = Board.annotation(of: c, annotated: annotated), a.due != nil else { return CaseMark() }
        if let t = a.dueTask, !t.rawValue.isEmpty {
            return CaseMark(task: t, done: a.dueTaskDone)
        }
        return CaseMark(offered: !c.visibility.isDone)
    }

    /// A made task's mark: In Tasks, or In Tasks, done; "" when no task
    /// was made.
    public static func markText(_ m: CaseMark) -> String {
        guard m.task != nil else { return "" }
        return m.done ? inTasksDone : inTasks
    }

    /// The detail's line under the message a task was made from when
    /// Malachi Mail keeps no copy of it: Show in Mail has nothing to show.
    public static var messageNotStored: String { L10n.T("This message is not stored in Malachi Mail.") }

    /// The case's menu item beside "Add Deadline to Calendar…".
    public static var deadlineToTasksMenu: String { L10n.T("Add Deadline to Tasks…") }
}
