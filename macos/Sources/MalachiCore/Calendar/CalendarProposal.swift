// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// Port of ui/internal/calendar/proposal.go: the card of events the
/// assistant proposed (docs/plans/assistant-event-proposals.md §5), from the
/// daemon's proposal (assistant.eventProposalGet), never from the model's
/// words. It lists every event with its time, rule, left-out days and
/// place, offers the dates under a disclosure and says per event whether
/// it was added.
extension Cal {
    /// proposal.go `ProposalDatesShown`.
    public static let proposalDatesShown = 50

    /// proposal.go `ProposalCard`.
    public struct ProposalCard: Sendable, Equatable {
        public var title = ""
        /// The assistant's sentence of what this is ("" none).
        public var note = ""
        public var calendarLabel = ""
        public var items: [ProposalItemView] = []
        /// "Add to Calendar", "Add 2 Events"; `canAdd`: an open item and
        /// nothing being added.
        public var add = ""
        public var canAdd = false
        public var dismiss = ""
        public var canDismiss = false
        /// Events are being added; the card shows a spinner.
        public var busy = false
        /// The line of a card with nothing open, "" while something is.
        public var status = ""
        /// Show in Calendar of a card with an added event ("" none).
        public var showInCalendar = ""
    }

    /// proposal.go `ProposalItemView`.
    public struct ProposalItemView: Sendable, Equatable {
        public var index = 0
        public var title = ""
        /// The first date and time.
        public var when = ""
        /// The rule, "" for a single event.
        public var repeatText = ""
        /// "Except 16 February 2027", "" none.
        public var except = ""
        public var location = ""
        /// The alerts, "" for the default alert.
        public var alerts = ""
        /// The disclosure's title ("12 dates"), "" for one date; its rows
        /// (at most `proposalDatesShown`) and "and 3 more".
        public var dates = ""
        public var dateList: [String] = []
        public var more = ""
        /// The item's line after the user acted, "" while pending.
        public var state = ""
        public var failed = false
        /// Left-out days the server kept, "" none.
        public var warning = ""
        public var canEdit = false
        public var eventId: EventID?
    }

    /// proposal.go `ProposalEdit`.
    public static var proposalEdit: String {
        // TRANSLATORS: A button on an event the assistant proposed: open it in the New Event window to change it before adding it.
        L10n.T("Edit…")
    }

    /// proposal.go `ProposalExpired`.
    public static var proposalExpired: String {
        L10n.T("This proposal is no longer available. Ask the assistant again.")
    }

    /// proposal.go `ExcludedDatesLabel`: the editor's row of left-out days.
    public static var excludedDatesLabel: String { L10n.T("Except") }

    /// proposal.go `ExceptText`: "Except 16 February 2027 and 23 February
    /// 2027", "" for none.
    public static func exceptText(_ dates: [CalendarDay]?, env: Env) -> String {
        let days = datesText(dates, env: env)
        return days.isEmpty ? "" : L10n.T("Except %s", days)
    }

    /// proposal.go `datesText`: unreadable dates are left out.
    static func datesText(_ dates: [CalendarDay]?, env: Env) -> String {
        listText((dates ?? []).compactMap { d in parseDate(d, env.zone).map { Text.dayMonthYear($0, env) } })
    }

    /// proposal.go `ProposalCardOf`.
    public static func proposalCard(_ p: EventProposal, env: Env) -> ProposalCard {
        var c = ProposalCard()
        c.title = L10n.T("The assistant suggests adding to your calendar:")
        c.note = Board.cleanLine(p.note ?? "", max: API.Limits.maxEventProposalNote * 4)
        c.calendarLabel = L10n.T("Calendar:")
        c.dismiss = L10n.T("Dismiss")
        var open = 0, added = 0, edited = 0
        var busy = false
        for (i, it) in p.items.enumerated() {
            switch it.state {
            case .pending, .failed: open += 1
            case .creating: busy = true
            case .created: added += 1
            case .edited: edited += 1
            default: break
            }
            c.items.append(proposalItem(i, it, env: env))
        }
        for i in c.items.indices {
            c.items[i].canEdit = c.items[i].canEdit && !busy
        }
        c.busy = busy
        c.canAdd = open > 0 && !busy
        c.canDismiss = c.canAdd
        c.add = open <= 1 ? L10n.T("Add to Calendar") : L10n.N("Add %d Event", "Add %d Events", open)
        if open == 0 && !busy {
            if added > 0 {
                c.status = L10n.T("Added to your calendar.")
            } else if edited > 0 {
                c.status = L10n.T("Created in the event editor.")
            } else {
                c.status = L10n.T("Dismissed.")
            }
        }
        if added > 0 {
            c.showInCalendar = Cal.showInCalendar
        }
        return c
    }

    private static func proposalItem(_ i: Int, _ it: EventProposalItem, env: Env) -> ProposalItemView {
        let e = it.event
        var v = ProposalItemView()
        v.index = i
        v.title = cleanTitle(e.title)
        v.location = cleanLine(e.location)
        v.eventId = it.eventId
        var starts: [Date] = []
        for o in it.occurrences {
            let occ = Occurrence(accountId: AccountID(""), title: "", start: o.start, end: o.end, startDate: o.startDate,
                                 endDate: o.endDate, allDay: e.allDay, status: .confirmed, showAs: .busy)
            guard let (s, _) = span(occ, env.zone) else { continue }
            if starts.isEmpty {
                v.when = timeLine(occ, env: env)
            }
            starts.append(s)
        }
        if let r = e.recurrence, let first = starts.first {
            v.repeatText = recurrenceText(r, start: first, env: env)
        }
        v.except = exceptText(e.excludedDates, env: env)
        if let alerts = e.alerts {
            v.alerts = alerts.isEmpty ? alertTitle(-1) : listText(alerts.map { alertTitle($0, allDay: e.allDay) })
        }
        if starts.count > 1 {
            v.dates = L10n.N("%d date", "%d dates", starts.count)
            v.dateList = starts.prefix(proposalDatesShown).map { Text.longDate($0, env) }
            if starts.count > proposalDatesShown {
                v.more = Board.Text.andMore(starts.count - proposalDatesShown)
            }
        }
        switch it.state {
        case .pending:
            v.canEdit = true
        case .creating:
            v.state = L10n.T("Adding…")
        case .created:
            v.state = L10n.T("Added")
            let days = datesText(it.excludedFailed, env: env)
            if !days.isEmpty {
                v.warning = L10n.T("These left-out days stayed in the calendar; remove them there: %s", days)
            }
        case .edited:
            v.state = L10n.T("Created in the event editor")
        case .dismissed:
            v.state = L10n.T("Dismissed")
        case .failed:
            v.canEdit = true
            v.failed = true
            v.state = L10n.T("Not added: %s", proposalError(it.error))
        default:
            break
        }
        return v
    }

    private static func proposalError(_ e: EventProposalError?) -> String {
        if let e, let s = Text.errorText(e.code) {
            return s
        }
        return L10n.T("The calendar server refused it.")
    }
}
