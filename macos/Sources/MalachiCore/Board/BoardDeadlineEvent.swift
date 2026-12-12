// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// A deadline the assistant found in a case, put into the calendar on the
// user's request (port of ui/internal/board/deadline_event.go): Add to
// Calendar… opens the New Event window filled by `deadlineEvent`; saving
// it creates the event (event.create) and the client links it to the case
// (`BoardSource.linkEvent`, board.linkEvent). Nothing is ever created
// without that window being saved (docs/plans/board-deadline-calendar.md).

extension Board {
    /// How long the event of a deadline with a time is: it ends at the
    /// deadline (deadline_event.go `DeadlineEventMinutes`).
    public static let deadlineEventMinutes = 30

    /// How long the event of a time something begins at (`dueStarts`) is:
    /// it starts then (deadline_event.go `DeadlineStartEventMinutes`).
    public static let deadlineStartEventMinutes = 60

    /// Whether a case offers Add to Calendar… for its deadline: its
    /// annotation counts and has one, no event is linked to it yet, and
    /// the case is not done. A deadline in the past is offered too.
    public static func deadlineOffered(_ c: Case, annotated: Bool) -> Bool {
        guard let a = annotation(of: c, annotated: annotated), a.due != nil else { return false }
        return a.dueEvent == nil && !c.visibility.isDone
    }

    /// The event made of the case's deadline, nil when none (or the notes
    /// do not count).
    public static func deadlineLinked(_ c: Case, annotated: Bool) -> EventID? {
        guard let a = annotation(of: c, annotated: annotated), a.due != nil else { return nil }
        return a.dueEvent
    }

    /// The New Event window's content for the case's deadline (nil when it
    /// has none that counts): the case's title; a day is an all-day event
    /// on it, a time an event of `deadlineEventMinutes` ending at it in
    /// `calendar`'s zone, the time an event begins (`dueStarts`) one of
    /// `deadlineStartEventMinutes` starting at it; the calendar's default
    /// alert; no attendees. The
    /// notes, plain text, say where it comes from: the board, the quoted
    /// sentence, the person and the date of the message.
    public static func deadlineEvent(_ c: Case, annotated: Bool, calendar: Calendar = .current) -> EventInput? {
        guard let a = annotation(of: c, annotated: annotated), let due = a.due else { return nil }
        var title = cleanLine(a.title, max: Cap.title)
        if title.isEmpty {
            title = subjectText(cleanLine(c.subject, max: Cap.title))
        }
        var ev = EventInput(title: cleanLine(title, max: API.Limits.maxEventTitleBytes), allDay: false)
        if a.dueAllDay {
            var utc = Calendar(identifier: .gregorian)
            utc.timeZone = TimeZone(identifier: "UTC")!
            let p = utc.dateComponents([.year, .month, .day], from: due)
            let start = utc.date(from: p) ?? due
            let end = utc.date(byAdding: .day, value: 1, to: start) ?? start
            ev.allDay = true
            ev.startDate = CalendarDay(dayString(start, utc))
            ev.endDate = CalendarDay(dayString(end, utc))
        } else {
            let zone = calendar.timeZone
            var start = due.addingTimeInterval(-Double(deadlineEventMinutes) * 60)
            var end = due
            if a.dueStarts {
                start = due
                end = due.addingTimeInterval(Double(deadlineStartEventMinutes) * 60)
            }
            ev.start = LocalDateTime(localString(start, zone))
            ev.end = LocalDateTime(localString(end, zone))
            ev.timeZone = TimeZoneID(zone.identifier)
        }
        ev.notes = deadlineNotes(c, a, calendar: calendar)
        return ev
    }

    /// The calendar a deadline's event goes to: the first of `writable`
    /// (the writable calendars of the enabled accounts, each account's
    /// default first) that belongs to the case's account, else nil (the
    /// window's own choice: the first writable).
    public static func deadlineCalendar(_ writable: [CalendarRecord], account: AccountID) -> CalendarID? {
        writable.first { $0.accountId == account }?.id
    }

    /// The event's notes: the heading, the quote, and the message's person
    /// and date (the case's person when the conversation is not loaded).
    static func deadlineNotes(_ c: Case, _ a: Annotation, calendar: Calendar) -> String {
        var lines = [Text.deadlineNotesHeading]
        let quote = cleanLine(a.dueQuote, max: Cap.quote)
        if !quote.isEmpty {
            lines.append(Text.quoted(quote))
        }
        var person = cleanLine(c.person, max: Cap.person)
        var when = ""
        if let id = a.dueMessage, let m = c.messages?.first(where: { $0.id == id }) {
            person = cleanLine(m.from, max: Cap.person)
            when = formatDateTime(m.date, locale: calendar.locale ?? .current, calendar: calendar)
        }
        let line = person.isEmpty ? when : when.isEmpty ? person : Text.personAndTime(person, when)
        if !line.isEmpty {
            lines.append(line)
        }
        return lines.joined(separator: "\n")
    }

    private static func dayString(_ t: Date, _ cal: Calendar) -> String {
        let p = cal.dateComponents([.year, .month, .day], from: t)
        return String(format: "%04d-%02d-%02d", p.year ?? 0, p.month ?? 0, p.day ?? 0)
    }

    private static func localString(_ t: Date, _ zone: TimeZone) -> String {
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = zone
        let p = cal.dateComponents([.year, .month, .day, .hour, .minute, .second], from: t)
        return String(
            format: "%04d-%02d-%02dT%02d:%02d:%02d", p.year ?? 0, p.month ?? 0, p.day ?? 0, p.hour ?? 0, p.minute ?? 0,
            p.second ?? 0)
    }
}

extension Board.Text {
    /// The link at a case's deadline and the deadline row's button.
    public static var addToCalendar: String { L10n.T("Add to Calendar…") }

    /// The case's context menu item.
    public static var addDeadlineToCalendar: String { L10n.T("Add Deadline to Calendar…") }

    /// Marks a deadline the user made an event of.
    public static var inCalendar: String { L10n.T("In Calendar") }

    /// The first line of the notes of an event made of a deadline.
    public static var deadlineNotesHeading: String { L10n.T("Deadline from the Malachi Mail board:") }

    /// The deadline's link to its event (Calendar's msgid).
    public static var showInCalendar: String { L10n.T("Show in Calendar") }
}
