// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// samples.go: the invented sample data of MALACHI_TASKS_SAMPLES, for
// layout checks without a daemon, after the wireframes W1–W4: the calendar
// samples' Work account (Microsoft 365) with its Tasks list and its
// read-only flagged e-mails, the Nextcloud account (CalDAV) with a
// Household list, and the local list. Every name and address is invented.
// `filter` answers task.list over them the way the daemon does, for the
// in-memory source.

extension Tasks {
    /// Sample list ids.
    public static let sampleTasksList: TaskListID = "tl_sample_tasks"
    public static let sampleFlaggedList: TaskListID = "tl_sample_flagged"
    public static let sampleHouseholdList: TaskListID = "tl_sample_household"

    /// The sample data of one moment.
    public struct Samples: Sendable, Equatable {
        public var lists: [TaskList] = []
        public var accounts: [TaskAccount] = []
        public var tasks: [TaskItem] = []
        /// The calendar samples' accounts (names, addresses, capabilities).
        public var mailAccounts: [Account] = []

        /// A sample account's name ("Work"), "" unknown.
        public func sampleAccountName(_ id: AccountID) -> String {
            mailAccounts.first { $0.id == id }?.config.name ?? ""
        }
    }

    /// The samples of `now`'s week in `z`.
    public static func sampleData(now: Date, zone z: TimeZone) -> Samples {
        let today = Cal.startOfDay(now, z)
        func day(_ n: Int) -> CalendarDay { Cal.dateOf(Cal.addDays(today, n, z), z) }
        func at(_ n: Int, _ h: Int, _ m: Int) -> Date {
            let p = Cal.parts(Cal.addDays(today, n, z), z)
            return Cal.date(p.year, p.month, p.day, h, m, in: z)
        }
        let synced = now.addingTimeInterval(-2 * 60)
        let created = now.addingTimeInterval(-72 * 3600)
        // The week's days after today, so that This Week has a task on any
        // day but Sunday; Sunday's falls into Later.
        let wd = Cal.parts(today, z).weekday
        let inWeek = wd == .saturday || wd == .sunday ? 0 : 1
        var s = Samples(mailAccounts: Cal.sampleData(now: now, zone: z).accounts)
        s.lists = [
            TaskList(id: sampleTasksList, accountId: Cal.sampleWork, kind: .graph, name: "Tasks", color: "#1f6feb",
                     wellKnown: .default, visible: true, isDefault: true, lastSyncAt: synced),
            TaskList(id: sampleFlaggedList, accountId: Cal.sampleWork, kind: .graph, name: "Flagged E-mails",
                     color: "#d4a72c", readOnly: true, wellKnown: .flaggedEmails, visible: false, lastSyncAt: synced),
            TaskList(id: sampleHouseholdList, accountId: Cal.sampleNextcloud, kind: .caldav, name: "Household",
                     color: "#1a7f37", visible: true, lastSyncAt: synced),
            TaskList(id: .local, kind: .local, visible: true),
        ]
        s.accounts = [
            TaskAccount(accountId: Cal.sampleWork, kind: .graph, sync: true, status: .idle, lastSync: synced),
            TaskAccount(accountId: Cal.sampleNextcloud, kind: .caldav, sync: true, status: .idle, lastSync: synced),
        ]
        let jana = Address(name: "Jana Nováková", address: "jana@example.org")
        let lists = s.lists
        func task(_ id: TaskID, _ list: TaskListID, _ title: String) -> TaskItem {
            TaskItem(id: id, listId: list, accountId: listOf(lists, list)?.accountId, title: title, status: .open,
                     importance: .normal, version: "1", created: created, modified: created)
        }
        var overdue = task("tk_sample_offer", sampleTasksList, "Send the offer for the licence extension")
        overdue.due = TaskDue(date: day(-4))
        overdue.remindAt = at(-4, 9, 0)
        overdue.importance = .high
        overdue.hasNotes = true
        overdue.notes = "Price list: https://example.com/pricing\nTwo more seats from January."
        overdue.links = ["https://example.com/pricing"]
        overdue.link = TaskLink(accountId: Cal.sampleWork, rfcMessageId: "offer.1@example.org", messageId: "msg_sample_offer",
                                subject: "Re: Licence extension", from: jana)

        var call = task("tk_sample_call", sampleTasksList, "Call the supplier")
        call.due = TaskDue(date: day(0))
        var invoice = task("tk_sample_invoice", .local, "Check the invoice")
        invoice.due = TaskDue(date: day(0), time: "14:00")
        invoice.link = TaskLink(accountId: Cal.sampleWork, subject: "Invoice 2026-118", caseId: "c_sample_invoice", caseState: .you)
        var plants = task("tk_sample_plants", sampleHouseholdList, "Water the plants")
        plants.due = TaskDue(date: day(0))
        plants.recurrence = Recurrence(frequency: .weekly, interval: 1)
        plants.readOnly = true
        plants.readOnlyReason = .recurring

        var report = task("tk_sample_report", sampleTasksList, "Prepare the quarterly report")
        report.due = TaskDue(date: day(inWeek))
        var later = task("tk_sample_renew", sampleHouseholdList, "Renew the parking permit")
        later.due = TaskDue(date: day(27))
        let nodate = task("tk_sample_books", .local, "Read the new style guide")
        var ideas = task("tk_sample_ideas", sampleTasksList, "Collect ideas for the team day")
        ideas.importance = .low
        ideas.subtaskCount = 3

        var done = task("tk_sample_done", sampleTasksList, "Book the meeting room")
        done.status = .done
        done.due = TaskDue(date: day(0))
        done.completedAt = now.addingTimeInterval(-3600)
        var doneOld = task("tk_sample_done_old", sampleHouseholdList, "Pay the electricity bill")
        doneOld.status = .done
        doneOld.completedAt = now.addingTimeInterval(-3 * 24 * 3600)

        var flagged = task("tk_sample_flagged", sampleFlaggedList, "Re: Conference programme")
        flagged.readOnly = true
        flagged.readOnlyReason = .flaggedEmails

        s.tasks = [overdue, call, invoice, plants, report, later, nodate, ideas, done, doneOld, flagged]
        for i in s.lists.indices {
            s.lists[i].openCount = s.tasks.filter { $0.listId == s.lists[i].id && !isClosed($0) }.count
        }
        return s
    }

