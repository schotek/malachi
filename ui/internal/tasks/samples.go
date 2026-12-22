// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The invented sample data of MALACHI_TASKS_SAMPLES, for layout checks
// without a daemon, after the wireframes W1–W4: the calendar samples'
// Work account (Microsoft 365) with its Tasks list and its read-only
// flagged e-mails, the Nextcloud account (CalDAV) with a Household list,
// and the local list; tasks overdue, today, this week, later, without a
// date and done today, one from a message, one from a board case and a
// repeating one. Every name and address is invented. The values are API
// types, so that ports copy them as they are. Filter answers task.list
// over them the way the daemon does, for the in-memory source.

// Sample list ids.
const (
	SampleTasksList     api.TaskListID = "tl_sample_tasks"
	SampleFlaggedList   api.TaskListID = "tl_sample_flagged"
	SampleHouseholdList api.TaskListID = "tl_sample_household"
)

// Samples is the sample data of one moment.
type Samples struct {
	Lists    []api.TaskList
	Accounts []api.TaskAccount
	Tasks    []api.Task
	// MailAccounts are the calendar samples' accounts (names, addresses,
	// capabilities for Preferences).
	MailAccounts []api.Account
}

// SampleData builds the samples of now's week in z.
func SampleData(now time.Time, z *time.Location) Samples {
	today := calendar.StartOfDay(now, z)
	day := func(n int) api.Date { return calendar.DateOf(calendar.AddDays(today, n), z) }
	at := func(n, h, m int) *time.Time {
		d := calendar.AddDays(today, n)
		t := time.Date(d.Year(), d.Month(), d.Day(), h, m, 0, 0, z).UTC()
		return &t
	}
	synced := now.Add(-2 * time.Minute).UTC()
	created := now.Add(-72 * time.Hour).UTC()
	// The week's days after today, so that This Week has a task on any day
	// but Sunday; Sunday's falls into Later.
	inWeek := 1
	if today.Weekday() == time.Saturday || today.Weekday() == time.Sunday {
		inWeek = 0
	}
	cal := calendar.SampleData(now, z)
	s := Samples{MailAccounts: cal.Accounts}
	s.Lists = []api.TaskList{
		{ID: SampleTasksList, AccountID: calendar.SampleWork, Kind: api.TaskListKindGraph, Name: "Tasks", Color: "#1f6feb",
			WellKnown: api.TaskListWellKnownDefault, Visible: true, IsDefault: true, LastSyncAt: &synced},
		{ID: SampleFlaggedList, AccountID: calendar.SampleWork, Kind: api.TaskListKindGraph, Name: "Flagged E-mails",
			Color: "#d4a72c", ReadOnly: true, WellKnown: api.TaskListWellKnownFlaggedEmails, LastSyncAt: &synced},
		{ID: SampleHouseholdList, AccountID: calendar.SampleNextcloud, Kind: api.TaskListKindCalDAV, Name: "Household",
			Color: "#1a7f37", Visible: true, LastSyncAt: &synced},
		{ID: api.TaskListLocal, Kind: api.TaskListKindLocal, Visible: true},
	}
	s.Accounts = []api.TaskAccount{
		{AccountID: calendar.SampleWork, Kind: api.TaskListKindGraph, Sync: true, Status: api.TaskSyncIdle, LastSync: &synced},
		{AccountID: calendar.SampleNextcloud, Kind: api.TaskListKindCalDAV, Sync: true, Status: api.TaskSyncIdle, LastSync: &synced},
	}
	jana := &api.Address{Name: "Jana Nováková", Address: "jana@example.org"}
	task := func(id api.TaskID, list api.TaskListID, title string) api.Task {
		l, _ := ListOf(s.Lists, list)
		return api.Task{ID: id, ListID: list, AccountID: l.AccountID, Title: title, Status: api.TaskOpen,
			Importance: api.TaskImportanceNormal, Version: "1", Created: &created, Modified: &created}
	}
	overdue := task("tk_sample_offer", SampleTasksList, "Send the offer for the licence extension")
	overdue.Due = &api.TaskDue{Date: day(-4)}
	overdue.RemindAt = at(-4, 9, 0)
	overdue.Importance = api.TaskImportanceHigh
	overdue.HasNotes = true
	overdue.Notes = "Price list: https://example.com/pricing\nTwo more seats from January."
	overdue.Links = []string{"https://example.com/pricing"}
	overdue.Link = &api.TaskLink{AccountID: calendar.SampleWork, RFCMessageID: "offer.1@example.org",
		MessageID: "msg_sample_offer", Subject: "Re: Licence extension", From: jana}

	call := task("tk_sample_call", SampleTasksList, "Call the supplier")
	call.Due = &api.TaskDue{Date: day(0)}
	invoice := task("tk_sample_invoice", api.TaskListLocal, "Check the invoice")
	invoice.Due = &api.TaskDue{Date: day(0), Time: "14:00"}
	invoice.Link = &api.TaskLink{AccountID: calendar.SampleWork, CaseID: "c_sample_invoice",
		CaseState: api.BoardYou, Subject: "Invoice 2026-118"}
	plants := task("tk_sample_plants", SampleHouseholdList, "Water the plants")
	plants.Due = &api.TaskDue{Date: day(0)}
	plants.Recurrence = &api.Recurrence{Frequency: api.FrequencyWeekly, Interval: 1}
	plants.ReadOnly, plants.ReadOnlyReason = true, api.TaskReadOnlyRecurring

	report := task("tk_sample_report", SampleTasksList, "Prepare the quarterly report")
	report.Due = &api.TaskDue{Date: day(inWeek)}
	later := task("tk_sample_renew", SampleHouseholdList, "Renew the parking permit")
	later.Due = &api.TaskDue{Date: day(27)}
	nodate := task("tk_sample_books", api.TaskListLocal, "Read the new style guide")
	ideas := task("tk_sample_ideas", SampleTasksList, "Collect ideas for the team day")
	ideas.Importance = api.TaskImportanceLow
	ideas.SubtaskCount = 3

	done := task("tk_sample_done", SampleTasksList, "Book the meeting room")
	done.Status = api.TaskDone
	done.Due = &api.TaskDue{Date: day(0)}
	doneAt := now.Add(-time.Hour).UTC()
	done.CompletedAt = &doneAt
	doneOld := task("tk_sample_done_old", SampleHouseholdList, "Pay the electricity bill")
	doneOld.Status = api.TaskDone
	oldAt := now.Add(-3 * 24 * time.Hour).UTC()
	doneOld.CompletedAt = &oldAt

	flagged := task("tk_sample_flagged", SampleFlaggedList, "Re: Conference programme")
	flagged.ReadOnly, flagged.ReadOnlyReason = true, api.TaskReadOnlyFlaggedEmails

	s.Tasks = []api.Task{overdue, call, invoice, plants, report, later, nodate, ideas, done, doneOld, flagged}
	for i := range s.Lists {
		for _, t := range s.Tasks {
			if t.ListID == s.Lists[i].ID && !IsClosed(t) {
				s.Lists[i].OpenCount++
			}
		}
	}
	return s
}

