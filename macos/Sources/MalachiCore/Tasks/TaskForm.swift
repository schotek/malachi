// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// editor.go: the New Task / Edit Task window's model (W3, right): the
// form, its choices, its validation and what it sends (task.create's full
// input, task.update's patch of the changed fields only). The title is
// required; the due date is a day, with a time only on a list that keeps
// one (not Microsoft To Do); repetition is read only; a task never moves
// between lists. Nothing is stored before Save.

extension Tasks {
    /// The hour of the day-based reminders ("at 9:00").
    public static let reminderHour = 9

    /// A choice of the Remind field.
    public enum ReminderChoice: Int, Sendable, CaseIterable {
        case none
        /// On the due day at `reminderHour`.
        case dueDay
        /// The day before the due day at `reminderHour`.
        case dayBefore
        /// At the due time (a due date with a time).
        case atDueTime
        /// Tomorrow at `reminderHour` (a task without a due date).
        case tomorrow
        /// The task's own reminder, which is none of the others, kept.
        case kept
    }

    /// What the editor holds.
    public struct Form: Sendable, Equatable {
        public var listId: TaskListID?
        /// As typed; `input` trims it.
        public var title = ""
        /// "" = none; `dueTime` "HH:MM" or "" for the day; `dueZone` the
        /// task's own zone of the time ("" = floating).
        public var dueDate: CalendarDay = ""
        public var dueTime = ""
        public var dueZone: TimeZoneID = ""
        /// The choice; `keptReminder` the instant of `.kept`.
        public var reminder = ReminderChoice.none
        public var keptReminder: Date?
        public var importance: TaskImportance = .normal
        public var notes = ""
        /// The message a new task is made from (removable);
        /// `messageSubject` its subject for display.
        public var message: MessageRef?
        public var messageSubject = ""
        /// The board case a new task is made from: board.linkTask's
        /// parameters without the task, sent after task.create.
        public var boardCase: BoardLinkTaskParams?
        /// The editor opens with the whole title selected (a title
        /// proposed from someone else's text, U15).
        public var selectTitle = false

        public init(listId: TaskListID?) {
            self.listId = listId
        }

        /// The due date as the API takes it; nil without one.
        public var due: TaskDue? {
            guard !dueDate.rawValue.isEmpty else { return nil }
            return TaskDue(date: dueDate, time: dueTime.isEmpty ? nil : dueTime,
                           timeZone: dueTime.isEmpty || dueZone.rawValue.isEmpty ? nil : dueZone)
        }

        /// Choice `c`'s instant; nil for none or a choice the due date
        /// does not allow.
        func reminderOf(_ c: ReminderChoice, now: Date, env: Env) -> Date? {
            let z = env.zone
            func at(_ day: Date) -> Date {
                let p = Cal.parts(day, z)
                return Cal.date(p.year, p.month, p.day, reminderHour, 0, in: z)
            }
            let d = resolveDue(due, z)
            switch c {
            case .dueDay: return d.map { at($0.day) }
            case .dayBefore: return d.map { at(Cal.addDays($0.day, -1, z)) }
            case .atDueTime: return d?.at
            case .tomorrow: return at(Cal.addDays(today(now, env), 1, z))
            case .kept: return keptReminder
            case .none: return nil
            }
        }

        /// The reminder the form sends; nil = none.
        public func reminderAt(now: Date, env: Env) -> Date? {
            reminderOf(reminder, now: now, env: env)
        }

        /// Changes the due date ("" removes it with its time) and keeps the
        /// reminder valid.
        public mutating func setDueDate(_ d: CalendarDay) {
            dueDate = d
            if d.rawValue.isEmpty {
                dueTime = ""
            }
            fitReminder()
        }

        /// Changes the due time ("" = the day).
        public mutating func setDueTime(_ t: String) {
            dueTime = dueDate.rawValue.isEmpty ? "" : t
            fitReminder()
        }

        mutating func fitReminder() {
            if reminderChoices(self).contains(reminder) {
                return
            }
            reminder = reminder == .atDueTime && !dueDate.rawValue.isEmpty ? .dueDay : .none
        }

        /// The ✕ of "From message": the task is made without the link.
        public mutating func removeMessage() {
            message = nil
            messageSubject = ""
        }

        /// task.create's input: every field the form has.
        public func input(now: Date, env: Env) -> TaskInput {
            var input = TaskInput(title: title.trimmingCharacters(in: .whitespacesAndNewlines))
            let n = notes.trimmingCharacters(in: .whitespacesAndNewlines)
            if !n.isEmpty {
                input.notes = n
            }
            input.due = due
            if let at = reminderAt(now: now, env: env) {
                input.reminder = TaskReminder(at: at)
            }
            input.importance = importance.rawValue.isEmpty ? .normal : importance
            return input
        }

