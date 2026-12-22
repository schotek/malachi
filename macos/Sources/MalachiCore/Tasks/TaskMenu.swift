// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// menu.go: a row's context menu and the Tasks view's header line, shared
// by the clients that draw them (the Omarchy bridge's taskMenu and
// openTasksShown made them first). No msgid of its own.

extension Tasks {
    /// What an item of a row's menu does, in the menu's order.
    public enum MenuAction: Int, Sendable, CaseIterable {
        case toggle, edit, showInMail, delete
    }

    /// An item of a row's context menu. `section`: a group starts here;
    /// `checked`: the task is done (Done shows a check mark).
    public struct MenuItem: Sendable, Equatable {
        public var action: MenuAction
        public var label: String
        public var enabled = false
        public var section = false
        public var checked = false
    }

    /// A row's context menu: Done (checked on a done task; picking it
    /// switches the task), Edit Task, Show in Mail, and Delete Task in its
    /// own group. Each is enabled as its key works.
    public static func rowMenu(_ r: Row) -> [MenuItem] {
        let t = r.task
        return [
            MenuItem(action: .toggle, label: markDone, enabled: r.canToggle, checked: r.checked && !r.cancelled),
            MenuItem(action: .edit, label: editTask, enabled: canEdit(t)),
            MenuItem(action: .showInMail, label: showInMail,
                     enabled: t.link?.messageId.map { !$0.rawValue.isEmpty } ?? false),
            MenuItem(action: .delete, label: keyTitle(.delete), enabled: canDelete(t), section: true),
        ]
    }

    /// The shortcuts window's title of action `a` ("" when no key does it).
    public static func keyTitle(_ a: KeyAction) -> String {
        keys.first { $0.action == a }?.title ?? ""
    }

    /// Counts the rows of `sections` that are not done or cancelled.
    public static func openRows(_ sections: [Section]) -> Int {
        sections.reduce(0) { $0 + $1.rows.filter { !$0.checked }.count }
    }

    /// Counts the tasks of `ts` that are not closed.
    public static func openTasks(_ ts: [TaskItem]) -> Int {
        ts.filter { !isClosed($0) }.count
    }

    /// The line under the Tasks view's name in the window's bar: the
    /// scope and its open tasks, "Today · 4 tasks".
    public static func headerSubtitle(_ scope: String, open: Int) -> String {
        Cal.Text.dot(scope, taskCount(open))
    }

    /// The badge of a row that names the task's list where the view mixes
    /// lists: a smart group, or the search's results (`searching`); ""
    /// in a single list.
    public static func listBadge(_ r: Row, scope s: Scope, searching: Bool) -> String {
        if !searching, let l = s.list, !l.rawValue.isEmpty {
            return ""
        }
        return r.listName
    }
}
