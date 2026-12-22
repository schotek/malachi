// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// detail.go: the task detail (W3, left), shown like an event's detail:
// the check box with the title, the rows List, Due, Remind, Repeat and
// Importance, the notes as plain text with their http(s) links as buttons
// (each opened through "Open this link?"), the message the task was made
// from and the board case, and why the task cannot be changed.

extension Tasks {
    /// A field of the detail and the editor.
    public enum FieldLabel: Int, Sendable, CaseIterable {
        case title, list, due, remind, `repeat`, importance, notes, message, boardCase
    }

    /// A field's label.
    public static func labelText(_ f: FieldLabel) -> String {
        switch f {
        case .title: return L10n.C("task field", "Title")
        case .list: return L10n.C("task field", "List")
        case .due: return L10n.C("task field", "Due")
        case .remind: return L10n.C("task field", "Remind")
        case .repeat: return L10n.C("task field", "Repeat")
        case .importance: return L10n.C("task field", "Importance")
        case .notes: return L10n.C("task field", "Notes")
        case .message: return L10n.C("task field", "From Message")
        case .boardCase: return L10n.C("task field", "Board Case")
        }
    }

    /// An importance's name.
    public static func importanceTitle(_ i: TaskImportance) -> String {
        switch i {
        case .low: return L10n.C("importance", "Low")
        case .high: return L10n.C("importance", "High")
        default: return L10n.C("importance", "Normal")
        }
    }

    /// The editor's choices in their order.
    public static let importances: [TaskImportance] = [.low, .normal, .high]

    /// The Repeat row of a task that does not repeat.
    public static var noRepeat: String { L10n.T("Does not repeat") }

    /// The Repeat row: `noRepeat`, or the rule's sentence from the due day
    /// (else the day it was made, else today).
    public static func repeatText(_ t: TaskItem, now: Date, env: Env) -> String {
        guard let r = t.recurrence else { return noRepeat }
        var start = today(now, env)
        if let d = resolveDue(t.due, env.zone) {
            start = d.day
        } else if let c = t.created {
            start = Cal.startOfDay(c, env.zone)
        }
        return Cal.recurrenceText(r, start: start, env: env)
    }

    /// The Remind row and choice without a reminder.
    public static var noReminder: String { L10n.C("reminder", "None") }

    /// When a reminder at `at` fires, seen from the due date: "On the due
    /// day at 9:00", "The day before at 9:00", else the short date with
    /// the time.
    public static func reminderText(_ at: Date?, due: TaskDue?, now: Date, env: Env) -> String {
        guard let at else { return noReminder }
        let z = env.zone
        let clock = Cal.Text.time(at, env)
        if let d = resolveDue(due, z) {
            let day = Cal.startOfDay(at, z)
            if day == d.day {
                return L10n.T("On the due day at %s", clock)
            }
            if day == Cal.addDays(d.day, -1, z) {
                return L10n.T("The day before at %s", clock)
            }
        }
        return L10n.T("%s at %s", shortDateText(at, now: now, env: env), clock)
    }

    /// A labelled row of the detail.
    public struct DetailRow: Sendable, Equatable {
        public var field: FieldLabel
        public var label: String
        public var value: String
        /// Shown as a warning (an overdue due date).
        public var warn = false
        /// The list's colour (the List row's dot).
        public var color = ""
    }

    /// The message a task was made from.
    public struct MessageLink: Sendable, Equatable {
        public var label: String
        /// Cleaned; `line` the sender, "Jana Nováková".
        public var subject: String
        public var line = ""
        public var accountId: AccountID?
        /// A stored copy; `canShow` is false without one.
        public var messageId: MessageID?
        public var canShow: Bool
        /// Why Show in Mail is not offered ("" when it is).
        public var note = ""
    }

    /// The board case a task was made from.
    public struct CaseLink: Sendable, Equatable {
        public var label: String
        public var caseId: BoardCaseID
        /// The case's state ("Waiting for You", with "Done" when done).
        public var state = ""
        /// The linked message's subject when known.
        public var subject: String
        public var done: Bool
    }