        /// task.update's input: only what changed from `orig` (the form of
        /// the task as it was opened, or as the server has it after a
        /// conflict). Empty = nothing changed.
        public func patch(_ orig: Form, now: Date, env: Env) -> TaskInput {
            var input = TaskInput()
            let trim = { (s: String) in s.trimmingCharacters(in: .whitespacesAndNewlines) }
            if trim(title) != trim(orig.title) {
                input.title = trim(title)
            }
            if trim(notes) != trim(orig.notes) {
                input.notes = trim(notes)
            }
            if dueDate != orig.dueDate || dueTime != orig.dueTime || (!dueTime.isEmpty && dueZone != orig.dueZone) {
                input.due = due ?? TaskDue(date: "")
            }
            let a = reminderAt(now: now, env: env)
            let b = orig.reminderAt(now: now, env: env)
            if a != b {
                input.reminder = TaskReminder(at: a)
            }
            if importance != orig.importance {
                input.importance = importance
            }
            return input
        }
    }

    /// An empty new task in `list`.
    public static func newForm(_ list: TaskListID?) -> Form { Form(listId: list) }

    /// The form of an existing task, its reminder matched to a choice when
    /// it is one (else kept).
    public static func formOf(_ t: TaskItem, now: Date, env: Env) -> Form {
        var f = Form(listId: t.listId)
        f.title = Board.cleanLine(t.title, max: API.Limits.maxTaskTitleBytes)
        f.notes = cleanNotes(t.notes ?? "")
        f.importance = t.importance.rawValue.isEmpty ? .normal : t.importance
        if let d = t.due, !d.date.rawValue.isEmpty {
            f.dueDate = d.date
            f.dueTime = d.time ?? ""
            f.dueZone = d.timeZone ?? ""
        }
        if let r = t.remindAt {
            f.reminder = .kept
            f.keptReminder = r
            for c in reminderChoices(f) where c != .kept && c != .none {
                if let at = f.reminderOf(c, now: now, env: env), at == r {
                    f.reminder = c
                    f.keptReminder = nil
                    break
                }
            }
        }
        return f
    }

    /// The Remind field's choices for the form's due date: None, then on
    /// the due day, the day before and at the due time (with a time) — or
    /// tomorrow without a due date — and the kept reminder.
    public static func reminderChoices(_ f: Form) -> [ReminderChoice] {
        var out: [ReminderChoice] = [.none]
        if !f.dueDate.rawValue.isEmpty {
            out += [.dueDay, .dayBefore]
            if !f.dueTime.isEmpty {
                out.append(.atDueTime)
            }
        } else {
            out.append(.tomorrow)
        }
        if f.keptReminder != nil {
            out.append(.kept)
        }
        return out
    }

    /// A choice's text in the Remind field.
    public static func reminderChoiceTitle(_ c: ReminderChoice, form f: Form, now: Date, env: Env) -> String {
        let nine = Cal.Text.time(Cal.date(2000, 1, 1, reminderHour, 0, in: env.zone), env)
        switch c {
        case .dueDay: return L10n.T("On the due day at %s", nine)
        case .dayBefore: return L10n.T("The day before at %s", nine)
        case .atDueTime: return L10n.T("At the due time")
        case .tomorrow: return L10n.T("Tomorrow at %s", nine)
        case .kept: return reminderText(f.keptReminder, due: f.due, now: now, env: env)
        case .none: return noReminder
        }
    }

    /// The Due field's text, "Fri 18 Dec 2026", with the time;
    /// `noDueDate` without one.
    public static func dueFieldText(_ f: Form, env: Env) -> String {
        guard let r = resolveDue(f.due, env.zone) else { return noDueDate }
        return withTime(yearDateText(r.day, env: env), r, env: env)
    }

    /// Something Save refuses.
    public enum Problem: Int, Sendable, CaseIterable {
        case titleRequired, titleTooLong, notesTooLong, badDate, badTime
        /// A time on a list that keeps the day only.
        case timeNotKept
        /// No list, or one that cannot be written.
        case noList
    }

    /// A problem's line under the form.
    public static func problemText(_ p: Problem) -> String {
        switch p {
        case .titleTooLong: return L10n.T("The title is too long.")
        case .notesTooLong: return L10n.T("The notes are too long.")
        case .badDate: return L10n.T("The due date is not valid.")
        case .badTime: return L10n.T("The due time is not valid.")
        case .timeNotKept: return L10n.T("This list keeps only the due day, not a time.")
        case .noList: return L10n.T("Choose a task list that can be changed.")
        case .titleRequired: return L10n.T("Enter a title.")
        }
    }

