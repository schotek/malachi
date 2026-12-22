// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// list.go: the Tasks view's list (W1): what the sidebar chose (a smart
// group or a list), what the view asks task.list for, and the sections
// of rows it shows in their order.

extension Tasks {
    /// What the Tasks view shows: a smart group across the visible lists,
    /// or one list (`list` set, `group` ignored).
    public struct Scope: Sendable, Hashable {
        public var group: TaskGroup
        public var list: TaskListID?

        public init(group: TaskGroup = .today, list: TaskListID? = nil) {
            self.group = group
            self.list = list
        }

        /// The scope as one string ("group:today", "list:tl_…").
        public var key: String {
            if let list {
                return "list:" + list.rawValue
            }
            return "group:" + group.rawValue
        }
    }

    /// The Today group.
    public static var defaultScope: Scope { Scope(group: .today) }

    /// A smart group.
    public static func groupScope(_ g: TaskGroup) -> Scope { Scope(group: g) }

    /// One list.
    public static func listScope(_ id: TaskListID) -> Scope { Scope(group: "", list: id) }

    /// Reads `Scope.key`; `defaultScope` for anything else.
    public static func parseScope(_ key: String) -> Scope {
        if key.hasPrefix("list:"), key.count > 5 {
            return listScope(TaskListID(String(key.dropFirst(5))))
        }
        if key.hasPrefix("group:") {
            let g = TaskGroup(String(key.dropFirst(6)))
            if smartGroups.contains(g) {
                return groupScope(g)
            }
        }
        return defaultScope
    }

    /// The sidebar's smart groups in their order (W1).
    public static let smartGroups: [TaskGroup] = [.open, .today, .upcoming, .noDate, .done]

    /// A smart group's name.
    public static func groupTitle(_ g: TaskGroup) -> String {
        switch g {
        case .upcoming: return L10n.C("tasks", "Upcoming")
        case .noDate: return L10n.C("tasks", "No Date")
        case .done: return L10n.C("tasks", "Done")
        case .overdue: return sectionTitle(.overdue)
        case .open: return L10n.C("tasks", "All Tasks")
        default: return L10n.C("tasks", "Today")
        }
    }

    /// The task.list requests of the scope, without zone and page (the
    /// source adds them): a list and All Tasks ask their open and their
    /// done tasks; Today asks today's and the done ones (for Done Today);
    /// the other groups themselves.
    public static func queries(_ s: Scope) -> [TaskListParams] {
        if let list = s.list {
            return [
                TaskListParams(group: .open, listIds: [list], includeHidden: true),
                TaskListParams(group: .done, listIds: [list], includeHidden: true),
            ]
        }
        if s.group == .open {
            return [TaskListParams(group: .open), TaskListParams(group: .done)]
        }
        if s.group == .today || s.group.rawValue.isEmpty {
            return [TaskListParams(group: .today), TaskListParams(group: .done)]
        }
        return [TaskListParams(group: s.group)]
    }

    /// A section of the list, in their order.
    public enum SectionKind: Int, Sendable, CaseIterable, Comparable {
        case overdue, today, thisWeek, later, noDate, doneToday, done

        public static func < (a: SectionKind, b: SectionKind) -> Bool { a.rawValue < b.rawValue }
    }

    /// A section's heading.
    public static func sectionTitle(_ k: SectionKind) -> String {
        switch k {
        case .overdue: return L10n.C("tasks", "Overdue")
        case .today: return groupTitle(.today)
        case .thisWeek: return L10n.C("tasks", "This Week")
        case .later: return L10n.C("tasks", "Later")
        case .noDate: return groupTitle(.noDate)
        case .doneToday: return L10n.C("tasks", "Done Today")
        case .done: return groupTitle(.done)
        }
    }

    /// What a row's chip says the task comes from.
    public enum ChipKind: Int, Sendable, CaseIterable {
        /// Made from a message (a link with a Message-ID).
        case message
        /// Made from a board case.
        case boardCase
        /// A repeating task.
        case repeats
    }

    /// A row's small label.
    public struct Chip: Sendable, Equatable {
        public var kind: ChipKind
        public var text: String
    }

    /// A chip's text.
    public static func chipText(_ k: ChipKind) -> String {
        switch k {
        case .boardCase: return L10n.C("task chip", "case")
        case .repeats: return L10n.C("task chip", "repeats")
        case .message: return L10n.C("task chip", "message")
        }
    }

    /// One task of the list (W1), also the base of the calendar's lines.
    public struct Row: Sendable, Equatable {
        /// The task as the source has it (id, list, version for writes).
        public var task: TaskItem
        public var id: TaskID
        /// Cleaned plain text, `untitledTask` when empty.
        public var title: String
        /// Done or cancelled; `cancelled`: closed without being done.
        public var checked = false
        public var cancelled = false
        /// The check box works; else `toggleNote` says why.
        public var canToggle = false
        public var toggleNote = ""
        public var chips: [Chip] = []
        /// `dueText` ("" none); `overdue` marks it.
        public var due = ""
        public var overdue = false
        /// High importance.
        public var important = false
        /// The list's colour ("" unknown list) and name.
        public var color = ""
        public var listName = ""
        public var hasNotes = false
        /// "3 subtasks" ("" none).
        public var subtasks = ""

