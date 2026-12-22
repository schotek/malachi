// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// calendar_rows.go: the tasks with a due date in the week and the month
// (U5, W2): a dashed line with a check box under the day's all-day
// events, never in the time grid, at most one line per day. The week shows
// the first task and "+N tasks"; the month a single task, or "N tasks"
// when there are more. "Tasks in week and month" (on by default) turns
// them off; the Agenda stays without tasks.

extension Tasks {
    /// The default of "Tasks in week and month".
    public static let defaultTasksInCalendar = true

    /// task.list of the days [from, to) in the env's zone (the visible
    /// lists, open and done tasks).
    public static func rangeQuery(from: Date, to: Date, env: Env) -> TaskListParams {
        TaskListParams(from: Cal.dateOf(from, env.zone), to: Cal.dateOf(to, env.zone))
    }

    /// Tasks by their due day in the env's zone, each day open tasks first
    /// (in the list's order), then the closed ones; tasks without a due
    /// date are left out.
    public static func byDay(_ tasks: [TaskItem], env: Env) -> [CalendarDay: [TaskItem]] {
        let z = env.zone
        var out: [CalendarDay: [TaskItem]] = [:]
        for t in tasks {
            guard let d = resolveDue(t.due, z) else { continue }
            out[Cal.dateOf(d.day, z), default: []].append(t)
        }
        for (k, ts) in out {
            out[k] = stableSorted(ts, { a, b in compareInDay(a, b, z) })
        }
        return out
    }

    /// Open first (in the list's order), then closed (most recent first).
    static func compareInDay(_ a: TaskItem, _ b: TaskItem, _ z: TimeZone) -> Int {
        if isClosed(a) != isClosed(b) {
            return isClosed(a) ? 1 : -1
        }
        return isClosed(a) ? compareClosed(a, b) : compareOpen(a, b, z)
    }

    /// A day's one line of tasks.
    public struct CellLine: Sendable, Equatable {
        /// The task the line shows (its check box works); nil for the
        /// month's count line.
        public var row: Row?
        /// The task's title, or "3 tasks".
        public var text: String
        /// The day's tasks.
        public var count: Int
        /// The week's "+2 tasks" after the line ("" none).
        public var more = ""
        /// The count line's tasks are all done.
        public var allChecked = false
    }

    /// A day's line in the week's all-day strip: the first task and "+N
    /// tasks" for the rest; nil without tasks.
    public static func weekCell(_ day: [TaskItem], lists: [TaskList], now: Date, env: Env) -> CellLine? {
        guard let first = day.first else { return nil }
        let r = rowOf(first, lists: lists, now: now, env: env)
        var c = CellLine(row: r, text: r.title, count: day.count)
        if day.count > 1 {
            c.more = moreTasks(day.count - 1)
        }
        return c
    }

    /// A day's line in the month's cell: the task when it is the only one,
    /// else "N tasks"; nil without tasks.
    public static func monthCell(_ day: [TaskItem], lists: [TaskList], now: Date, env: Env) -> CellLine? {
        switch day.count {
        case 0:
            return nil
        case 1:
            let r = rowOf(day[0], lists: lists, now: now, env: env)
            return CellLine(row: r, text: r.title, count: 1)
        default:
            return CellLine(row: nil, text: taskCount(day.count), count: day.count, allChecked: day.allSatisfy(isClosed))
        }
    }

    /// "+2 tasks".
    public static func moreTasks(_ n: Int) -> String { L10n.N("+%d task", "+%d tasks", n) }

    /// "3 tasks".
    public static func taskCount(_ n: Int) -> String { L10n.N("%d task", "%d tasks", n) }

    /// The preference's row (W5).
    public static var tasksInCalendarTitle: String { L10n.T("Tasks in Week and Month") }

    /// The row of "Hide done tasks" (W5).
    public static var hideDoneTitle: String { L10n.T("Hide Done Tasks") }

    /// A choice of `hideDoneTitle`, "After 7 days" or "Never".
    public static func hideDoneChoice(_ days: Int) -> String {
        if days == hideDoneNever {
            return L10n.C("hide done tasks", "Never")
        }
        return L10n.N("After %d day", "After %d days", days)
    }
}