    /// What Save would refuse for `f` in `lists`, in the order of the
    /// form's fields.
    public static func validate(_ f: Form, lists: [TaskList]) -> [Problem] {
        var out: [Problem] = []
        let title = f.title.trimmingCharacters(in: .whitespacesAndNewlines)
        if title.isEmpty {
            out.append(.titleRequired)
        } else if title.utf8.count > API.Limits.maxTaskTitleBytes {
            out.append(.titleTooLong)
        }
        let l = f.listId.flatMap { listOf(lists, $0) }
        if l == nil || l!.readOnly || l!.wellKnown == .flaggedEmails {
            out.append(.noList)
        }
        if !f.dueDate.rawValue.isEmpty, f.dueDate.parts == nil {
            out.append(.badDate)
        }
        if !f.dueTime.isEmpty {
            if parseClock(f.dueTime) == nil {
                out.append(.badTime)
            } else if let l, !keepsTime(l) {
                out.append(.timeNotKept)
            }
        }
        if f.notes.utf8.count > API.Limits.maxTaskNotesBytes {
            out.append(.notesTooLong)
        }
        return out
    }

    /// A patch that changes nothing.
    public static func emptyPatch(_ p: TaskInput) -> Bool {
        p.title == nil && p.notes == nil && p.due == nil && p.reminder == nil && p.importance == nil
    }

    /// The fields the user may change (what a conflict keeps).
    public struct Changed: OptionSet, Sendable, Hashable {
        public let rawValue: Int
        public init(rawValue: Int) { self.rawValue = rawValue }

        public static let title = Changed(rawValue: 1 << 0)
        public static let due = Changed(rawValue: 1 << 1)
        public static let reminder = Changed(rawValue: 1 << 2)
        public static let importance = Changed(rawValue: 1 << 3)
        public static let notes = Changed(rawValue: 1 << 4)
        public static let message = Changed(rawValue: 1 << 5)
    }

    /// The form after a conflict: the server's task with the fields the
    /// user changed taken from `mine`.
    public static func merge(server: Form, mine: Form, changed: Changed) -> Form {
        var out = server
        if changed.contains(.title) {
            out.title = mine.title
        }
        if changed.contains(.due) {
            out.dueDate = mine.dueDate
            out.dueTime = mine.dueTime
            out.dueZone = mine.dueZone
        }
        if changed.contains(.reminder) {
            out.reminder = mine.reminder
            out.keptReminder = mine.keptReminder
        }
        if changed.contains(.importance) {
            out.importance = mine.importance
        }
        if changed.contains(.notes) {
            out.notes = mine.notes
        }
        out.message = mine.message
        out.messageSubject = mine.messageSubject
        out.boardCase = mine.boardCase
        out.fitReminder()
        return out
    }

    /// The List field's choices: a new task any writable list, an existing
    /// one only its own (tasks do not move between lists).
    public static func listChoices(_ f: Form, lists: [TaskList], editing: Bool) -> [TaskList] {
        if editing {
            return f.listId.flatMap { listOf(lists, $0) }.map { [$0] } ?? []
        }
        return writableLists(lists)
    }

    /// The editor's line under a read-only Repeat field.
    public static var repeatFieldNote: String { L10n.T("Repetition can be set only where the task list lives.") }

    /// What closing the editor with changes asks: Save, Discard or Cancel.
    public static func closeQuestion(editing: Bool) -> Cal.Question {
        Cal.Question(
            heading: editing ? L10n.T("Save the Changes to This Task?") : L10n.T("Save the New Task?"),
            body: L10n.T("If you don’t save, your changes are lost."), confirm: L10n.T("Save"),
            alternative: L10n.T("Discard"))
    }

    /// What deleting `t` asks: from the local list it goes from this
    /// computer, from a server's list from there too.
    public static func deleteQuestion(_ t: TaskItem, lists: [TaskList]) -> Cal.Question {
        var q = Cal.Question(heading: L10n.T("Delete “%s”?", cleanTitle(t.title)), confirm: L10n.T("Delete"))
        if let l = listOf(lists, t.listId), l.kind != .local, l.id != .local {
            q.body = L10n.T("The task will be deleted from %s for every app that shows it.", listWithCapsule(l))
        } else {
            q.body = L10n.T("The task will be deleted from this computer.")
        }
        return q
    }
}
