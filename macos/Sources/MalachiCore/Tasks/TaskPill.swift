// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// pill.go: the message list's pill of a message or conversation with an
// open linked task (U19), and where Create Task… is offered (U15).

extension Tasks {
    /// The list pill of message `s`: `taskPill` while an open task is
    /// linked to it, else "".
    public static func messagePill(_ s: MessageSummary) -> String {
        s.hasTask ? taskPill : ""
    }

    /// The list pill of conversation `t`: `taskPill` while a member in
    /// scope has an open linked task, else "".
    public static func threadPill(_ t: ThreadSummary) -> String {
        t.taskCount > 0 ? taskPill : ""
    }

    /// Whether Create Task… is offered for message `s`: not in the outbox
    /// or the drafts, and not for an issue's event (a Jira comment or
    /// description is a message like any other).
    public static func offersFromMessage(_ s: MessageSummary, outbox: Bool, drafts: Bool) -> Bool {
        if outbox || drafts || s.id.rawValue.isEmpty {
            return false
        }
        return s.issue == nil || s.issue?.item != .event
    }
}
