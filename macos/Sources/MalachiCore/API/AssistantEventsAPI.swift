// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Events an assistant proposed (docs/api.md §4.18, §5
// notify.eventProposalChanged; backend/pkg/api/assistant_events.go; the
// design is docs/plans/assistant-event-proposals.md). The panel's model
// offers events through the bridge (propose_event); the daemon checks and
// keeps the proposal in memory, the panel shows it as a card from this
// data, and the events are created only when the user adds them. A
// proposal has no attendees, video call or attachments.

import Foundation

/// api.EventProposalItemState: where an item of a proposal stands.
public struct EventProposalItemState: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// Waits for the user.
    public static let pending: EventProposalItemState = "pending"
    /// Accepted; event.create is running.
    public static let creating: EventProposalItemState = "creating"
    /// The event exists (`eventId`).
    public static let created: EventProposalItemState = "created"
    /// The user made it in the event editor instead.
    public static let edited: EventProposalItemState = "edited"
    /// The create failed (`error`); it may be accepted again.
    public static let failed: EventProposalItemState = "failed"
    /// The user dismissed it.
    public static let dismissed: EventProposalItemState = "dismissed"

    /// The user can still act on the item.
    public var isOpen: Bool { self == .pending || self == .failed }
}

/// api.EventProposalAction: what assistant.eventProposalResolve does.
public struct EventProposalAction: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    public static let accept: EventProposalAction = "accept"
    public static let dismiss: EventProposalAction = "dismiss"
    public static let edited: EventProposalAction = "edited"
}

/// api.EventProposalOccurrence: one instance of an item, timed (`start`,
/// `end`, UTC) or all-day (`startDate`, `endDate` exclusive).
public struct EventProposalOccurrence: Codable, Sendable, Equatable {
    public var start: Date?
    public var end: Date?
    public var startDate: CalendarDay?
    public var endDate: CalendarDay?

    public init(start: Date? = nil, end: Date? = nil, startDate: CalendarDay? = nil, endDate: CalendarDay? = nil) {
        self.start = start
        self.end = end
        self.startDate = startDate
        self.endDate = endDate
    }
}

/// api.EventProposalError: why an item failed, event.create's code and
/// technical English message.
public struct EventProposalError: Codable, Sendable, Equatable {
    public var code: ErrorCode
    public var message: String

    public init(code: ErrorCode, message: String = "") {
        self.code = code
        self.message = message
    }
}

/// api.EventProposalItem: one event of a proposal; `event` as event.create
/// would take it, its texts cleaned.
public struct EventProposalItem: Codable, Sendable, Equatable {
    public var event: EventInput
    @NullAsEmpty public var occurrences: [EventProposalOccurrence]
    public var state: EventProposalItemState
    public var eventId: EventID?
    public var excludedFailed: [CalendarDay]?
    public var error: EventProposalError?

    public init(event: EventInput, occurrences: [EventProposalOccurrence] = [], state: EventProposalItemState = .pending,
                eventId: EventID? = nil, excludedFailed: [CalendarDay]? = nil, error: EventProposalError? = nil) {
        self.event = event
        self.occurrences = occurrences
        self.state = state
        self.eventId = eventId
        self.excludedFailed = excludedFailed
        self.error = error
    }
}

/// api.EventProposal: 1 to 10 events for one calendar.
public struct EventProposal: Codable, Sendable, Equatable {
    public var id: String
    public var createdAt: Date?
    public var expiresAt: Date?
    public var calendarId: CalendarID
    public var note: String?
    @NullAsEmpty public var items: [EventProposalItem]

    public init(id: String, createdAt: Date? = nil, expiresAt: Date? = nil, calendarId: CalendarID, note: String? = nil,
                items: [EventProposalItem] = []) {
        self.id = id
        self.createdAt = createdAt
        self.expiresAt = expiresAt
        self.calendarId = calendarId
        self.note = note
        self.items = items
    }
}

/// api.AssistantEventProposalGetParams.
public struct AssistantEventProposalGetParams: Codable, Sendable, Equatable {
    public var id: String

    public init(id: String) {
        self.id = id
    }
}

/// The result of get, propose and resolve: the proposal.
public struct AssistantEventProposalResult: Codable, Sendable, Equatable {
    public var proposal: EventProposal

    public init(proposal: EventProposal) {
        self.proposal = proposal
    }
}

/// api.AssistantEventProposeParams: the bridge's; clients do not call it.
public struct AssistantEventProposeParams: Codable, Sendable, Equatable {
    public var calendarId: CalendarID?
    public var note: String?
    public var items: [EventInput]

    public init(calendarId: CalendarID? = nil, note: String? = nil, items: [EventInput]) {
        self.calendarId = calendarId
        self.note = note
        self.items = items
    }
}

/// api.AssistantEventProposalResolveParams: `items` are indexes (nil =
/// every item the action applies to); `calendarId`, with accept, is the
/// calendar the user chose on the card.
public struct AssistantEventProposalResolveParams: Codable, Sendable, Equatable {
    public var id: String
    public var action: EventProposalAction
    public var items: [Int]?
    public var calendarId: CalendarID?

    public init(id: String, action: EventProposalAction, items: [Int]? = nil, calendarId: CalendarID? = nil) {
        self.id = id
        self.action = action
        self.items = items
        self.calendarId = calendarId
    }
}

/// api.EventProposalChangedNotification.
public struct EventProposalChangedNotification: Codable, Sendable, Equatable {
    public var id: String

    public init(id: String) {
        self.id = id
    }
}

extension API {
    public enum AssistantEventPropose: RPCMethod {
        public typealias Params = AssistantEventProposeParams
        public typealias Result = AssistantEventProposalResult
        public static let name = "assistant.eventPropose"
    }

    public enum AssistantEventProposalGet: RPCMethod {
        public typealias Params = AssistantEventProposalGetParams
        public typealias Result = AssistantEventProposalResult
        public static let name = "assistant.eventProposalGet"
    }

    /// Accepting creates every event server-first (45 s each, at most
    /// `maxEventProposalItems`).
    public enum AssistantEventProposalResolve: RPCMethod {
        public typealias Params = AssistantEventProposalResolveParams
        public typealias Result = AssistantEventProposalResult
        public static let name = "assistant.eventProposalResolve"
        public static let timeout: Duration = .seconds(15 + 45 * API.Limits.maxEventProposalItems)
    }
}

extension API.Limits {
    /// pkg/api/calendar.go and assistant_events.go.
    public static let maxExcludedDates = 100
    public static let maxEventProposalItems = 10
    public static let maxEventProposalNote = 300
    public static let maxEventProposalOccurrences = 200
}

extension EventProposalChangedNotification {
    /// notify.eventProposalChanged, nil for any other notification.
    public static func decode(_ raw: RPCNotification) throws -> EventProposalChangedNotification? {
        guard raw.method == API.Notify.eventProposalChanged else { return nil }
        let e = try JSONCoding.decoder().decode(OptionalParamsEnvelope<EventProposalChangedNotification>.self, from: raw.line)
        return e.params ?? EventProposalChangedNotification(id: "")
    }
}
