// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package calendar

import (
	"fmt"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/internal/calendar/ics"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Writing tasks (docs/plans/tasks.md U8, §11.2 "Co démon zapisuje"). A
// change is a patch of the stored resource: the parsed tree is changed in
// place and encoded again, so every property the change does not manage
// keeps its parameters and its place (only folding and line endings may
// change), and so does every other component (VTIMEZONEs, VEVENTs, other
// VTODOs, other clients' VALARMs).
//
// Managed, of the calendar: METHOD (removed: a CalDAV resource has none).
// Managed, of the task's VTODO, each only when its field changes:
//
//	title      SUMMARY (its parameters kept but ALTREP)
//	notes      DESCRIPTION (parameters kept but ALTREP); X-ALT-DESC and
//	           STYLED-DESCRIPTION removed, they would show the old text
//	due        DUE in the original kind and TZID unless the change
//	           switches between a day and a time or names another zone;
//	           DURATION removed; an existing DTSTART made the same kind
//	           and not later than DUE; a VTIMEZONE added for a new IANA
//	           TZID the resource has none for
//	importance PRIORITY 1, 5 or 9, only when the band changes
//	reminder   the TRIGGER of the reminder's VALARM (the one
//	           Todo.RemindAt was read from), its ACKNOWLEDGED removed; a
//	           new VALARM (ACTION:DISPLAY) when there is none; removal
//	           removes that VALARM only
//	done       STATUS:COMPLETED, COMPLETED (UTC), PERCENT-COMPLETE:100;
//	open again STATUS:NEEDS-ACTION, COMPLETED and PERCENT-COMPLETE removed
//
// and with any change LAST-MODIFIED and DTSTAMP (UTC). SEQUENCE is never
// written; a new task never gets DTSTART, PERCENT-COMPLETE or DURATION.
//
// A relative reminder is written as an exact duration (hours, minutes,
// seconds: "-PT26H"), RELATED=END to DUE; without a due date, or when the
// distance is over ics.MaxDurationSeconds, as an absolute UTC time.

// TodoChange is a change of a task (PatchTodo) or the fields of a new
// task (CreateTodo). A nil field is not changed.
type TodoChange struct {
	// Title: cleaned with CleanLine; "" after cleaning or over
	// api.MaxTaskTitleBytes is ErrTaskInput.
	Title *string
	// Notes: cleaned with CleanBlock, ≤ api.MaxTaskNotesBytes; "" removes.
	Notes *string
	// Due: Date "" removes it; Time "" makes it a day (DUE;VALUE=DATE).
	Due *api.TaskDue
	// Reminder: At nil removes it.
	Reminder   *api.TaskReminder
	Importance *api.TaskImportance
	// Done: true completes the task, false opens it again (PatchTodo
	// only).
	Done *bool
}

// TodoWriteOptions are the parameters of PatchTodo and CreateTodo.
type TodoWriteOptions struct {
	// Now is written as COMPLETED, DTSTAMP, LAST-MODIFIED (and CREATED);
	// required.
	Now time.Time
	// Zone reads floating and date due dates for a relative reminder
	// (the user's zone); nil = UTC.
	Zone *time.Location
	// UID picks the VTODO of PatchTodo; "" = the first VTODO's UID.
	UID string
}

// PatchTodo applies the change to the stored resource raw and returns the
// new resource; changed is false (and out is raw) when the change changes
// nothing. A read-only task (Todo.ReadOnly) is refused with a
// *TaskReadOnlyError; ErrNoTask when raw has no VTODO of the UID.
func PatchTodo(raw []byte, ch TodoChange, opts TodoWriteOptions) (out []byte, changed bool, err error) {
	defer func() {
		if r := recover(); r != nil {
			out, changed, err = nil, false, fmt.Errorf("%w: calendar: task write failed", ics.ErrMalformed)
		}
	}()
	in, err := ch.clean(opts)
	if err != nil {
		return nil, false, err
	}
	parsed, err := ics.Parse(raw)
	if err != nil {
		return nil, false, err
	}
	res, err := readTodo(parsed, TodoReadOptions{UID: opts.UID, Zone: opts.Zone})
	if err != nil {
		return nil, false, err
	}
	if res.todo.ReadOnly {
		return nil, false, &TaskReadOnlyError{Reason: res.todo.ReadOnlyReason}
	}
	changed, err = res.apply(in, opts)
	if err != nil {
		return nil, false, err
	}
	if !changed {
		return slices.Clone(raw), false, nil
	}
	res.cal.Props = slices.DeleteFunc(res.cal.Props, func(p ics.Property) bool { return p.Name == "METHOD" })
	out, err = ics.Encode(parsed)
	if err != nil {
		return nil, false, err
	}
	return out, true, nil
}

// CreateTodo writes a new resource: PRODID, VERSION and one VTODO with
// UID, DTSTAMP, CREATED, LAST-MODIFIED, SUMMARY, STATUS:NEEDS-ACTION and,
// when given, DESCRIPTION, DUE (with its VTIMEZONE), PRIORITY (high and
// low only) and a VALARM. Title is required; Done must not be true.
func CreateTodo(uid string, ch TodoChange, opts TodoWriteOptions) (out []byte, err error) {
	defer func() {
		if r := recover(); r != nil {
			out, err = nil, fmt.Errorf("%w: calendar: task write failed", ics.ErrMalformed)
		}
	}()
	uid = strings.TrimSpace(uid)
	if uid == "" || len(uid) > MaxUIDBytes || CleanLine(uid, MaxUIDBytes) != uid {
		return nil, fmt.Errorf("%w: uid", ErrTaskInput)
	}
	if ch.Title == nil {
		return nil, fmt.Errorf("%w: title", ErrTaskInput)
	}
	if ch.Done != nil && *ch.Done {
		return nil, fmt.Errorf("%w: a new task cannot be done", ErrTaskInput)
	}
	in, err := ch.clean(opts)
	if err != nil {
		return nil, err
	}
	now := ics.UTCOf(opts.Now)
	todo := &ics.Component{Name: "VTODO", Props: []ics.Property{
		ics.NewText("UID", uid),
		ics.NewTime("DTSTAMP", now),
		ics.NewTime("CREATED", now),
		ics.NewTime("LAST-MODIFIED", now),
		ics.NewText("SUMMARY", *in.Title),
		ics.NewProperty("STATUS", "NEEDS-ACTION"),
	}}
	cal := &ics.Component{Name: "VCALENDAR", Props: []ics.Property{
		ics.NewProperty("PRODID", ProdID),
		ics.NewProperty("VERSION", "2.0"),
	}, Components: []*ics.Component{todo}}
	res, err := readTodo(&ics.Object{Calendars: []*ics.Component{cal}}, TodoReadOptions{Zone: opts.Zone})
	if err != nil {
		return nil, err
	}
	in.Title, in.Done = nil, nil
	if _, err := res.apply(in, opts); err != nil {
		return nil, err
	}
	return ics.EncodeComponent(cal)
}

// clean validates and cleans a change; Now is required.
func (ch TodoChange) clean(opts TodoWriteOptions) (TodoChange, error) {
	if opts.Now.IsZero() {
		return ch, fmt.Errorf("%w: no time of the write", ErrTaskInput)
	}
	if y := opts.Now.UTC().Year(); y < minYear || y > 9999 {
		return ch, fmt.Errorf("%w: time of the write", ErrTaskInput)
	}
	out := ch
	if ch.Title != nil {
		if len(*ch.Title) > api.MaxTaskTitleBytes {
			return ch, fmt.Errorf("%w: title too long", ErrTaskInput)
		}
		t := CleanLine(*ch.Title, 0)
		if t == "" {
			return ch, fmt.Errorf("%w: empty title", ErrTaskInput)
		}
		out.Title = &t
	}
	if ch.Notes != nil {
		if len(*ch.Notes) > api.MaxTaskNotesBytes {
			return ch, fmt.Errorf("%w: notes too long", ErrTaskInput)
		}
		n := CleanBlock(*ch.Notes, 0)
		out.Notes = &n
	}
	if ch.Importance != nil {
		switch *ch.Importance {
		case api.TaskImportanceLow, api.TaskImportanceNormal, api.TaskImportanceHigh:
		default:
			return ch, fmt.Errorf("%w: importance", ErrTaskInput)
		}
	}
	if ch.Due != nil && ch.Due.Date != "" {
		if _, err := dueInput(*ch.Due, nil); err != nil {
			return ch, err
		}
	}
	if ch.Reminder != nil && ch.Reminder.At != nil {
		if y := ch.Reminder.At.UTC().Year(); y < minYear || y > 9999 {
			return ch, fmt.Errorf("%w: reminder", ErrTaskInput)
		}
	}
	return out, nil
}

// dueInput turns an api.TaskDue into the DUE to write: in orig's kind and
// TZID when the input keeps orig's zone (see sameZone), else as the input
// says ("" floating, "UTC", an IANA zone as TZID).
func dueInput(in api.TaskDue, orig *TodoDue) (*TodoDue, error) {
	day, err := time.Parse(time.DateOnly, string(in.Date))
	if err != nil || day.Year() < minYear {
		return nil, fmt.Errorf("%w: due date", ErrTaskInput)
	}
	if in.Time == "" {
		return &TodoDue{Kind: ics.KindDate, Wall: day}, nil
	}
	clock, err := time.Parse("15:04", in.Time)
	if err != nil {
		clock, err = time.Parse("15:04:05", in.Time)
	}
	if err != nil {
		return nil, fmt.Errorf("%w: due time", ErrTaskInput)
	}
	wall := time.Date(day.Year(), day.Month(), day.Day(), clock.Hour(), clock.Minute(), clock.Second(), 0, time.UTC)
	if orig != nil && orig.Kind != ics.KindDate && sameZone(orig, string(in.TimeZone)) {
		d := *orig
		d.Wall, d.FromDuration = wall, false
		return &d, nil
	}
	switch in.TimeZone {
	case "":
		return &TodoDue{Kind: ics.KindFloating, Wall: wall}, nil
	case "UTC":
		return &TodoDue{Kind: ics.KindUTC, Wall: wall, Zone: "UTC", loc: time.UTC}, nil
	}
	loc, err := LoadZone(string(in.TimeZone))
	if err != nil {
		return nil, fmt.Errorf("%w: due time zone: %w", ErrTaskInput, err)
	}
	if loc == time.UTC {
		return &TodoDue{Kind: ics.KindUTC, Wall: wall, Zone: "UTC", loc: time.UTC}, nil
	}
	return &TodoDue{Kind: ics.KindZoned, Wall: wall, TZID: loc.String(), Zone: loc.String(), loc: loc}, nil
}

// sameZone: the input zone z names orig's own representation.
func sameZone(orig *TodoDue, z string) bool {
	switch orig.Kind {
	case ics.KindFloating:
		return z == ""
	case ics.KindUTC:
		return z == "UTC"
	case ics.KindZoned:
		if orig.loc == nil {
			return z == "" || z == orig.TZID
		}
		return z == orig.Zone || z == orig.TZID
	}
	return false
}

// apply makes the cleaned change on res.master; it reports whether
// anything changed.
func (res *todoRead) apply(ch TodoChange, opts TodoWriteOptions) (bool, error) {
	c, t := res.master, &res.todo
	changed := false
	if ch.Title != nil && *ch.Title != t.Title {
		setText(c, "SUMMARY", *ch.Title)
		changed = true
	}
	if ch.Notes != nil && *ch.Notes != t.Notes {
		removeProps(c, "X-ALT-DESC", "STYLED-DESCRIPTION")
		if *ch.Notes == "" {
			removeProps(c, "DESCRIPTION")
		} else {
			setText(c, "DESCRIPTION", *ch.Notes)
		}
		changed = true
	}
	if ch.Importance != nil && *ch.Importance != t.Importance {
		n := map[api.TaskImportance]int{api.TaskImportanceHigh: 1, api.TaskImportanceNormal: 5, api.TaskImportanceLow: 9}[*ch.Importance]
		setProp(c, ics.NewProperty("PRIORITY", strconv.Itoa(n)))
		changed = true
	}

	due, dueChanged := t.Due, false
	if ch.Due != nil {
		if ch.Due.Date == "" {
			if t.Due != nil || c.Property("DURATION") != nil {
				removeProps(c, "DUE", "DURATION")
				due, dueChanged = nil, true
			}
		} else {
			nd, err := dueInput(*ch.Due, t.Due)
			if err != nil {
				return false, err
			}
			if t.Due == nil || nd.API() != t.Due.API() {
				setProp(c, ics.NewTime("DUE", nd.ics()))
				removeProps(c, "DURATION")
				res.alignStart(nd)
				if err := res.ensureZone(nd); err != nil {
					return false, err
				}
				due, dueChanged = nd, true
			}
		}
	}
	changed = changed || dueChanged

	if ch.Reminder != nil {
		switch at := ch.Reminder.At; {
		case at == nil:
			if res.alarm != nil {
				c.Components = slices.DeleteFunc(c.Components, func(x *ics.Component) bool { return x == res.alarm })
				res.alarm = nil
				changed = true
			}
		case res.alarm == nil || dueChanged || !at.Truncate(time.Second).Equal(t.RemindAt):
			trigger := triggerProp(at.UTC().Truncate(time.Second), due, opts.Zone)
			if res.alarm == nil {
				c.Components = append(c.Components, &ics.Component{Name: "VALARM", Props: []ics.Property{
					ics.NewProperty("ACTION", "DISPLAY"),
					ics.NewText("DESCRIPTION", "Reminder"),
					trigger,
				}})
			} else {
				setProp(res.alarm, trigger)
				removeProps(res.alarm, "ACKNOWLEDGED")
			}
			changed = true
		}
	}

	if ch.Done != nil {
		switch {
		case *ch.Done && t.Status != api.TaskDone:
			setProp(c, ics.NewProperty("STATUS", "COMPLETED"))
			setProp(c, ics.NewTime("COMPLETED", ics.UTCOf(opts.Now)))
			setProp(c, ics.NewProperty("PERCENT-COMPLETE", "100"))
			changed = true
		case !*ch.Done && t.Status == api.TaskDone:
			removeProps(c, "COMPLETED", "PERCENT-COMPLETE")
			setProp(c, ics.NewProperty("STATUS", "NEEDS-ACTION"))
			changed = true
		}
	}

	if changed {
		now := ics.UTCOf(opts.Now)
		setProp(c, ics.NewTime("LAST-MODIFIED", now))
		setProp(c, ics.NewTime("DTSTAMP", now))
	}
	return changed, nil
}

// triggerProp writes a reminder at: relative to due (RELATED=END) when
// there is one and the distance fits a DURATION, else absolute in UTC.
func triggerProp(at time.Time, due *TodoDue, local *time.Location) ics.Property {
	if due != nil {
		d := at.Sub(due.Instant(local))
		neg := d < 0
		if neg {
			d = -d
		}
		if s := int64(d / time.Second); s <= ics.MaxDurationSeconds && d%time.Second == 0 {
			dur := ics.Duration{Negative: neg && s > 0, Hours: int(s / 3600), Minutes: int(s % 3600 / 60), Seconds: int(s % 60)}
			return ics.NewProperty("TRIGGER", dur.String(), ics.Param{Name: "RELATED", Values: []string{"END"}})
		}
	}
	return ics.NewProperty("TRIGGER", ics.UTCOf(at).Value(), ics.Param{Name: "VALUE", Values: []string{"DATE-TIME"}})
}

// alignStart makes an existing DTSTART the kind of due and not later.
func (res *todoRead) alignStart(due *TodoDue) {
	c := res.master
	p := c.Property("DTSTART")
	if p == nil {
		return
	}
	v, err := p.Time()
	if err != nil || v.Year < minYear {
		return // unreadable: left as it is
	}
	old := res.todoDue(v)
	ownWall := old.Wall
	if old.Kind == ics.KindUTC {
		ownWall = wallOf(old.Wall.In(res.local))
	}
	s := &TodoDue{Kind: due.Kind, TZID: due.TZID, Zone: due.Zone, loc: due.loc}
	switch due.Kind {
	case ics.KindDate:
		s.Wall = time.Date(ownWall.Year(), ownWall.Month(), ownWall.Day(), 0, 0, 0, 0, time.UTC)
	case ics.KindFloating:
		s.Wall = ownWall
	case ics.KindUTC:
		s.Wall = old.Instant(res.local)
	default:
		s.Wall = ownWall
		if due.loc != nil && (old.Kind == ics.KindUTC || old.Kind == ics.KindZoned && old.loc != nil) {
			s.Wall = wallOf(old.Instant(res.local).In(due.loc))
		}
	}
	if s.Wall.After(due.Wall) {
		s.Wall = due.Wall
	}
	nv := s.ics()
	if nv.Kind == v.Kind && nv.Value() == v.Value() && (nv.Kind != ics.KindZoned || nv.TZID == v.TZID) {
		return
	}
	setProp(c, ics.NewTime("DTSTART", nv))
}

// ensureZone adds the VTIMEZONE of a TZID the resource has none for.
func (res *todoRead) ensureZone(d *TodoDue) error {
	if d.Kind != ics.KindZoned || d.loc == nil || d.loc == time.UTC {
		return nil
	}
	for _, z := range res.cal.Children("VTIMEZONE") {
		if propValue(z, "TZID") == d.TZID {
			return nil
		}
	}
	if d.TZID != d.loc.String() {
		return nil // an original TZID that resolved; its VTIMEZONE is not ours to write
	}
	at := d.Instant(nil)
	vtz, err := VTimezone(d.loc, at, at)
	if err != nil {
		return fmt.Errorf("calendar: VTIMEZONE of a task: %w", err)
	}
	res.cal.Components = append([]*ics.Component{vtz}, res.cal.Components...)
	return nil
}

// setProp replaces the properties named p.Name with p, at the place of
// the first one (appended when there is none).
func setProp(c *ics.Component, p ics.Property) {
	at := -1
	out := c.Props[:0]
	for _, q := range c.Props {
		if q.Name != p.Name {
			out = append(out, q)
			continue
		}
		if at < 0 {
			at = len(out)
			out = append(out, p)
		}
	}
	if at < 0 {
		out = append(out, p)
	}
	c.Props = out
}

// setText sets a TEXT property, keeping the parameters of the original
// but ALTREP (which points to the old text) and ENCODING.
func setText(c *ics.Component, name, text string) {
	var params []ics.Param
	if p := c.Property(name); p != nil {
		for _, pa := range p.Params {
			if pa.Name != "ALTREP" && pa.Name != "ENCODING" {
				params = append(params, ics.Param{Name: pa.Name, Values: slices.Clone(pa.Values)})
			}
		}
	}
	setProp(c, ics.NewText(name, text, params...))
}

func removeProps(c *ics.Component, names ...string) {
	c.Props = slices.DeleteFunc(c.Props, func(p ics.Property) bool { return slices.Contains(names, p.Name) })
}
