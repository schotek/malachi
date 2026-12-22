// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// sidebar.go: the Calendar sidebar's Tasks group (W1): the smart groups
// with their counts, then the task lists with a checkbox, a colour and the
// kind capsule; the server's lists in the daemon's order, the local list
// last.

extension Tasks {
    /// A smart group's row.
    public struct GroupRow: Sendable, Equatable {
        public var scope: Scope
        public var title: String
        /// The open tasks in the group (Today counts the overdue ones
        /// too); `countShown` is false for Done and for zero.
        public var count = 0
        public var countShown = false
        /// How many of Today's are overdue.
        public var overdue = 0
        public var selected = false
    }

    /// A task list's row (also Settings').
    public struct ListRow: Sendable, Equatable {
        public var scope: Scope
        public var list: TaskList
        public var id: TaskListID
        public var accountId: AccountID?
        public var title: String
        public var capsule: String
        public var color: String
        /// The checkbox.
        public var visible: Bool
        public var readOnly: Bool
        public var isDefault: Bool
        public var openCount: Int
        public var selected = false
    }

    /// The group.
    public struct Sidebar: Sendable, Equatable {
        public var heading: String
        public var groups: [GroupRow] = []
        public var listsHeading: String
        public var lists: [ListRow] = []
    }

    /// The group for the lists and counts of taskList.list, with `sel`
    /// marked.
    public static func sidebarOf(_ lists: [TaskList], counts: TaskGroupCounts, selected sel: Scope) -> Sidebar {
        var s = Sidebar(heading: viewTitle, listsHeading: listsHeading)
        for g in smartGroups {
            var row = GroupRow(scope: groupScope(g), title: groupTitle(g), selected: sel.list == nil && sel.group == g)
            switch g {
            case .open:
                row.count = counts.today + counts.upcoming + counts.noDate
                row.overdue = counts.overdue
            case .today:
                row.count = counts.today
                row.overdue = counts.overdue
            case .upcoming: row.count = counts.upcoming
            case .noDate: row.count = counts.noDate
            default: break
            }
            row.countShown = g != .done && row.count > 0
            s.groups.append(row)
        }
        for l in sidebarLists(lists) {
            var r = listRowOf(l)
            r.selected = sel.list == l.id
            s.lists.append(r)
        }
        return s
    }

    /// Lists in the sidebar's order: the server's in the daemon's order
    /// (account by account), the local list last.
    public static func sidebarLists(_ lists: [TaskList]) -> [TaskList] {
        let isLocal = { (l: TaskList) in l.kind == .local || l.id == .local }
        return lists.filter { !isLocal($0) } + lists.filter(isLocal)
    }

    /// A list's row.
    public static func listRowOf(_ l: TaskList) -> ListRow {
        ListRow(scope: listScope(l.id), list: l, id: l.id, accountId: l.accountId, title: listName(l),
                capsule: capsule(l.kind), color: l.color, visible: l.visible, readOnly: l.readOnly,
                isDefault: l.isDefault, openCount: l.openCount)
    }

    /// The list new tasks go to: the one marked default, else the local
    /// list, else nil.
    public static func defaultList(_ lists: [TaskList]) -> TaskListID? {
        lists.first(where: \.isDefault)?.id ?? lists.first { $0.id == .local }?.id
    }

    /// The lists a new task may go to: not read only, not Microsoft To
    /// Do's flagged e-mails.
    public static func writableLists(_ lists: [TaskList]) -> [TaskList] {
        sidebarLists(lists).filter { !$0.readOnly && $0.wellKnown != .flaggedEmails }
    }

    /// A list whose tasks keep a due time: not Microsoft To Do.
    public static func keepsTime(_ l: TaskList) -> Bool { l.kind != .graph }
}
