// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package calendar

import (
	"fmt"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
)

// The card of events the assistant proposed (docs/api.md §4.18,
// docs/plans/assistant-event-proposals.md §5): what the assistant panel
// shows for a propose_event result, from the daemon's proposal
// (assistant.eventProposalGet), never from the model's words. The card
// lists every event with its time, rule, left-out days and place, offers
// the dates under a disclosure, and says per event whether it was added.

// ProposalDatesShown is how many dates the disclosure lists before
// "… and %d more".
const ProposalDatesShown = 50

// ProposalCard is the whole card.
type ProposalCard struct {
	// Title heads the card.
	Title string
	// Note is the assistant's sentence of what this is ("" none).
	Note string
	// CalendarLabel heads the calendar popup ("Calendar:").
	CalendarLabel string
	Items         []ProposalItemView
	// Add is the primary button's title ("Add to Calendar", "Add 2
	// Events"); CanAdd whether it is enabled: an open item and nothing
	// being added.
	Add    string
	CanAdd bool
	// Dismiss is the other button; CanDismiss as CanAdd.
	Dismiss    string
	CanDismiss bool
	// Busy: events are being added; the card shows a spinner.
	Busy bool
	// Status is the line of a card with nothing open ("Added to your
	// calendar.", "Dismissed."), "" while something is open.
	Status string
	// ShowInCalendar is the button of a card with an added event ("" none).
	ShowInCalendar string
}

// ProposalItemView is one event of the card.
type ProposalItemView struct {
	// Index is the item's index in the proposal (for Edit… and Show in
	// Calendar).
	Index int
	Title string
	// When is the first date and time ("Tuesday 5 January 2027 · 16:00–17:35
	// · 1 h 35 min").
	When string
	// Repeat is the rule ("Every week on Tuesday, until 30 March 2027"),
	// "" for a single event.
	Repeat string
	// Except lists the left-out days ("Except 16 February 2027"), "" none.
	Except   string
	Location string
	// Alerts are the alerts ("1 day before"), "" for the default alert.
	Alerts string
	// Dates is the disclosure's title ("12 dates"), "" for a single date;
	// DateList its rows, at most ProposalDatesShown, and More "… and 3
	// more" ("" when all show).
	Dates    string
	DateList []string
	More     string
	// State is the item's line after the user acted ("Added", "Edited in
	// the editor", "Dismissed", "Adding…", "Not added: …"), "" while
	// pending.
	State string
	// Failed: State is an error.
	Failed bool
	// Warning: the event was added, but some left-out days are still in
	// it ("" none).
	Warning string
	// CanEdit: Edit… is offered (the item is open and nothing is being
	// added).
	CanEdit bool
	// EventID is the added event (Show in Calendar).
	EventID api.EventID
}

// ProposalEdit is the item's Edit… button.
func ProposalEdit(tr Translator) string {
	// TRANSLATORS: A button on an event the assistant proposed: open it in the New Event window to change it before adding it.
	return tr.T("Edit…")
}

// ProposalExpired is the card of a proposal the daemon no longer has.
func ProposalExpired(tr Translator) string {
	// TRANSLATORS: The card of events the assistant proposed, when the proposal is gone (it expired after a day, or the app restarted).
	return tr.T("This proposal is no longer available. Ask the assistant again.")
}

// ExcludedDatesLabel heads the left-out days of a series in the event
// editor.
func ExcludedDatesLabel(tr Translator) string {
	// TRANSLATORS: A row of the New Event window: days a repeating event leaves out (for example a holiday week).
	return tr.T("Except")
}

// ExceptText is the left-out days of a series: "Except 16 February 2027
// and 23 February 2027".
func ExceptText(dates []api.Date, env Env) string {
	days := datesText(dates, env)
	if days == "" {
		return ""
	}
	// TRANSLATORS: The days a repeating event leaves out, %s a list of dates: "Except 16 February 2027".
	return fmt.Sprintf(env.Tr.T("Except %s"), days)
}

// datesText is a list of dates, "16 February 2027 and 23 February 2027";
// unreadable ones are left out.
func datesText(dates []api.Date, env Env) string {
	var days []string
	for _, d := range dates {
		if t, ok := ParseDate(d, env.loc()); ok {
			days = append(days, DayMonthYearText(t, env))
		}
	}
	return ListText(days, env.Tr)
}

