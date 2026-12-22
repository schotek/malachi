// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"cmp"
	"fmt"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The Tasks view's list (W1): what the sidebar chose (a smart group or a
// list), what the view asks task.list for, and the sections of rows it
// shows in their order.

// Scope is what the Tasks view shows: a smart group across the visible
// lists, or one list (List set, Group ignored).
type Scope struct {
	Group api.TaskGroup
	List  api.TaskListID
}

// DefaultScope is the Today group.
func DefaultScope() Scope { return Scope{Group: api.TaskGroupToday} }

// GroupScope is a smart group; ListScope one list.
func GroupScope(g api.TaskGroup) Scope { return Scope{Group: g} }

// ListScope is one list.
func ListScope(id api.TaskListID) Scope { return Scope{List: id} }

// Key is the scope as one string ("group:today", "list:tl_…"): what a
// client stores to come back to it.
func (s Scope) Key() string {
	if s.List != "" {
		return "list:" + string(s.List)
	}
	return "group:" + string(s.Group)
}

// ParseScope reads Key; DefaultScope for anything else.
func ParseScope(key string) Scope {
	if id, ok := strings.CutPrefix(key, "list:"); ok && id != "" {
		return ListScope(api.TaskListID(id))
	}
	if g, ok := strings.CutPrefix(key, "group:"); ok && slices.Contains(SmartGroups, api.TaskGroup(g)) {
		return GroupScope(api.TaskGroup(g))
	}
	return DefaultScope()
}

// SmartGroups are the sidebar's smart groups in their order (W1).
var SmartGroups = []api.TaskGroup{api.TaskGroupOpen, api.TaskGroupToday, api.TaskGroupUpcoming, api.TaskGroupNoDate, api.TaskGroupDone}

// GroupTitle is a smart group's name.
func GroupTitle(g api.TaskGroup, tr Translator) string {
	switch g {
	case api.TaskGroupUpcoming:
		// TRANSLATORS: a smart group of the tasks: due after today.
		return tr.C("tasks", "Upcoming")
	case api.TaskGroupNoDate:
		// TRANSLATORS: a smart group and a section of the tasks: without a
		// due date.
		return tr.C("tasks", "No Date")
	case api.TaskGroupDone:
		// TRANSLATORS: a smart group and a section of the tasks: the
		// finished ones.
		return tr.C("tasks", "Done")
	case api.TaskGroupOverdue:
		return SectionTitle(SectionOverdue, tr)
	case api.TaskGroupOpen:
		// TRANSLATORS: a smart group: every task of the visible lists.
		return tr.C("tasks", "All Tasks")
	}
	// TRANSLATORS: a smart group and a section of the tasks: due today
	// (and the overdue ones in the group).
	return tr.C("tasks", "Today")
}

// Queries are the task.list requests of the scope, without zone and page
// (the source adds them): a list and All Tasks ask their open and their
// done tasks; Today asks today's and the done ones (for Done Today); the
// other groups themselves.
func Queries(s Scope) []api.TaskListParams {
	if s.List != "" {
		ids := []api.TaskListID{s.List}
		return []api.TaskListParams{
			{Group: api.TaskGroupOpen, ListIDs: ids, IncludeHidden: true},
			{Group: api.TaskGroupDone, ListIDs: slices.Clone(ids), IncludeHidden: true},
		}
	}
	if s.Group == api.TaskGroupToday || s.Group == api.TaskGroupOpen || s.Group == "" {
		return []api.TaskListParams{{Group: openOrToday(s.Group)}, {Group: api.TaskGroupDone}}
	}
	return []api.TaskListParams{{Group: s.Group}}
}

// SectionKind is a section of the list.
type SectionKind int

// The sections in their order.
const (
	SectionOverdue SectionKind = iota
	SectionToday
	SectionThisWeek
	SectionLater
	SectionNoDate
	SectionDoneToday
	SectionDone
)

