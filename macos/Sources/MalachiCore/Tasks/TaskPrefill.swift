// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// prefill.go: where a new task comes from besides New Task: a message
// (Create Task…, U15) and a board case (Add to Tasks… at a to-do the
// assistant noted, To Tasks… at its deadline, U16). Each only fills the
// New Task window; nothing is created before Save. A message's subject is
// someone else's text (rule 3): only proposed, wholly selected, never
// read for a date, and the message's text never goes into the notes.

extension Tasks {
    /// The words of a reply or forward prefix (prefill.go `subjectPrefix`,
    /// `(?i)^\s*(re|fwd?|aw|wg|odp|sv|vs)\s*(\[\d+\])?\s*:\s*`): the English
    /// ones, the German, Czech and Nordic ones Outlook writes, with
    /// Outlook's counter ("Re[2]:"). Matched by hand on the bytes; Go's
    /// `\s` is ASCII whitespace.
    private static let prefixWords: [[UInt8]] = ["re", "fwd", "fw", "aw", "wg", "odp", "sv", "vs"].map { Array($0.utf8) }

    /// The length in bytes of the prefix `b` starts with, nil for none.
    static func subjectPrefixLength(_ b: [UInt8]) -> Int? {
        func space(_ c: UInt8) -> Bool { c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D }
        func skip(_ i: Int) -> Int {
            var i = i
            while i < b.count, space(b[i]) { i += 1 }
            return i
        }
        let start = skip(0)
        for w in prefixWords {
            guard start + w.count <= b.count,
                  zip(b[start..<start + w.count], w).allSatisfy({ ($0 | 0x20) == $1 && ($0 | 0x20) >= 0x61 })
            else { continue }
            var i = skip(start + w.count)
            if i < b.count, b[i] == UInt8(ascii: "[") {
                var j = i + 1
                while j < b.count, b[j] >= 0x30, b[j] <= 0x39 { j += 1 }
                if j > i + 1, j < b.count, b[j] == UInt8(ascii: "]") {
                    i = skip(j + 1)
                }
            }
            if i < b.count, b[i] == UInt8(ascii: ":") {
                return skip(i + 1)
            }
        }
        return nil
    }

    /// A subject without any number of Re:/Fwd: prefixes, cleaned to one
    /// line.
    public static func stripSubject(_ subject: String) -> String {
        var b = Array(Board.cleanLine(subject, max: API.Limits.maxTaskTitleBytes).utf8)
        while let n = subjectPrefixLength(b), n > 0 {
            b.removeFirst(n)
        }
        return String(decoding: b, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
    }

    /// The list a task made from something of `account` goes to: the
    /// account's Microsoft To Do Tasks list, else its first writable list,
    /// else the default list when it can be written, else the first
    /// writable list; nil when no list can be written.
    public static func listForAccount(_ lists: [TaskList], account: AccountID?) -> TaskListID? {
        let writable = writableLists(lists)
        if let account, !account.rawValue.isEmpty {
            if let l = writable.first(where: { $0.accountId == account && $0.wellKnown == .default }) {
                return l.id
            }
            if let l = writable.first(where: { $0.accountId == account }) {
                return l.id
            }
        }
        let def = defaultList(lists)
        if let l = writable.first(where: { $0.id == def }) {
            return l.id
        }
        return writable.first?.id
    }

    /// New Task for a message (or a collapsed conversation's newest
    /// message): the subject without its prefixes as the title, wholly
    /// selected; no due date; the list of the message's account, else the
    /// default; linked to the message.
    public static func fromMessage(subject: String, ref: MessageRef, lists: [TaskList]) -> Form {
        var f = newForm(listForAccount(lists, account: ref.accountId))
        f.title = stripSubject(subject)
        f.selectTitle = true
        f.message = ref
        f.messageSubject = Board.cleanLine(subject, max: API.Limits.maxTaskLinkSubjectBytes)
        return f
    }

    /// A case's title for a task: the assistant's own title, else the
    /// subject without its prefixes.
    static func caseTitle(_ c: Board.Case, _ a: Board.Annotation?) -> String {
        if let a {
            let t = Board.cleanLine(a.title, max: API.Limits.maxTaskTitleBytes)
            if !t.isEmpty {
                return t
            }
        }
        return stripSubject(c.subject)
    }

    /// New Task for the to-do number `item` the assistant noted on the
    /// case: its text as the title, selected; the list of the case's
    /// account; `boardCase` set for board.linkTask after Save. Nil when the
    /// notes do not count or have no such item.
    public static func fromCaseItem(_ c: Board.Case, annotated: Bool, item: Int, lists: [TaskList]) -> Form? {
        guard let a = Board.annotation(of: c, annotated: annotated), item >= 0, item < a.tasks.count else { return nil }
        let title = Board.cleanLine(a.tasks[item], max: API.Limits.maxTaskTitleBytes)
        guard !title.isEmpty else { return nil }
        var f = newForm(listForAccount(lists, account: c.account))
        f.title = title
        f.selectTitle = true
        f.boardCase = BoardLinkTaskParams(caseId: BoardCaseID(c.id.rawValue), taskId: "", source: .task, item: item)
        return f
    }

    /// New Task for the case's deadline: the case's title, the deadline's
    /// day (with its time where the list keeps one), and notes that say
    /// where it comes from — the board, the quoted sentence, the person and
    /// the date of the message — like the event of Add to Calendar…. Nil
    /// when the notes do not count or have no deadline.
    public static func fromCaseDue(_ c: Board.Case, annotated: Bool, lists: [TaskList], env: Env) -> Form? {
        guard let a = Board.annotation(of: c, annotated: annotated), let due = a.due else { return nil }
        let z = env.zone
        var f = newForm(listForAccount(lists, account: c.account))
        f.title = caseTitle(c, a)
        f.selectTitle = true
        if a.dueAllDay {
            f.dueDate = Cal.dateOf(due, TimeZone(identifier: "UTC")!)
        } else {
            f.dueDate = Cal.dateOf(due, z)
            if f.listId.flatMap({ listOf(lists, $0) }).map(keepsTime) ?? true {
                let p = Cal.parts(due, z)
                f.dueTime = String(format: "%02d:%02d", p.hour, p.minute)
                f.dueZone = TimeZoneID(z.identifier)
            }
        }
        var lines = [Board.Text.deadlineNotesHeading]
        let q = Board.cleanLine(a.dueQuote, max: 1024)
        if !q.isEmpty {
            lines.append(Board.Text.quoted(q))
        }
        var person = Board.cleanLine(c.person, max: 256)
        var when = ""
        if let id = a.dueMessage, !id.rawValue.isEmpty, let m = c.messages?.first(where: { $0.id == id }) {
            person = Board.cleanLine(m.from, max: 256)
            when = Cal.Text.dateTime(m.date, env)
        }
        let line = person.isEmpty || when.isEmpty ? person + when : Board.Text.personAndTime(person, when)
        if !line.isEmpty {
            lines.append(line)
        }
        f.notes = lines.joined(separator: "\n")
        f.boardCase = BoardLinkTaskParams(caseId: BoardCaseID(c.id.rawValue), taskId: "", source: .due)
        return f
    }
}
