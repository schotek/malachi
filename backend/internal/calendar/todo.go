// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package calendar

import (
	"errors"
	"fmt"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/internal/calendar/ics"
	"github.com/schotek/malachi/backend/internal/calendar/recur"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Tasks (docs/plans/tasks.md §11.2): the model of one VTODO resource of a
// CalDAV task list, read here (ParseTodo) and written by todo_write.go
// (PatchTodo, CreateTodo). Like the events, the model is pure: no store,
// no network, no clock but a parameter.
//
// The task of a resource is the master VTODO (no RECURRENCE-ID) of one
// UID: the one asked for, else the UID of the first VTODO. VEVENTs,
// VTODOs of other UIDs, VTIMEZONEs and anything else are only kept for
// the writer.

// Problem codes of tasks (besides the shared ones: ProblemICS,
// ProblemMultipleCalendars, ProblemMixedUIDs, ProblemDuplicate,
// ProblemZoneUnknown, ProblemZoneFixed, ProblemRecurrence,
// ProblemBadValue).
const (
	ProblemNoUID           = "noUID"           // the VTODO has no UID
	ProblemDueBeforeStart  = "dueBeforeStart"  // DUE before DTSTART; DUE is kept
	ProblemDueAndDuration  = "dueAndDuration"  // DUE and DURATION both present; DURATION ignored
	ProblemOnlyOverrides   = "onlyOverrides"   // no master VTODO: the first override is read, read only
	ProblemPriorityInvalid = "priorityInvalid" // PRIORITY not 0–9: read as normal
)

// MaxTodoParents caps Todo.ParentUIDs.
const MaxTodoParents = 16

// appleNoTrigger is the absolute TRIGGER Apple writes for a location
// reminder (its time is meaningless) and for an alarm it switched off.
const appleNoTrigger = "19760401T005545Z"

// Errors of tasks.
var (
	// ErrNoTask: the resource has no VTODO (of the UID asked for).
	ErrNoTask = errors.New("calendar: no task")
	// ErrTaskReadOnly: the task cannot be changed (TaskReadOnlyError says
	// why).
	ErrTaskReadOnly = errors.New("calendar: task is read only")
	// ErrTaskInput: a change or a new task is not valid (the wrapping
	// error names the field, never its value).
	ErrTaskInput = errors.New("calendar: invalid task")
)

// TaskReadOnlyError is the error of a write of a read-only task;
// errors.Is(err, ErrTaskReadOnly) holds.
type TaskReadOnlyError struct {
	Reason api.TaskReadOnlyReason
}

func (e *TaskReadOnlyError) Error() string {
	return "calendar: task is read only (" + string(e.Reason) + ")"
}

// Is makes errors.Is(err, ErrTaskReadOnly) true.
func (e *TaskReadOnlyError) Is(target error) bool { return target == ErrTaskReadOnly }

// Todo is one task read from a VTODO resource. Strings are cleaned
// (CleanLine, CleanBlock) and capped by the api limits.
type Todo struct {
	UID   string
	Title string // SUMMARY, ≤ api.MaxTaskTitleBytes
	// Notes is DESCRIPTION as plain text (else a STYLED-DESCRIPTION, HTML
	// turned into text), ≤ api.MaxTaskNotesBytes; Links its https links.
	Notes  string
	Links  []string
	Status api.TaskStatus
	// CompletedAt is COMPLETED (zero when absent, also for a task done by
	// STATUS:COMPLETED alone).
	CompletedAt time.Time
	// Due is DUE, else DTSTART + DURATION; Start is DTSTART. nil = none.
	Due   *TodoDue
	Start *TodoDue
	// RemindAt is the instant of the task's reminder (zero = none). The
	// reminder is the first VALARM in document order whose ACTION is
	// DISPLAY or AUDIO, that is not an Apple location alarm
	// (X-APPLE-PROXIMITY), and whose TRIGGER reads as a duration or a
	// date-time other than Apple's sentinel 19760401T005545Z; its instant
	// is relative to DUE with RELATED=END, to DTSTART otherwise (falling
	// back to DUE), or absolute. When that instant cannot be computed (no
	// base, out of range) RemindAt is zero but the VALARM is still the
	// reminder. PatchTodo changes exactly that VALARM and no other.
	RemindAt time.Time
	// ReminderAcknowledged: the reminder was acknowledged by a client
	// (its ACKNOWLEDGED, or the VTODO's X-MOZ-LASTACK, at or after it).
	ReminderAcknowledged bool
	// Importance is the band of PRIORITY: 1–4 high, 6–9 low, else normal.
	Importance api.TaskImportance
	// Priority is PRIORITY as read, 0–9 (0 also when absent or invalid).
	Priority int
	// Recurrence describes RRULE (or RDATEs), read only; RecurOK is false
	// when the rule was refused (the task is still read, read only).
	Recurrence *api.Recurrence
	RecurOK    bool
	// ParentUIDs are the UIDs of RELATED-TO without RELTYPE or with
	// RELTYPE=PARENT (≤ MaxTodoParents): the task is a subtask of them.
	// Related: the VTODO has any RELATED-TO.
	ParentUIDs []string
	Related    bool
	// ReadOnly and its reason: recurring (RRULE, RDATE or a VTODO with
	// RECURRENCE-ID in the resource), assigned (ORGANIZER or ATTENDEE),
	// cancelled, in that order.
	ReadOnly       bool
	ReadOnlyReason api.TaskReadOnlyReason
	// Created and Modified are CREATED and LAST-MODIFIED (zero = absent).
	Created, Modified time.Time
	Problems          []Problem
}

// TodoDue is a DUE or DTSTART value as written: its kind (a DATE, a
// floating, UTC or TZID DATE-TIME) and wall clock, so that the writer
// can keep it.
type TodoDue struct {
	Kind ics.Kind
	// Wall is the value's fields as if UTC (a date at midnight; for
	// KindUTC the instant).
	Wall time.Time
	// TZID is the parameter as written (KindZoned only); Zone the IANA
	// zone it resolved to ("UTC" for KindUTC; "" when floating, a date,
	// or a TZID that resolved to nothing, which reads as floating).
	TZID string
	Zone string
	// FromDuration: the due date is DTSTART + DURATION, not a DUE.
	FromDuration bool

	loc *time.Location // the resolved zone of KindUTC and KindZoned
}

// Instant returns the moment of the value: floating times and dates are
// read in local (nil = UTC), a date at midnight.
func (d *TodoDue) Instant(local *time.Location) time.Time {
	if local == nil {
		local = time.UTC
	}
	switch {
	case d.Kind == ics.KindUTC:
		return d.Wall
	case d.Kind == ics.KindZoned && d.loc != nil:
		return localize(d.Wall, d.loc).UTC()
	}
	return localize(d.Wall, local).UTC()
}

// API returns the value as api.TaskDue: a date alone for KindDate, else
// the date and "HH:MM" in Zone (TimeZone "" for floating and for a TZID
// that did not resolve).
func (d *TodoDue) API() api.TaskDue {
	if d.Kind == ics.KindDate {
		return api.TaskDue{Date: api.Date(d.Wall.Format(time.DateOnly))}
	}
	w, zone := d.Wall, api.TimeZone("")
	if d.loc != nil {
		zone = api.TimeZone(d.Zone)
		show := d.loc
		if l, err := LoadZone(d.Zone); err == nil {
			show = l
		}
		w = wallOf(d.Instant(nil).In(show))
	}
	return api.TaskDue{Date: api.Date(w.Format(time.DateOnly)), Time: w.Format("15:04"), TimeZone: zone}
}

// ics returns the value as an ics.Time.
func (d *TodoDue) ics() ics.Time {
	w := d.Wall
	t := ics.Time{Kind: d.Kind, Year: w.Year(), Month: w.Month(), Day: w.Day(), Hour: w.Hour(), Minute: w.Minute(), Second: w.Second()}
	if d.Kind == ics.KindZoned {
		t.TZID = d.TZID
	}
	if d.Kind == ics.KindDate {
		t.Hour, t.Minute, t.Second = 0, 0, 0
	}
	return t
}

// APITask returns the task's content as an api.Task; the caller sets ID,
// ListID, AccountID, Version, SubtaskCount and Link.
func (t *Todo) APITask() api.Task {
	out := api.Task{
		Title: t.Title, Notes: t.Notes, Links: t.Links, HasNotes: t.Notes != "",
		Status: t.Status, Importance: t.Importance, Recurrence: t.Recurrence,
		ReadOnly: t.ReadOnly, ReadOnlyReason: t.ReadOnlyReason,
	}
	if !t.CompletedAt.IsZero() {
		c := t.CompletedAt
		out.CompletedAt = &c
	}
	if t.Due != nil {
		d := t.Due.API()
		out.Due = &d
	}
	if !t.RemindAt.IsZero() {
		r := t.RemindAt
		out.RemindAt = &r
	}
	if !t.Created.IsZero() {
		c := t.Created
		out.Created = &c
	}
	if !t.Modified.IsZero() {
		m := t.Modified
		out.Modified = &m
	}
	return out
}

// TodoReadOptions are the parameters of ParseTodo.
type TodoReadOptions struct {
	// UID picks the VTODO; "" = the UID of the first VTODO.
	UID string
	// Zone reads floating and date values (due dates, reminders relative
	// to them); nil = UTC.
	Zone *time.Location
}

// ParseTodo reads the task of one iCalendar resource (≤ ics.MaxBytes):
// ErrNoTask when it has no VTODO of the UID, ics.ErrTooBig over the cap.
func ParseTodo(data []byte, opts TodoReadOptions) (Todo, error) {
	parsed, err := ics.Parse(data)
	if err != nil {
		return Todo{}, err
	}
	return TodoFromICS(parsed, opts)
}

// TodoFromICS reads the task of a parsed resource (see ParseTodo).
func TodoFromICS(obj *ics.Object, opts TodoReadOptions) (out Todo, err error) {
	defer func() {
		if r := recover(); r != nil {
			out, err = Todo{}, fmt.Errorf("%w: %v", ics.ErrMalformed, "calendar: task read failed")
		}
	}()
	res, err := readTodo(obj, opts)
	if err != nil {
		return Todo{}, err
	}
	return res.todo, nil
}

// TodoUIDs lists the distinct UIDs of the VTODOs of the first VCALENDAR,
// in order (cleaned; empty UIDs skipped).
func TodoUIDs(obj *ics.Object) []string {
	var out []string
	for _, c := range obj.Calendar().Children("VTODO") {
		if u := CleanLine(c.Property("UID").Text(), MaxUIDBytes); u != "" && !containsString(out, u) {
			out = append(out, u)
		}
	}
	return out
}

func containsString(list []string, s string) bool {
	for _, v := range list {
		if v == s {
			return true
		}
	}
	return false
}

// todoRead is a Todo with the components it came from.
type todoRead struct {
	todo   Todo
	cal    *ics.Component
	master *ics.Component
	alarm  *ics.Component // the reminder's VALARM, a child of master
	r      *reader
	local  *time.Location
}

func readTodo(obj *ics.Object, opts TodoReadOptions) (todoRead, error) {
	res := todoRead{local: opts.Zone}
	if res.local == nil {
		res.local = time.UTC
	}
	cal := obj.Calendar()
	if cal == nil {
		return res, ErrNoTask
	}
	res.cal = cal
	t := &res.todo
	if obj.HasProblems() {
		t.Problems = append(t.Problems, Problem{Code: ProblemICS, Detail: strconv.Itoa(len(obj.Problems))})
	}
	if len(obj.Calendars) > 1 {
		t.Problems = append(t.Problems, Problem{Code: ProblemMultipleCalendars})
	}
	todos := cal.Children("VTODO")
	if len(todos) == 0 {
		return res, ErrNoTask
	}
	uid := CleanLine(opts.UID, MaxUIDBytes)
	if opts.UID == "" {
		uid = CleanLine(todos[0].Property("UID").Text(), MaxUIDBytes)
	}
	var master, firstOverride *ics.Component
	mixed, anyOverride := false, false
	for _, c := range todos {
		if c.Property("RECURRENCE-ID") != nil {
			anyOverride = true
		}
		if CleanLine(c.Property("UID").Text(), MaxUIDBytes) != uid {
			mixed = true
			continue
		}
		switch {
		case c.Property("RECURRENCE-ID") != nil:
			if firstOverride == nil {
				firstOverride = c
			}
		case master == nil:
			master = c
		default:
			t.Problems = append(t.Problems, Problem{Code: ProblemDuplicate, Detail: "master"})
		}
	}
	if mixed {
		t.Problems = append(t.Problems, Problem{Code: ProblemMixedUIDs})
	}
	if master == nil {
		if firstOverride == nil {
			return res, ErrNoTask
		}
		master = firstOverride
		t.Problems = append(t.Problems, Problem{Code: ProblemOnlyOverrides})
	}
	if uid == "" {
		t.Problems = append(t.Problems, Problem{Code: ProblemNoUID})
	}
	res.master = master
	res.r = newReader(cal, FromOptions{})
	res.read(anyOverride)
	t.Problems = append(t.Problems, res.r.problems...)
	return res, nil
}

// read fills res.todo from res.master.
func (res *todoRead) read(anyOverride bool) {
	c, t, r := res.master, &res.todo, res.r
	t.UID = CleanLine(c.Property("UID").Text(), MaxUIDBytes)
	t.Title = CleanLine(c.Property("SUMMARY").Text(), api.MaxTaskTitleBytes)
	switch {
	case c.Property("DESCRIPTION") != nil:
		t.Notes = CleanBlock(c.Property("DESCRIPTION").Text(), api.MaxTaskNotesBytes)
	case c.Property("STYLED-DESCRIPTION") != nil:
		sd := c.Property("STYLED-DESCRIPTION")
		if strings.Contains(strings.ToLower(sd.Param("FMTTYPE")), "html") {
			t.Notes = capBytes(NotesFromHTML(sd.Text()), api.MaxTaskNotesBytes)
		} else {
			t.Notes = CleanBlock(sd.Text(), api.MaxTaskNotesBytes)
		}
	}
	t.Links = Links(t.Notes)
	t.Created = r.stamp(c.Property("CREATED"))
	t.Modified = r.stamp(c.Property("LAST-MODIFIED"))

	// Status.
	status := strings.ToUpper(strings.TrimSpace(propValue(c, "STATUS")))
	t.Status = api.TaskOpen
	switch {
	case status == "CANCELLED":
		t.Status = api.TaskCancelled
	case status == "COMPLETED" || c.Property("COMPLETED") != nil:
		t.Status = api.TaskDone
	}
	if p := c.Property("COMPLETED"); p != nil {
		if at, ok := res.instant(p); ok {
			t.CompletedAt = at
		}
	}

	// Due and start.
	t.Start = res.value(c.Property("DTSTART"))
	dueP, durP := c.Property("DUE"), c.Property("DURATION")
	if dueP != nil {
		t.Due = res.value(dueP)
		if durP != nil {
			r.note(ProblemDueAndDuration)
		}
	} else if durP != nil && t.Start != nil {
		d, err := durP.Duration()
		switch {
		case err != nil:
			r.note(ProblemBadValue)
		case d.Negative:
			r.note(ProblemDueBeforeStart)
		default:
			due := *t.Start
			due.Wall = d.AddTo(t.Start.Wall)
			if due.Kind == ics.KindDate {
				due.Wall = time.Date(due.Wall.Year(), due.Wall.Month(), due.Wall.Day(), 0, 0, 0, 0, time.UTC)
			}
			due.FromDuration = true
			if y := due.Wall.Year(); y >= minYear && y <= 9999 {
				t.Due = &due
			} else {
				r.note(ProblemBadValue)
			}
		}
	}
	if t.Due != nil && t.Start != nil && t.Due.Instant(res.local).Before(t.Start.Instant(res.local)) {
		r.note(ProblemDueBeforeStart)
	}

	// Importance.
	t.Importance = api.TaskImportanceNormal
	if p := c.Property("PRIORITY"); p != nil {
		n, err := p.Integer()
		if err != nil || n < 0 || n > 9 {
			r.note(ProblemPriorityInvalid)
		} else {
			t.Priority = int(n)
			t.Importance = priorityBand(t.Priority)
		}
	}

	res.reminder()

	// Relations.
	for _, p := range c.Properties("RELATED-TO") {
		t.Related = true
		switch strings.ToUpper(strings.TrimSpace(p.Param("RELTYPE"))) {
		case "", "PARENT":
		default:
			continue
		}
		if u := CleanLine(p.Text(), MaxUIDBytes); u != "" && u != t.UID && !containsString(t.ParentUIDs, u) && len(t.ParentUIDs) < MaxTodoParents {
			t.ParentUIDs = append(t.ParentUIDs, u)
		}
	}

	// Recurrence and why the task is read only.
	recurring := anyOverride || c.Property("RECURRENCE-ID") != nil
	if rr, rd := c.Properties("RRULE"), c.Properties("RDATE"); len(rr) > 0 || len(rd) > 0 {
		recurring = true
		res.recurrence(rr, len(rd) > 0)
	}
	switch {
	case recurring:
		t.ReadOnlyReason = api.TaskReadOnlyRecurring
	case c.Property("ORGANIZER") != nil || c.Property("ATTENDEE") != nil:
		t.ReadOnlyReason = api.TaskReadOnlyAssigned
	case t.Status == api.TaskCancelled:
		t.ReadOnlyReason = api.TaskReadOnlyCancelled
	}
	t.ReadOnly = t.ReadOnlyReason != ""
}

func priorityBand(n int) api.TaskImportance {
	switch {
	case n >= 1 && n <= 4:
		return api.TaskImportanceHigh
	case n >= 6 && n <= 9:
		return api.TaskImportanceLow
	}
	return api.TaskImportanceNormal
}

// value reads a DUE or DTSTART; nil when absent or unusable (noted).
func (res *todoRead) value(p *ics.Property) *TodoDue {
	if p == nil {
		return nil
	}
	v, err := p.Time()
	if err != nil {
		res.r.note(ProblemBadValue)
		return nil
	}
	if v.Year < minYear {
		res.r.note(ProblemBadValue)
		return nil
	}
	return res.todoDue(v)
}

func (res *todoRead) todoDue(v ics.Time) *TodoDue {
	d := &TodoDue{Kind: v.Kind, Wall: v.Wall()}
	switch v.Kind {
	case ics.KindUTC:
		d.Zone, d.loc = "UTC", time.UTC
	case ics.KindZoned:
		d.TZID = v.TZID
		w := res.r.resolve(v) // notes an unknown or fixed zone
		if w.timed() && w.loc != nil {
			d.Zone, d.loc = w.zone, w.loc
		}
	}
	return d
}

// instant reads a DATE-TIME property (COMPLETED, ACKNOWLEDGED, an
// absolute TRIGGER) as an instant: floating values in res.local.
func (res *todoRead) instant(p *ics.Property) (time.Time, bool) {
	if p == nil {
		return time.Time{}, false
	}
	v, err := p.Time()
	if err != nil || v.Year < minYear {
		res.r.note(ProblemBadValue)
		return time.Time{}, false
	}
	return res.todoDue(v).Instant(res.local), true
}

// reminder picks the task's reminder (see Todo.RemindAt). The choice
// depends on the alarms alone, never on the due date or the start, so
// that a change of the due date never makes another alarm the reminder.
func (res *todoRead) reminder() {
	c, t := res.master, &res.todo
	for _, a := range c.Children("VALARM") {
		if !isShownAlarm(a) || a.Property("X-APPLE-PROXIMITY") != nil {
			continue
		}
		tr, ok := res.trigger(a)
		if !ok {
			continue
		}
		res.alarm = a
		at, ok := res.triggerAt(tr)
		if !ok {
			return
		}
		t.RemindAt = at
		if ack, ok := res.instant(a.Property("ACKNOWLEDGED")); ok && !ack.Before(at) {
			t.ReminderAcknowledged = true
		}
		if ack, ok := res.instant(c.Property("X-MOZ-LASTACK")); ok && !ack.Before(at) {
			t.ReminderAcknowledged = true
		}
		return
	}
}

// alarmTrigger is a TRIGGER that reads: a duration relative to the start
// or the end (DUE), or an absolute time.
type alarmTrigger struct {
	relative bool
	end      bool
	d        ics.Duration
	abs      *TodoDue
}

// trigger reads an alarm's TRIGGER; false when it does not read, is a
// date, is before the year 1000 or is Apple's sentinel.
func (res *todoRead) trigger(a *ics.Component) (alarmTrigger, bool) {
	tp := a.Property("TRIGGER")
	if tp == nil {
		return alarmTrigger{}, false
	}
	v := strings.TrimSpace(tp.Value)
	if strings.EqualFold(v, appleNoTrigger) {
		return alarmTrigger{}, false
	}
	if v != "" && strings.ContainsRune("Pp+-", rune(v[0])) {
		d, err := tp.Duration()
		if err != nil {
			res.r.note(ProblemBadValue)
			return alarmTrigger{}, false
		}
		return alarmTrigger{relative: true, d: d, end: strings.EqualFold(strings.TrimSpace(tp.Param("RELATED")), "END")}, true
	}
	pt, err := tp.Time()
	if err != nil || pt.Kind == ics.KindDate || pt.Year < minYear {
		res.r.note(ProblemBadValue)
		return alarmTrigger{}, false
	}
	return alarmTrigger{abs: res.todoDue(pt)}, true
}

// triggerAt is the instant of a trigger: a relative one from DUE
// (RELATED=END) or DTSTART, falling back to DUE; false without a base or
// outside the years 1000–9999.
func (res *todoRead) triggerAt(tr alarmTrigger) (time.Time, bool) {
	var at time.Time
	if tr.relative {
		t := &res.todo
		base := t.Start
		if tr.end || base == nil {
			base = t.Due
		}
		if base == nil {
			return time.Time{}, false
		}
		at = tr.d.AddTo(base.Instant(res.local).In(res.local)).UTC()
	} else {
		at = tr.abs.Instant(res.local)
	}
	if y := at.Year(); y < minYear || y > 9999 {
		res.r.note(ProblemBadValue)
		return time.Time{}, false
	}
	return at.Truncate(time.Second), true
}

// recurrence describes RRULE (or RDATEs alone) of the master.
func (res *todoRead) recurrence(rr []*ics.Property, rdates bool) {
	t := &res.todo
	t.RecurOK = true
	if len(rr) == 0 {
		t.Recurrence = &api.Recurrence{Frequency: api.FrequencyDaily, Interval: 1, Complex: true}
		return
	}
	base := t.Start
	if base == nil {
		base = t.Due
	}
	loc := time.UTC
	if base != nil && base.loc != nil {
		loc = base.loc
	}
	rule, perr := recur.Parse(rr[0].Value)
	err := perr
	if perr == nil {
		switch {
		case base == nil:
			err = recur.ErrUnsupported
		case base.Kind == ics.KindUTC || base.Kind == ics.KindZoned && base.loc != nil:
			err = recur.CheckStart(rule, base.Instant(nil), loc)
		default:
			err = recur.CheckStart(rule, base.Wall, time.UTC)
		}
	}
	if err != nil {
		res.r.note(ProblemRecurrence)
		t.RecurOK = false
	}
	rec := api.Recurrence{Frequency: freqOf(rr[0].Value), Interval: 1, Complex: true}
	if perr == nil {
		rec = toAPIRecurrence(recur.ToAPI(rule, loc))
		rec.Complex = rec.Complex || rdates
	}
	t.Recurrence = &rec
}
