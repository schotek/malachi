// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package api

import "time"

// Events an assistant proposed (docs/api.md §4.18; the design is
// docs/plans/assistant-event-proposals.md). The assistant panel's model
// offers events through the bridge (propose_event); the daemon checks and
// keeps the proposal in memory, the panel shows it as a card from the
// daemon's data, and an event is created only when the user accepts it.
// A proposal carries no attendees, video call or attachments, so
// accepting one never sends mail.

// ---------------------------------------------------------------------------
// Limits. Exceeding one is invalidArgument.
// ---------------------------------------------------------------------------

const (
	MaxEventProposalItems       = 10  // EventProposal.Items
	MaxEventProposals           = 20  // kept proposals; the oldest goes
	MaxEventProposalNote        = 300 // EventProposal.Note, characters after cleaning
	MaxEventProposalOccurrences = 200 // instances of one item (a series must end)
)

// EventProposalLifetime is how long a proposal is kept.
const EventProposalLifetime = 24 * time.Hour

// EventProposalItemState is where an item of a proposal stands.
type EventProposalItemState string

const (
	ProposalItemPending   EventProposalItemState = "pending"   // waits for the user
	ProposalItemCreating  EventProposalItemState = "creating"  // accepted, event.create running
	ProposalItemCreated   EventProposalItemState = "created"   // the event exists (EventID)
	ProposalItemEdited    EventProposalItemState = "edited"    // the user made it in the editor instead
	ProposalItemFailed    EventProposalItemState = "failed"    // the create failed (Error); may be accepted again
	ProposalItemDismissed EventProposalItemState = "dismissed" // the user dismissed it
)

// EventProposalAction is what assistant.eventProposalResolve does.
type EventProposalAction string

const (
	ProposalAccept  EventProposalAction = "accept"
	ProposalDismiss EventProposalAction = "dismiss"
	ProposalEdited  EventProposalAction = "edited"
)

// EventProposalOccurrence is one instance of an item: timed by Start and
// End (UTC), all-day by StartDate and EndDate (exclusive).
type EventProposalOccurrence struct {
	Start     *time.Time `json:"start,omitempty"`
	End       *time.Time `json:"end,omitempty"`
	StartDate Date       `json:"startDate,omitempty"`
	EndDate   Date       `json:"endDate,omitempty"`
}

// EventProposalError is why an item failed: the code and technical
// English message of event.create's error.
type EventProposalError struct {
	Code    ErrorCode `json:"code"`
	Message string    `json:"message"`
}

// EventProposalItem is one event of a proposal. Event is the input as
// event.create would take it, its texts cleaned; Occurrences are its
// instances after the excluded dates, at most MaxEventProposalOccurrences.
type EventProposalItem struct {
	Event          EventInput                `json:"event"`
	Occurrences    []EventProposalOccurrence `json:"occurrences"`
	State          EventProposalItemState    `json:"state"`
	EventID        EventID                   `json:"eventId,omitempty"`        // created
	ExcludedFailed []Date                    `json:"excludedFailed,omitempty"` // created: excluded dates the server kept
	Error          *EventProposalError       `json:"error,omitempty"`          // failed
}

// EventProposal is a proposal of 1 to MaxEventProposalItems events into
// one calendar.
type EventProposal struct {
	ID         string              `json:"id"` // "ep_…"
	CreatedAt  time.Time           `json:"createdAt"`
	ExpiresAt  time.Time           `json:"expiresAt"`
	CalendarID CalendarID          `json:"calendarId"`
	Note       string              `json:"note,omitempty"`
	Items      []EventProposalItem `json:"items"`
}

// AssistantEventProposeParams: CalendarID "" = the default calendar of
// calendar.preferences. Items carry no attendees, video call or
// attachments.
type AssistantEventProposeParams struct {
	CalendarID CalendarID   `json:"calendarId,omitempty"`
	Note       string       `json:"note,omitempty"`
	Items      []EventInput `json:"items"`
}

type AssistantEventProposeResult struct {
	Proposal EventProposal `json:"proposal"`
}

type AssistantEventProposalGetParams struct {
	ID string `json:"id"`
}

type AssistantEventProposalGetResult struct {
	Proposal EventProposal `json:"proposal"`
}

// AssistantEventProposalResolveParams: Items are indexes into
// EventProposal.Items (nil = every item the action applies to);
// CalendarID, with accept, is the calendar the user chose on the card.
type AssistantEventProposalResolveParams struct {
	ID         string              `json:"id"`
	Action     EventProposalAction `json:"action"`
	Items      []int               `json:"items,omitempty"`
	CalendarID CalendarID          `json:"calendarId,omitempty"`
}

type AssistantEventProposalResolveResult struct {
	Proposal EventProposal `json:"proposal"`
}

// EventProposalChangedNotification: the proposal's items changed state;
// clients showing it run assistant.eventProposalGet.
type EventProposalChangedNotification struct {
	ID string `json:"id"`
}

// EventProposalNotifier is the optional extension of Notifier for
// notify.eventProposalChanged, asserted like BoardNotifier.
type EventProposalNotifier interface {
	EventProposalChanged(n EventProposalChangedNotification)
}