// InGroup reports whether t is in group g at now (the daemon's rule):
// today = open and due today or earlier, overdue = before today,
// upcoming = after today, noDate = without a due date, open = every open,
// done = done or cancelled.
func InGroup(t api.Task, g api.TaskGroup, now time.Time, env Env) bool {
	if g == api.TaskGroupDone {
		return IsClosed(t)
	}
	if IsClosed(t) {
		return false
	}
	d, ok := ResolveDue(t.Due, loc(env))
	today := Today(now, env)
	switch g {
	case api.TaskGroupToday:
		return ok && !d.Day.After(today)
	case api.TaskGroupOverdue:
		return ok && d.Day.Before(today)
	case api.TaskGroupUpcoming:
		return ok && d.Day.After(today)
	case api.TaskGroupNoDate:
		return !ok
	}
	return true
}

// CountsOf are the smart groups' counts over the visible lists.
func CountsOf(tasks []api.Task, lists []api.TaskList, now time.Time, env Env) api.TaskGroupCounts {
	var c api.TaskGroupCounts
	for _, t := range tasks {
		if l, ok := ListOf(lists, t.ListID); !ok || !l.Visible {
			continue
		}
		if InGroup(t, api.TaskGroupToday, now, env) {
			c.Today++
		}
		if InGroup(t, api.TaskGroupOverdue, now, env) {
			c.Overdue++
		}
		if InGroup(t, api.TaskGroupUpcoming, now, env) {
			c.Upcoming++
		}
		if InGroup(t, api.TaskGroupNoDate, now, env) {
			c.NoDate++
		}
	}
	return c
}

// Filter answers task.list p over tasks: the group or the days
// [From, To), the lists (the visible ones unless named or IncludeHidden),
// without notes and links like the daemon's lists, in the daemon's order
// (open by due date, done most recent first).
func Filter(tasks []api.Task, lists []api.TaskList, p api.TaskListParams, now time.Time, env Env) []api.Task {
	z := loc(env)
	var out []api.Task
	for _, t := range tasks {
		l, ok := ListOf(lists, t.ListID)
		switch {
		case !ok:
			continue
		case len(p.ListIDs) > 0 && !slices.Contains(p.ListIDs, t.ListID):
			continue
		case len(p.ListIDs) == 0 && !p.IncludeHidden && !l.Visible:
			continue
		}
		if p.From != "" || p.To != "" {
			d, ok := ResolveDue(t.Due, z)
			if !ok {
				continue
			}
			k := calendar.DateOf(d.Day, z)
			if p.From != "" && k < p.From || p.To != "" && k >= p.To {
				continue
			}
		} else if p.Group != "" && !InGroup(t, p.Group, now, env) {
			continue
		}
		t.Notes, t.Links = "", nil
		out = append(out, t)
	}
	slices.SortStableFunc(out, func(a, b api.Task) int {
		if IsClosed(a) != IsClosed(b) {
			if IsClosed(a) {
				return 1
			}
			return -1
		}
		if IsClosed(a) {
			return compareClosed(a, b)
		}
		return CompareOpen(a, b, z)
	})
	return out
}

// SampleAccountName is a sample account's name ("Work"), "" unknown.
func (s Samples) SampleAccountName(id api.AccountID) string {
	for _, a := range s.MailAccounts {
		if a.ID == id {
			return a.Config.Name
		}
	}
	return ""
}

// SampleID is the id of the n-th task the in-memory source creates.
func SampleID(n int) api.TaskID { return api.TaskID(fmt.Sprintf("tk_new_%d", n)) }