// SectionTitle is a section's heading.
func SectionTitle(k SectionKind, tr Translator) string {
	switch k {
	case SectionOverdue:
		// TRANSLATORS: a section of the tasks: due before today and not done.
		return tr.C("tasks", "Overdue")
	case SectionToday:
		return GroupTitle(api.TaskGroupToday, tr)
	case SectionThisWeek:
		// TRANSLATORS: a section of the tasks: due later this week.
		return tr.C("tasks", "This Week")
	case SectionLater:
		// TRANSLATORS: a section of the tasks: due after this week.
		return tr.C("tasks", "Later")
	case SectionNoDate:
		return GroupTitle(api.TaskGroupNoDate, tr)
	case SectionDoneToday:
		// TRANSLATORS: a section of the tasks: finished today.
		return tr.C("tasks", "Done Today")
	}
	return GroupTitle(api.TaskGroupDone, tr)
}

// ChipKind is what a row's chip says the task comes from.
type ChipKind int

// The chips.
const (
	// ChipMessage: made from a message (TaskLink with a Message-ID).
	ChipMessage ChipKind = iota
	// ChipCase: made from a board case.
	ChipCase
	// ChipRepeats: a repeating task.
	ChipRepeats
)

// Chip is a row's small label.
type Chip struct {
	Kind ChipKind
	Text string
}

// ChipText is a chip's text.
func ChipText(k ChipKind, tr Translator) string {
	switch k {
	case ChipCase:
		// TRANSLATORS: a small label in a task's row: the task was made from
		// a board case.
		return tr.C("task chip", "case")
	case ChipRepeats:
		// TRANSLATORS: a small label in a task's row: the task repeats.
		return tr.C("task chip", "repeats")
	}
	// TRANSLATORS: a small label in a task's row: the task was made from a
	// message.
	return tr.C("task chip", "message")
}

// Row is one task of the list (W1), also the base of the calendar's task
// lines.
type Row struct {
	// Task is the task as the source has it (id, list, version for the
	// writes).
	Task api.Task
	ID   api.TaskID
	// Title is cleaned plain text, UntitledTask when empty.
	Title string
	// Checked: done or cancelled; Cancelled: closed without being done.
	Checked, Cancelled bool
	// CanToggle: the check box works; else ToggleNote says why.
	CanToggle  bool
	ToggleNote string
	Chips      []Chip
	// Due is DueText ("" none); Overdue marks it.
	Due     string
	Overdue bool
	// Important: high importance.
	Important bool
	// Color is the list's colour ("" unknown list); ListName its name.
	Color, ListName string
	HasNotes        bool
	// Subtasks is "3 subtasks" ("" none).
	Subtasks string
}

// Section is a heading with its rows.
type Section struct {
	Kind  SectionKind
	Title string
	Rows  []Row
}

// HideDoneNever is the value of "hide done tasks after" that keeps them.
const HideDoneNever = 0

// HideDoneChoices are the choices of "Hide done tasks after" in days
// (W5); HideDoneNever keeps them.
var HideDoneChoices = []int{1, 7, 30, HideDoneNever}

// DefaultHideDoneDays is the default of that preference.
const DefaultHideDoneDays = 7

// SectionOptions are what the sections are made with.
type SectionOptions struct {
	Now time.Time
	Env Env
	// WeekStart is the first day of the week (This Week ends before the
	// next one).
	WeekStart time.Weekday
	// HideDoneDays hides the tasks done more than that many days ago in
	// a list's Done section (HideDoneNever keeps them); the Done group
	// shows every one.
	HideDoneDays int
	// Lists give the rows their colour and name.
	Lists []api.TaskList
}

// closedAt is when a closed task was closed: CompletedAt, else Modified,
// else the zero time.
func closedAt(t api.Task) time.Time {
	switch {
	case t.CompletedAt != nil:
		return *t.CompletedAt
	case t.Modified != nil:
		return *t.Modified
	}
	return time.Time{}
}