    /// The detail's content.
    public struct Detail: Sendable, Equatable {
        public var task: TaskItem
        public var title: String
        public var checked = false
        public var cancelled = false
        public var canToggle = false
        /// Why the task cannot be changed ("" it can).
        public var readOnly = ""
        public var rows: [DetailRow] = []
        /// Heads Notes (plain text, "" none); `links` are its http(s) links.
        public var notesLabel = ""
        public var notes = ""
        public var links: [String] = []
        /// "3 subtasks" ("" none): kept, only counted.
        public var subtasks = ""
        public var message: MessageLink?
        public var boardCase: CaseLink?
        public var canEdit = false
        public var canDelete = false
        public var canShowInMail = false
    }

    /// A task's detail (as task.get returns it, with notes and link).
    public static func detailOf(_ t: TaskItem, lists: [TaskList], now: Date, env: Env) -> Detail {
        var d = Detail(task: t, title: cleanTitle(t.title))
        d.checked = isClosed(t)
        d.cancelled = t.status == .cancelled
        d.canToggle = canToggle(t)
        d.canEdit = canEdit(t)
        d.canDelete = canDelete(t)
        if !canEdit(t) {
            d.readOnly = readOnlyText(readOnlyReason(t))
        }
        if let l = listOf(lists, t.listId) {
            d.rows.append(DetailRow(field: .list, label: labelText(.list), value: listWithCapsule(l), color: l.color))
        }
        d.rows += [
            DetailRow(field: .due, label: labelText(.due), value: dueDetailText(t, now: now, env: env),
                      warn: isOverdue(t, now: now, env: env)),
            DetailRow(field: .remind, label: labelText(.remind), value: reminderText(t.remindAt, due: t.due, now: now, env: env)),
            DetailRow(field: .repeat, label: labelText(.repeat), value: repeatText(t, now: now, env: env)),
            DetailRow(field: .importance, label: labelText(.importance), value: importanceTitle(t.importance)),
        ]
        if t.subtaskCount > 0 {
            d.subtasks = subtaskText(t.subtaskCount)
        }
        let n = cleanNotes(t.notes ?? "")
        if !n.isEmpty {
            d.notesLabel = labelText(.notes)
            d.notes = n
            d.links = safeLinks(t.links ?? [])
        }
        if let l = t.link {
            let subject = Board.cleanLine(l.subject ?? "", max: API.Limits.maxTaskLinkSubjectBytes)
            if !(l.rfcMessageId ?? "").isEmpty {
                let stored = l.messageId.map { !$0.rawValue.isEmpty } ?? false
                var m = MessageLink(label: labelText(.message), subject: subject, accountId: l.accountId,
                                    messageId: stored ? l.messageId : nil, canShow: stored)
                if let from = l.from {
                    m.line = Board.cleanLine(from.name ?? "", max: API.Limits.maxTaskLinkSubjectBytes)
                    if m.line.isEmpty {
                        m.line = Board.cleanLine(from.address, max: API.Limits.maxTaskLinkSubjectBytes)
                    }
                }
                if !m.canShow {
                    m.note = messageNotStored
                }
                d.message = m
                d.canShowInMail = m.canShow
            }
            if let id = l.caseId, !id.rawValue.isEmpty {
                var c = CaseLink(label: labelText(.boardCase), caseId: id, subject: subject, done: l.caseDone)
                if let s = l.caseState.flatMap({ Board.State(rawValue: $0.rawValue) }) {
                    c.state = Board.Text.stateName(s)
                }
                if l.caseDone {
                    c.state = c.state.isEmpty ? Board.Text.done : Cal.Text.dot(c.state, Board.Text.done)
                }
                d.boardCase = c
            }
        }
        return d
    }

    /// Bounds the links shown under the notes.
    static let maxLinks = 20

    /// The http(s) links of `links` (the daemon's, found in the notes),
    /// cleaned, without duplicates, at most `maxLinks`; anything else is
    /// dropped.
    public static func safeLinks(_ links: [String]) -> [String] {
        var out: [String] = []
        var seen = Set<String>()
        for raw in links {
            let s = Board.cleanLine(raw, max: 2048)
            if s.isEmpty || s.contains(where: { " <>\"".contains($0) }) || seen.contains(s) {
                continue
            }
            guard let u = URLComponents(string: s), let scheme = u.scheme?.lowercased(), scheme == "http" || scheme == "https",
                  let host = u.host, !host.isEmpty
            else { continue }
            seen.insert(s)
            out.append(s)
            if out.count == maxLinks {
                break
            }
        }
        return out
    }
}