        public init(task: TaskItem, title: String = "") {
            self.task = task
            self.id = task.id
            self.title = title
        }
    }

    /// A heading with its rows.
    public struct Section: Sendable, Equatable {
        public var kind: SectionKind
        public var title: String
        public var rows: [Row]

        public init(kind: SectionKind, title: String, rows: [Row]) {
            self.kind = kind
            self.title = title
            self.rows = rows
        }
    }

    /// The value of "hide done tasks after" that keeps them.
    public static let hideDoneNever = 0

    /// The choices of "Hide done tasks after" in days (W5).
    public static let hideDoneChoices = [1, 7, 30, hideDoneNever]

    /// The default of that preference.
    public static let defaultHideDoneDays = 7

    /// What the sections are made with.
    public struct SectionOptions: Sendable {
        public var now: Date
        public var env: Env
        /// The first day of the week (This Week ends before the next one).
        public var weekStart: Cal.Weekday
        /// Hides the tasks done more than that many days ago in a list's
        /// Done section (`hideDoneNever` keeps them); the Done group shows
        /// every one.
        public var hideDoneDays: Int
        /// Give the rows their colour and name.
        public var lists: [TaskList]

        public init(now: Date, env: Env, weekStart: Cal.Weekday = .sunday, hideDoneDays: Int = 0, lists: [TaskList] = []) {
            self.now = now
            self.env = env
            self.weekStart = weekStart
            self.hideDoneDays = hideDoneDays
            self.lists = lists
        }
    }

    /// When a closed task was closed: `completedAt`, else `modified`.
    static func closedAt(_ t: TaskItem) -> Date? {
        t.completedAt ?? t.modified
    }

    /// The scope's sections, empty ones left out: the open tasks by their
    /// due day (Overdue, Today, This Week, Later, No Date), then the
    /// closed ones (Done Today, and in a list Done within `hideDoneDays`;
    /// the Done group one Done section with all). A task listed twice is
    /// shown once.
    public static func sections(_ tasks: [TaskItem], scope s: Scope, options o: SectionOptions) -> [Section] {
        let z = o.env.zone
        let today = today(o.now, o.env)
        let weekEnd = Cal.addDays(Cal.startOfWeek(today, o.weekStart, z), 7, z)
        var buckets: [SectionKind: [TaskItem]] = [:]
        var seen = Set<TaskID>()
        for t in tasks {
            if !seen.insert(t.id).inserted {
                continue
            }
            if isClosed(t) {
                let at = closedAt(t)
                if s.list == nil && s.group == .done {
                    buckets[.done, default: []].append(t)
                } else if let at, at >= today {
                    buckets[.doneToday, default: []].append(t)
                } else if s.list != nil || s.group == .open,
                          o.hideDoneDays == hideDoneNever
                            || at.map({ $0 >= Cal.addDays(today, -o.hideDoneDays, z) }) == true
                {
                    buckets[.done, default: []].append(t)
                }
                continue
            }
            let k: SectionKind
            if let d = resolveDue(t.due, z) {
                if d.day < today {
                    k = .overdue
                } else if d.day == today {
                    k = .today
                } else if d.day < weekEnd {
                    k = .thisWeek
                } else {
                    k = .later
                }
            } else {
                k = .noDate
            }
            buckets[k, default: []].append(t)
        }
        var out: [Section] = []
        for k in SectionKind.allCases {
            guard var ts = buckets[k], !ts.isEmpty else { continue }
            if k >= .doneToday {
                ts = stableSorted(ts, compareClosed)
            } else {
                ts = stableSorted(ts) { compareOpen($0, $1, z) }
            }
            out.append(Section(kind: k, title: sectionTitle(k), rows: ts.map { rowOf($0, lists: o.lists, now: o.now, env: o.env) }))
        }
        return out
    }

    /// High before normal before low.
    static func importanceRank(_ i: TaskImportance) -> Int {
        switch i {
        case .high: return 0
        case .low: return 2
        default: return 1
        }
    }

    /// The order of open tasks: by due day (none last), a day before a
    /// time on the same day, by time, then high importance first, then
    /// the older first (created), then title and id.
    public static func compareOpen(_ a: TaskItem, _ b: TaskItem, _ z: TimeZone) -> Int {
        let da = resolveDue(a.due, z)
        let db = resolveDue(b.due, z)
        if (da == nil) != (db == nil) {
            return da != nil ? -1 : 1
        }
        if let da, let db {
            let c = compare(da.day, db.day)
            if c != 0 {
                return c
            }
            if (da.at == nil) != (db.at == nil) {
                return da.at == nil ? -1 : 1
            }
            if let x = da.at, let y = db.at {
                let c = compare(x, y)
                if c != 0 {
                    return c
                }
            }
        }
        let c = compare(importanceRank(a.importance), importanceRank(b.importance))
        if c != 0 {
            return c
        }
        let cc = compareCreated(a, b)
        if cc != 0 {
            return cc
        }
        let ct = compareBytes(a.title.lowercased(), b.title.lowercased())
        return ct != 0 ? ct : compareBytes(a.id.rawValue, b.id.rawValue)
    }