// ProposalCardOf is the card of p in env's zone.
func ProposalCardOf(p api.EventProposal, env Env) ProposalCard {
	tr := env.Tr
	c := ProposalCard{
		// TRANSLATORS: The title of a card in the assistant panel: events the assistant proposes; the user adds them with the button below.
		Title: tr.T("The assistant suggests adding to your calendar:"),
		Note:  board.CleanLine(p.Note, api.MaxEventProposalNote*4),
		// TRANSLATORS: The label of the calendar popup on the card of events the assistant proposed.
		CalendarLabel: tr.T("Calendar:"),
		// TRANSLATORS: A button on the card of events the assistant proposed: do not add them.
		Dismiss: tr.T("Dismiss"),
	}
	open, busy, added, edited := 0, false, 0, 0
	for i, it := range p.Items {
		v := proposalItem(i, it, env)
		switch it.State {
		case api.ProposalItemPending, api.ProposalItemFailed:
			open++
		case api.ProposalItemCreating:
			busy = true
		case api.ProposalItemCreated:
			added++
		case api.ProposalItemEdited:
			edited++
		}
		c.Items = append(c.Items, v)
	}
	for i := range c.Items {
		c.Items[i].CanEdit = c.Items[i].CanEdit && !busy
	}
	c.Busy = busy
	c.CanAdd, c.CanDismiss = open > 0 && !busy, open > 0 && !busy
	if open == 1 || open == 0 {
		// TRANSLATORS: The button of the card of events the assistant proposed, when one event is left to add.
		c.Add = tr.T("Add to Calendar")
	} else {
		// TRANSLATORS: The button of the card of events the assistant proposed: %d events are left to add.
		c.Add = fmt.Sprintf(tr.N("Add %d Event", "Add %d Events", open), open)
	}
	if open == 0 && !busy {
		switch {
		case added > 0:
			// TRANSLATORS: The card of events the assistant proposed, when the user added them.
			c.Status = tr.T("Added to your calendar.")
		case edited > 0:
			// TRANSLATORS: The card of events the assistant proposed, when the user created them in the New Event window instead.
			c.Status = tr.T("Created in the event editor.")
		default:
			// TRANSLATORS: The card of events the assistant proposed, when the user dismissed them.
			c.Status = tr.T("Dismissed.")
		}
	}
	if added > 0 {
		c.ShowInCalendar = ShowInCalendar(tr)
	}
	return c
}

func proposalItem(i int, it api.EventProposalItem, env Env) ProposalItemView {
	tr := env.Tr
	e := it.Event
	v := ProposalItemView{Index: i, Title: cleanTitle(e.Title, tr), Location: cleanLine(e.Location), EventID: it.EventID}
	var starts []time.Time
	for _, o := range it.Occurrences {
		occ := api.Occurrence{AllDay: e.AllDay, Start: o.Start, End: o.End, StartDate: o.StartDate, EndDate: o.EndDate}
		s, _, ok := Span(occ, env.loc())
		if !ok {
			continue
		}
		if len(starts) == 0 {
			v.When = TimeLine(occ, env)
		}
		starts = append(starts, s)
	}
	if e.Recurrence != nil && len(starts) > 0 {
		v.Repeat = RecurrenceText(e.Recurrence, starts[0], env)
	}
	v.Except = ExceptText(e.ExcludedDates, env)
	if len(e.Alerts) > 0 {
		var titles []string
		for _, m := range e.Alerts {
			titles = append(titles, AlertTitleFor(m, e.AllDay, tr))
		}
		v.Alerts = ListText(titles, tr)
	} else if e.Alerts != nil {
		v.Alerts = AlertTitle(-1, tr)
	}
	if n := len(starts); n > 1 {
		// TRANSLATORS: The disclosure of the dates of a repeating event the assistant proposed: how many there are.
		v.Dates = fmt.Sprintf(tr.N("%d date", "%d dates", n), n)
		for _, s := range starts[:min(n, ProposalDatesShown)] {
			v.DateList = append(v.DateList, LongDateText(s, env))
		}
		if n > ProposalDatesShown {
			v.More = board.AndMore(n-ProposalDatesShown, tr)
		}
	}
	switch it.State {
	case api.ProposalItemPending:
		v.CanEdit = true
	case api.ProposalItemCreating:
		// TRANSLATORS: An event the assistant proposed, while it is being added to the calendar.
		v.State = tr.T("Adding…")
	case api.ProposalItemCreated:
		// TRANSLATORS: An event the assistant proposed, after it was added to the calendar.
		v.State = tr.T("Added")
		if days := datesText(it.ExcludedFailed, env); days != "" {
			// TRANSLATORS: An added repeating event whose left-out days the calendar server kept; %s is a list of dates, "16 February 2027 and 23 February 2027".
			v.Warning = fmt.Sprintf(tr.T("These left-out days stayed in the calendar; remove them there: %s"), days)
		}
	case api.ProposalItemEdited:
		// TRANSLATORS: An event the assistant proposed, after the user created it in the New Event window.
		v.State = tr.T("Created in the event editor")
	case api.ProposalItemDismissed:
		// TRANSLATORS: An event the assistant proposed, after the user dismissed it.
		v.State = tr.T("Dismissed")
	case api.ProposalItemFailed:
		v.CanEdit, v.Failed = true, true
		// TRANSLATORS: An event the assistant proposed that could not be added; %s is why (offline, the calendar is read-only, …).
		v.State = fmt.Sprintf(tr.T("Not added: %s"), proposalError(it.Error, tr))
	}
	return v
}

// proposalError is why an item was not added, in the user's words.
func proposalError(e *api.EventProposalError, tr Translator) string {
	if e != nil {
		if s, ok := ErrorText(e.Code, tr); ok {
			return s
		}
	}
	// TRANSLATORS: Why an event the assistant proposed was not added, when there is no more specific reason.
	return tr.T("The calendar server refused it.")
}
