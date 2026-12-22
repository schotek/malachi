// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// due.go: a task's due date, a day with a wall-clock time only where the
// source keeps one (`TaskDue`). The day decides the sections and whether
// a task is overdue (only a day before today is: a time later today is
// still today); the texts are relative where the wireframes show them
// ("today", "tomorrow"), else the short date with the weekday.

extension Tasks {
    /// A due date resolved in a zone.
    public struct Due: Sendable, Equatable {
        /// The due day's midnight in the zone.
        public var day: Date
        /// The due instant when the due date has a time; nil for a day.
        public var at: Date?
    }

    /// `d` in `z`: the day of its date, or the day of its instant (its time
    /// in its own zone, a floating time in `z`); nil for nil or an
    /// unreadable date or time. A zone the system does not know counts as
    /// floating.
    public static func resolveDue(_ d: TaskDue?, _ z: TimeZone) -> Due? {
        guard let d, !d.date.rawValue.isEmpty, let day = Cal.parseDate(d.date, z) else { return nil }
        guard let time = d.time, !time.isEmpty else { return Due(day: day, at: nil) }
        guard let (h, m) = parseClock(time) else { return nil }
        var wall = z
        if let name = d.timeZone?.rawValue, !name.isEmpty, let l = TimeZone(identifier: name) {
            wall = l
        }
        let p = Cal.parts(day, z)
        let at = Cal.date(p.year, p.month, p.day, h, m, in: wall)
        return Due(day: Cal.startOfDay(at, z), at: at)
    }

    /// Reads "HH:MM" (00:00–23:59).
    public static func parseClock(_ s: String) -> (hour: Int, minute: Int)? {
        let b = Array(s.utf8)
        guard b.count == 5, b[2] == UInt8(ascii: ":") else { return nil }
        func digit(_ c: UInt8) -> Int? { c >= 0x30 && c <= 0x39 ? Int(c - 0x30) : nil }
        guard let h1 = digit(b[0]), let h2 = digit(b[1]), let m1 = digit(b[3]), let m2 = digit(b[4]) else { return nil }
        let h = h1 * 10 + h2
        let m = m1 * 10 + m2
        guard h <= 23, m <= 59 else { return nil }
        return (h, m)
    }

    /// `now`'s day in the env's zone.
    public static func today(_ now: Date, _ env: Env) -> Date { Cal.startOfDay(now, env.zone) }

    /// An open task due on a day before today.
    public static func isOverdue(_ t: TaskItem, now: Date, env: Env) -> Bool {
        if isClosed(t) {
            return false
        }
        guard let d = resolveDue(t.due, env.zone) else { return false }
        return d.day < today(now, env)
    }

    /// A done or cancelled task (an unknown status is open).
    public static func isClosed(_ t: TaskItem) -> Bool { t.status == .done || t.status == .cancelled }

    /// A short date with the weekday, "Fri 11 Dec"; with the year when it
    /// is not now's.
    public static func shortDateText(_ day: Date, now: Date, env: Env) -> String {
        if Cal.parts(day, env.zone).year != Cal.parts(now, env.zone).year {
            return yearDateText(day, env: env)
        }
        // TRANSLATORS: strftime format for a short date with the weekday and without the year, e.g. "Fri 11 Dec" (a task's due date).
        return env.date(day, L10n.T("%a %-d %b"))
    }

    /// A short date with the weekday and the year, "Fri 18 Dec 2026".
    public static func yearDateText(_ day: Date, env: Env) -> String {
        // TRANSLATORS: strftime format for a short date with the weekday and the year, e.g. "Fri 18 Dec 2026" (a task's due date).
        env.date(day, L10n.T("%a %-d %b %Y"))
    }

    /// "today", "tomorrow" or "yesterday" for those days, "" otherwise.
    static func relativeDay(_ day: Date, now: Date, env: Env) -> String {
        let t = today(now, env)
        let z = env.zone
        if Cal.sameDay(day, t, z) {
            return L10n.C("due", "today")
        }
        if Cal.sameDay(day, Cal.addDays(t, 1, z), z) {
            return L10n.C("due", "tomorrow")
        }
        if Cal.sameDay(day, Cal.addDays(t, -1, z), z) {
            return L10n.C("due", "yesterday")
        }
        return ""
    }

    /// Adds the due time to a day's text, "today · 10:00".
    static func withTime(_ text: String, _ d: Due, env: Env) -> String {
        guard let at = d.at else { return text }
        return Cal.Text.dot(text, Cal.Text.time(at, env))
    }

    /// A row's due date: "today", "tomorrow", "yesterday", else the short
    /// date, with the time when there is one; "" without a due date.
    public static func dueText(_ d: TaskDue?, now: Date, env: Env) -> String {
        guard let r = resolveDue(d, env.zone) else { return "" }
        var text = relativeDay(r.day, now: now, env: env)
        if text.isEmpty {
            text = shortDateText(r.day, now: now, env: env)
        }
        return withTime(text, r, env: env)
    }

    /// The detail's Due row (W3): the short date with the time, and
    /// "overdue" or "today" when it is so, "Fri 11 Dec · overdue".
    public static func dueDetailText(_ t: TaskItem, now: Date, env: Env) -> String {
        guard let r = resolveDue(t.due, env.zone) else { return noDueDate }
        let text = withTime(shortDateText(r.day, now: now, env: env), r, env: env)
        if isOverdue(t, now: now, env: env) {
            return Cal.Text.dot(text, L10n.T("overdue"))
        }
        if !isClosed(t), Cal.sameDay(r.day, today(now, env), env.zone) {
            return Cal.Text.dot(text, L10n.C("due", "today"))
        }
        return text
    }

    /// The Due row and field of a task without a due date.
    public static var noDueDate: String { L10n.T("No due date") }
}
