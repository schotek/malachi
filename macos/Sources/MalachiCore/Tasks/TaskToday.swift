// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// today_block.go: the board's Today page gets a block of today's tasks
// under "Today in the calendar": every open task that is overdue or due
// today on a row of its own, the overdue ones first, each with its due
// text and its list, under the heading "Tasks today". More than
// `blockShown` end in "+N", which opens the Tasks view's Today group; no
// block when no open task is overdue or due today.

extension Tasks {
    /// How many rows the block shows.
    public static let blockShown = 8

    /// The block of today's tasks.
    public struct Block: Sendable, Equatable {
        public var title: String
        /// The overdue tasks, then today's, in the Today group's order; at
        /// most `blockShown`.
        public var rows: [Row] = []
        /// "+2" for the tasks the block does not show ("" none).
        public var more = ""
    }

    /// The block for the Today group's tasks (task.list today); nil when
    /// no open task is overdue or due today.
    public static func blockOf(_ tasks: [TaskItem], lists: [TaskList], now: Date, env: Env) -> Block? {
        let z = env.zone
        let today = today(now, env)
        var due: [TaskItem] = []
        for t in tasks where !isClosed(t) {
            guard let d = resolveDue(t.due, z) else { continue }
            if d.day < today || Cal.sameDay(d.day, today, z) {
                due.append(t)
            }
        }
        if due.isEmpty {
            return nil
        }
        var b = Block(title: stripTitle)
        for sec in sections(due, scope: defaultScope, options: SectionOptions(now: now, env: env, lists: lists)) {
            for r in sec.rows where b.rows.count < blockShown {
                b.rows.append(r)
            }
        }
        let n = due.count - b.rows.count
        if n > 0 {
            b.more = "+\(n)"
        }
        return b
    }

    /// Heads the block.
    public static var stripTitle: String { L10n.T("Tasks Today") }
}