    /// The older first, a task without a time last.
    static func compareCreated(_ a: TaskItem, _ b: TaskItem) -> Int {
        switch (a.created, b.created) {
        case (nil, nil): return 0
        case (nil, _): return 1
        case (_, nil): return -1
        case let (x?, y?): return compare(x, y)
        }
    }

    /// The most recently closed first.
    static func compareClosed(_ a: TaskItem, _ b: TaskItem) -> Int {
        let c = compare(closedAt(b) ?? .distantPast, closedAt(a) ?? .distantPast)
        return c != 0 ? c : compareBytes(a.id.rawValue, b.id.rawValue)
    }

    /// The list of `id` among `lists`.
    public static func listOf(_ lists: [TaskList], _ id: TaskListID) -> TaskList? {
        lists.first { $0.id == id }
    }

    /// A task's row.
    public static func rowOf(_ t: TaskItem, lists: [TaskList], now: Date, env: Env) -> Row {
        var r = Row(task: t, title: cleanTitle(t.title))
        r.checked = isClosed(t)
        r.cancelled = t.status == .cancelled
        r.due = dueText(t.due, now: now, env: env)
        r.overdue = isOverdue(t, now: now, env: env)
        r.important = t.importance == .high
        r.hasNotes = t.hasNotes || !(t.notes ?? "").isEmpty
        r.canToggle = canToggle(t)
        if !r.canToggle {
            r.toggleNote = readOnlyText(readOnlyReason(t))
        }
        if let l = listOf(lists, t.listId) {
            r.color = l.color
            r.listName = listName(l)
        }
        if let link = t.link, !(link.rfcMessageId ?? "").isEmpty {
            r.chips.append(Chip(kind: .message, text: chipText(.message)))
        }
        if let link = t.link, let c = link.caseId, !c.rawValue.isEmpty {
            r.chips.append(Chip(kind: .boardCase, text: chipText(.boardCase)))
        }
        if t.recurrence != nil {
            r.chips.append(Chip(kind: .repeats, text: chipText(.repeats)))
        }
        if t.subtaskCount > 0 {
            r.subtasks = subtaskText(t.subtaskCount)
        }
        return r
    }

    /// Counts a task's subtasks (kept, not shown one by one).
    public static func subtaskText(_ n: Int) -> String {
        L10n.N("%d subtask", "%d subtasks", n)
    }

    /// `t`'s reason, cancelled for a cancelled task without one.
    static func readOnlyReason(_ t: TaskItem) -> TaskReadOnlyReason? {
        if (t.readOnlyReason?.rawValue ?? "").isEmpty && t.status == .cancelled {
            return .cancelled
        }
        return t.readOnlyReason
    }

    /// A check box that works: not read only and not cancelled.
    public static func canToggle(_ t: TaskItem) -> Bool { !t.readOnly && t.status != .cancelled }

    /// Edit: not read only and not cancelled.
    public static func canEdit(_ t: TaskItem) -> Bool { !t.readOnly && t.status != .cancelled }

    /// Delete: not read only (a repeating task is refused by the daemon
    /// as well).
    public static func canDelete(_ t: TaskItem) -> Bool { !t.readOnly }

    /// The rows' ids in the order shown (what the arrows walk).
    public static func rowOrder(_ sections: [Section]) -> [TaskID] {
        sections.flatMap { $0.rows.map(\.id) }
    }

    /// The row of `id` in `sections`.
    public static func findRow(_ sections: [Section], _ id: TaskID) -> Row? {
        for s in sections {
            if let r = s.rows.first(where: { $0.id == id }) {
                return r
            }
        }
        return nil
    }

    /// The selection after the rows changed: `sel` when it is still there,
    /// else the first row after it in the old order that is still there,
    /// else the nearest before it; nil when none is.
    public static func reconcile(previous prev: [TaskID], now: [TaskID], selected sel: TaskID?) -> TaskID? {
        guard let sel, !sel.rawValue.isEmpty else { return nil }
        if now.contains(sel) {
            return sel
        }
        guard let i = prev.firstIndex(of: sel) else { return nil }
        for id in prev[(i + 1)...] where now.contains(id) {
            return id
        }
        for j in stride(from: i - 1, through: 0, by: -1) where now.contains(prev[j]) {
            return prev[j]
        }
        return nil
    }

    /// The id `delta` (±1) rows from `current`, clamped to the ends;
    /// without a current (or one not in order) the first for a step
    /// forward and the last for a step back; nil for no rows.
    public static func moveSelection(_ order: [TaskID], current: TaskID?, delta: Int) -> TaskID? {
        guard !order.isEmpty else { return nil }
        guard let current, let i = order.firstIndex(of: current) else {
            return delta < 0 ? order.last : order.first
        }
        return order[min(max(i + delta, 0), order.count - 1)]
    }
}