// Sections are the scope's sections, empty ones left out: the open tasks
// by their due day (Overdue, Today, This Week, Later, No Date), then the
// closed ones (Done Today, and in a list Done within HideDoneDays; the
// Done group one Done section with all). A task listed twice (by two
// queries) is shown once.
func Sections(tasks []api.Task, s Scope, o SectionOptions) []Section {
	z := loc(o.Env)
	today := Today(o.Now, o.Env)
	weekEnd := calendar.AddDays(calendar.StartOfWeek(today, o.WeekStart, z), 7)
	buckets := map[SectionKind][]api.Task{}
	seen := map[api.TaskID]bool{}
	for _, t := range tasks {
		if seen[t.ID] {
			continue
		}
		seen[t.ID] = true
		if IsClosed(t) {
			at := closedAt(t)
			switch {
			case s.List == "" && s.Group == api.TaskGroupDone:
				buckets[SectionDone] = append(buckets[SectionDone], t)
			case !at.IsZero() && !at.In(z).Before(today):
				buckets[SectionDoneToday] = append(buckets[SectionDoneToday], t)
			case (s.List != "" || s.Group == api.TaskGroupOpen) && (o.HideDoneDays == HideDoneNever ||
				!at.IsZero() && !at.Before(calendar.AddDays(today, -o.HideDoneDays))):
				buckets[SectionDone] = append(buckets[SectionDone], t)
			}
			continue
		}
		d, ok := ResolveDue(t.Due, z)
		var k SectionKind
		switch {
		case !ok:
			k = SectionNoDate
		case d.Day.Before(today):
			k = SectionOverdue
		case d.Day.Equal(today):
			k = SectionToday
		case d.Day.Before(weekEnd):
			k = SectionThisWeek
		default:
			k = SectionLater
		}
		buckets[k] = append(buckets[k], t)
	}
	var out []Section
	for k := SectionOverdue; k <= SectionDone; k++ {
		ts := buckets[k]
		if len(ts) == 0 {
			continue
		}
		if k >= SectionDoneToday {
			slices.SortStableFunc(ts, compareClosed)
		} else {
			slices.SortStableFunc(ts, func(a, b api.Task) int { return CompareOpen(a, b, z) })
		}
		rows := make([]Row, len(ts))
		for i, t := range ts {
			rows[i] = RowOf(t, o.Lists, o.Now, o.Env)
		}
		out = append(out, Section{Kind: k, Title: SectionTitle(k, o.Env.Tr), Rows: rows})
	}
	return out
}

// importanceRank orders high before normal before low.
func importanceRank(i api.TaskImportance) int {
	switch i {
	case api.TaskImportanceHigh:
		return 0
	case api.TaskImportanceLow:
		return 2
	}
	return 1
}

// CompareOpen is the order of open tasks: by due day (none last), a day
// before a time on the same day, by time, then high importance first,
// then the older first (created), then title and id.
func CompareOpen(a, b api.Task, z *time.Location) int {
	da, oka := ResolveDue(a.Due, z)
	db, okb := ResolveDue(b.Due, z)
	if oka != okb {
		if oka {
			return -1
		}
		return 1
	}
	if oka {
		if c := da.Day.Compare(db.Day); c != 0 {
			return c
		}
		if (da.At == nil) != (db.At == nil) {
			if da.At == nil {
				return -1
			}
			return 1
		}
		if da.At != nil {
			if c := da.At.Compare(*db.At); c != 0 {
				return c
			}
		}
	}
	if c := cmp.Compare(importanceRank(a.Importance), importanceRank(b.Importance)); c != 0 {
		return c
	}
	if c := compareCreated(a, b); c != 0 {
		return c
	}
	return cmp.Or(cmp.Compare(strings.ToLower(a.Title), strings.ToLower(b.Title)), cmp.Compare(a.ID, b.ID))
}

// compareCreated puts the older first, a task without a time last.
func compareCreated(a, b api.Task) int {
	switch {
	case a.Created == nil && b.Created == nil:
		return 0
	case a.Created == nil:
		return 1
	case b.Created == nil:
		return -1
	}
	return a.Created.Compare(*b.Created)
}

// compareClosed puts the most recently closed first.
func compareClosed(a, b api.Task) int {
	return cmp.Or(closedAt(b).Compare(closedAt(a)), cmp.Compare(a.ID, b.ID))
}

// ListOf is the list of id among lists.
func ListOf(lists []api.TaskList, id api.TaskListID) (api.TaskList, bool) {
	for _, l := range lists {
		if l.ID == id {
			return l, true
		}
	}
	return api.TaskList{}, false
}