    /// Whether `t` is in group `g` at `now` (the daemon's rule): today =
    /// open and due today or earlier, overdue = before today, upcoming =
    /// after today, noDate = without a due date, open = every open, done =
    /// done or cancelled.
    public static func inGroup(_ t: TaskItem, _ g: TaskGroup, now: Date, env: Env) -> Bool {
        if g == .done {
            return isClosed(t)
        }
        if isClosed(t) {
            return false
        }
        let d = resolveDue(t.due, env.zone)
        let today = today(now, env)
        switch g {
        case .today: return d.map { $0.day <= today } ?? false
        case .overdue: return d.map { $0.day < today } ?? false
        case .upcoming: return d.map { $0.day > today } ?? false
        case .noDate: return d == nil
        default: return true
        }
    }

    /// The smart groups' counts over the visible lists.
    public static func countsOf(_ tasks: [TaskItem], lists: [TaskList], now: Date, env: Env) -> TaskGroupCounts {
        var c = TaskGroupCounts()
        for t in tasks {
            guard let l = listOf(lists, t.listId), l.visible else { continue }
            if inGroup(t, .today, now: now, env: env) { c.today += 1 }
            if inGroup(t, .overdue, now: now, env: env) { c.overdue += 1 }
            if inGroup(t, .upcoming, now: now, env: env) { c.upcoming += 1 }
            if inGroup(t, .noDate, now: now, env: env) { c.noDate += 1 }
        }
        return c
    }

    /// Answers task.list `p` over `tasks`: the group or the days [from,
    /// to), the lists (the visible ones unless named or `includeHidden`),
    /// without notes and links like the daemon's lists, in the daemon's
    /// order (open by due date, done most recent first).
    public static func filter(_ tasks: [TaskItem], lists: [TaskList], _ p: TaskListParams, now: Date, env: Env) -> [TaskItem] {
        let z = env.zone
        let named = p.listIds ?? []
        var out: [TaskItem] = []
        for var t in tasks {
            guard let l = listOf(lists, t.listId) else { continue }
            if !named.isEmpty && !named.contains(t.listId) {
                continue
            }
            if named.isEmpty && !(p.includeHidden ?? false) && !l.visible {
                continue
            }
            let from = p.from?.rawValue ?? ""
            let to = p.to?.rawValue ?? ""
            if !from.isEmpty || !to.isEmpty {
                guard let d = resolveDue(t.due, z) else { continue }
                let k = Cal.dateOf(d.day, z).rawValue
                if !from.isEmpty && k < from || !to.isEmpty && k >= to {
                    continue
                }
            } else if let g = p.group, !g.rawValue.isEmpty, !inGroup(t, g, now: now, env: env) {
                continue
            }
            t.notes = nil
            t.links = nil
            out.append(t)
        }
        return stableSorted(out) { a, b in compareInDay(a, b, z) }
    }

    /// The id of the n-th task the in-memory source creates.
    public static func sampleID(_ n: Int) -> TaskID { TaskID("tk_new_\(n)") }
}