// RowOf is a task's row.
func RowOf(t api.Task, lists []api.TaskList, now time.Time, env Env) Row {
	tr := env.Tr
	r := Row{Task: t, ID: t.ID, Title: cleanTitle(t.Title, tr), Checked: IsClosed(t),
		Cancelled: t.Status == api.TaskCancelled, Due: DueText(t.Due, now, env), Overdue: IsOverdue(t, now, env),
		Important: t.Importance == api.TaskImportanceHigh, HasNotes: t.HasNotes || t.Notes != ""}
	r.CanToggle = CanToggle(t)
	if !r.CanToggle {
		r.ToggleNote = ReadOnlyText(readOnlyReason(t), tr)
	}
	if l, ok := ListOf(lists, t.ListID); ok {
		r.Color, r.ListName = l.Color, ListName(l, tr)
	}
	if t.Link != nil && t.Link.RFCMessageID != "" {
		r.Chips = append(r.Chips, Chip{ChipMessage, ChipText(ChipMessage, tr)})
	}
	if t.Link != nil && t.Link.CaseID != "" {
		r.Chips = append(r.Chips, Chip{ChipCase, ChipText(ChipCase, tr)})
	}
	if t.Recurrence != nil {
		r.Chips = append(r.Chips, Chip{ChipRepeats, ChipText(ChipRepeats, tr)})
	}
	if t.SubtaskCount > 0 {
		r.Subtasks = SubtaskText(t.SubtaskCount, tr)
	}
	return r
}

// SubtaskText counts a task's subtasks (kept, not shown one by one).
func SubtaskText(n int, tr Translator) string {
	return fmt.Sprintf(tr.N("%d subtask", "%d subtasks", n), n)
}

// readOnlyReason is t's reason, cancelled for a cancelled task without
// one.
func readOnlyReason(t api.Task) api.TaskReadOnlyReason {
	if t.ReadOnlyReason == "" && t.Status == api.TaskCancelled {
		return api.TaskReadOnlyCancelled
	}
	return t.ReadOnlyReason
}

// CanToggle reports a check box that works: the task is not read only
// (a repeating task is, in this version) and not cancelled.
func CanToggle(t api.Task) bool { return !t.ReadOnly && t.Status != api.TaskCancelled }

// CanEdit reports Edit: the task is not read only.
func CanEdit(t api.Task) bool { return !t.ReadOnly && t.Status != api.TaskCancelled }

// CanDelete reports Delete: the task is not read only. A repeating task
// is refused by the daemon (recurrenceUnsupported) as well.
func CanDelete(t api.Task) bool { return !t.ReadOnly }

// RowOrder is the rows' ids in the order shown (what the arrows walk).
func RowOrder(sections []Section) []api.TaskID {
	var out []api.TaskID
	for _, s := range sections {
		for _, r := range s.Rows {
			out = append(out, r.ID)
		}
	}
	return out
}

// FindRow is the row of id in sections.
func FindRow(sections []Section, id api.TaskID) (Row, bool) {
	for _, s := range sections {
		for _, r := range s.Rows {
			if r.ID == id {
				return r, true
			}
		}
	}
	return Row{}, false
}

// Reconcile is the selection after the rows changed: sel when it is still
// there, else the first row after it in the old order that is still
// there, else the nearest before it; "" when none is.
func Reconcile(prev, now []api.TaskID, sel api.TaskID) api.TaskID {
	if sel == "" {
		return ""
	}
	if slices.Contains(now, sel) {
		return sel
	}
	i := slices.Index(prev, sel)
	if i < 0 {
		return ""
	}
	for _, id := range prev[i+1:] {
		if slices.Contains(now, id) {
			return id
		}
	}
	for j := i - 1; j >= 0; j-- {
		if slices.Contains(now, prev[j]) {
			return prev[j]
		}
	}
	return ""
}

// MoveSelection is the id delta (±1) rows from current, clamped to the
// ends; without a current (or one not in order) the first for a step
// forward and the last for a step back; "" for no rows.
func MoveSelection(order []api.TaskID, current api.TaskID, delta int) api.TaskID {
	if len(order) == 0 {
		return ""
	}
	i := slices.Index(order, current)
	if i < 0 {
		if delta < 0 {
			return order[len(order)-1]
		}
		return order[0]
	}
	return order[min(max(i+delta, 0), len(order)-1)]
}

// openOrToday is All Tasks' group for its open tasks, Today's for the rest
// (the default scope).
func openOrToday(g api.TaskGroup) api.TaskGroup {
	if g == api.TaskGroupOpen {
		return g
	}
	return api.TaskGroupToday
}
