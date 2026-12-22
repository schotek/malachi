// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package graph

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/calendar/recur"
	"github.com/schotek/malachi/backend/internal/transport"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Microsoft To Do through Graph v1.0 (docs/plans/tasks.md §4.3, U7, U9,
// U10, U12, U13 and what §11.1 found): task lists, a delta per list,
// one task, and server-first writes.
//
// Much of To Do is not documented, so this layer is defensive:
//
//   - To Do has no immutable ids: no Prefer IdType is sent (a task's id
//     changes when it moves to another list), only odata.maxpagesize.
//   - The delta's tombstones ("@removed") and its token lifetime are not
//     described for To Do: a token the service no longer accepts (410,
//     syncStateNotFound and the like, or a 400 on a stored link) starts
//     the pass over once as a full listing; an item may come twice
//     (the later state wins within a page; ToDoPage never names one id
//     both changed and removed).
//   - If-Match is not documented for To Do: a guarded write first reads
//     the task and compares its @odata.etag, and sends If-Match as well;
//     a 412 is the same conflict.
//   - The due date is a dateTimeTimeZone whose time To Do drops: it is
//     read as a date (midnight in its own zone, else rounded to the
//     nearest midnight in the reader's zone) and written as midnight UTC.
//   - What completing a repeating task does is not documented: the
//     recurrence is read (any present value marks the task Recurring, even
//     one this code cannot parse) and never written; ToDoPatch has no
//     field for it and no write sends the key.
//   - Whether flagged-e-mail tasks can be changed is not documented:
//     nothing here refuses it; the caller does (ToDoList.WellKnown).
//   - checklistItems are a separate navigation: counting them costs a
//     request per task, so SubtaskCount is not read (0).
//
// Every string from the service is hostile input: cleaned and capped as
// the calendar's and the contacts' are (calendar.CleanLine / CleanBlock).
// A field of the wrong JSON type reads as absent; an item that is not an
// object or has no usable id is skipped.

// Caps and constants of To Do data.
const (
	// MaxToDoLists caps the lists ToDoLists returns.
	MaxToDoLists = api.MaxTaskListsPerAccount
	// MaxToDoExternalIDBytes caps a linkedResource's externalId (the
	// linked message's Message-ID; RFC 5322 lines are at most 998).
	MaxToDoExternalIDBytes = 998
	// MaxToDoLinkedResources caps the linked resources read of a task.
	MaxToDoLinkedResources = 50
	// ToDoApplicationName is the applicationName of the linkedResource
	// the daemon writes.
	ToDoApplicationName = "Malachi Mail"

	// maxToDoPages bounds the pages of one delta pass, maxToDoListPages
	// those of the list listing.
	maxToDoPages     = 2000
	maxToDoListPages = 50
	// maxToDoPageItems bounds the items of one page (the service sends at
	// most a few hundred), maxToDoPassItems those of one pass.
	maxToDoPageItems = 1000
	maxToDoPassItems = 2 * api.MaxTasksPerList
	// toDoPrefer asks only for full pages: To Do knows no IdType and the
	// time zone preference is left out (its effect on due dates is not
	// documented).
	toDoPrefer = `odata.maxpagesize=100`
	// toDoWriteTime is the layout of a written dateTime (in "UTC").
	toDoWriteTime = "2006-01-02T15:04:05"
)

// Graph's five task states (todoTask.status).
const (
	ToDoNotStarted      = "notStarted"
	ToDoInProgress      = "inProgress"
	ToDoCompleted       = "completed"
	ToDoWaitingOnOthers = "waitingOnOthers"
	ToDoDeferred        = "deferred"
)

var toDoStates = []string{ToDoNotStarted, ToDoInProgress, ToDoCompleted, ToDoWaitingOnOthers, ToDoDeferred}

var (
	// ErrToDoGone: the task (or its list) is no longer on the server.
	ErrToDoGone = errors.New("graph: the task is no longer on the server")
	// ErrToDoConflict: the task changed on the server since the version
	// the caller edited. errors.As with *ToDoConflictError gives the
	// server's version.
	ErrToDoConflict = errors.New("graph: the task changed on the server")
	// ErrTasksAccessDenied: the token lacks Tasks.ReadWrite (or the
	// consent was withdrawn); core asks for consent (tasksConsentRequired).
	ErrTasksAccessDenied = errors.New("graph: tasks access denied")
	// ErrTasksUnavailable: the mailbox cannot have To Do through Graph
	// (MailboxNotEnabledForRESTAPI: on premises, or no Exchange Online
	// licence); the account's tasks are "unavailable", not an error.
	ErrTasksUnavailable = errors.New("graph: tasks are unavailable for this mailbox")
	// ErrToDoResync: the stored delta link is no longer accepted.
	// DeltaTasks starts over and reports Full instead; it returns it only
	// when the service refuses the fresh full pass the same way.
	ErrToDoResync = errors.New("graph: tasks delta link expired, full resync needed")
)

// ToDoConflictError is ErrToDoConflict with the server's version.
type ToDoConflictError struct {
	Server ToDoTask
}

func (e *ToDoConflictError) Error() string { return ErrToDoConflict.Error() }

// Is makes errors.Is(err, ErrToDoConflict) true.
func (e *ToDoConflictError) Is(target error) bool { return target == ErrToDoConflict }

// ToDoList is one task list of the account.
type ToDoList struct {
	ID   string
	Name string // cleaned, ≤ api.MaxTaskListNameBytes
	// WellKnown: TaskListWellKnownDefault ("Tasks"), FlaggedEmails, or
	// none.
	WellKnown api.TaskListWellKnown
	IsOwner   bool
	IsShared  bool
	ETag      string // "" when the service sent none usable
}

// ToDoTask is one task as the service sent it, cleaned.
type ToDoTask struct {
	ID   string
	ETag string // @odata.etag, the version a write sends back
	// Title is cleaned, ≤ api.MaxTaskTitleBytes.
	Title string
	// Notes is plain text, ≤ api.MaxTaskNotesBytes; an HTML body is
	// rendered to text by the sanitiser (calendar.NotesFromHTML, as event
	// bodies are) and NotesFromHTML says so.
	Notes         string
	NotesFromHTML bool
	// Status is done for Graph's "completed", else open; GraphStatus is
	// Graph's own of the five values (notStarted when it sent another),
	// kept so that taking a task out of done restores it.
	Status      api.TaskStatus
	GraphStatus string
	CompletedAt *time.Time
	// Due is the due date ("" none).
	Due api.Date
	// RemindAt is the reminder's instant, nil when off.
	RemindAt   *time.Time
	Importance api.TaskImportance
	// Recurring: the task has a recurrence (whatever its shape);
	// Recurrence describes it when it is readable, read only.
	Recurring  bool
	Recurrence *api.Recurrence
	Created    *time.Time
	Modified   *time.Time
}

// ToDoLinkedResource is one linkedResource of a task.
type ToDoLinkedResource struct {
	ID              string
	ApplicationName string
	DisplayName     string
	// ExternalID is "" when the service's is not printable ASCII within
	// MaxToDoExternalIDBytes.
	ExternalID string
	WebURL     string
}

// ToDoPage is one page of a delta pass.
type ToDoPage struct {
	Changed []ToDoTask
	Removed []string
	// Full: the pass lists the whole list (no delta link, or one the
	// service no longer accepted): tasks it does not name are gone.
	Full bool
}

// ToDoDelta is the result of a delta pass.
type ToDoDelta struct {
	// DeltaLink resumes the next pass.
	DeltaLink string
	// Full: the pass listed the whole list (see ToDoPage.Full).
	Full bool
}

// ToDoNewTask is a task to create. Title is required.
type ToDoNewTask struct {
	Title      string
	Notes      string             // plain text; "" none
	Due        api.Date           // "" none
	RemindAt   *time.Time         // nil none
	Importance api.TaskImportance // "" normal
	// Link, when set, is written as the task's linkedResource (U10).
	Link *ToDoLink
}

// ToDoLink is the linkedResource the daemon writes with a new task: the
// subject of the message (already trimmed by the caller, ≤
// api.MaxTaskLinkSubjectBytes) and its Message-ID. No webUrl is written.
type ToDoLink struct {
	DisplayName string
	ExternalID  string
}

// ToDoPatch is a change of a task: only the fields set are sent. It has
// no status (CompleteTask / ReopenTask) and no recurrence: a recurrence
// is never written (Graph's PATCH of it is refused or silently loses the
// series' end).
type ToDoPatch struct {
	Title *string
	Notes *string // "" removes
	Due   *api.Date
	// Reminder: At nil switches the reminder off.
	Reminder   *api.TaskReminder
	Importance *api.TaskImportance
}

// IsZero reports a patch that changes nothing.
func (p ToDoPatch) IsZero() bool {
	return p.Title == nil && p.Notes == nil && p.Due == nil && p.Reminder == nil && p.Importance == nil
}

// ToDo is the To Do part of a Client. Zone is the reader's zone, used to
// round a due date the service sent as a non-midnight instant (nil =
// UTC).
type ToDo struct {
	c    *Client
	zone *time.Location
}

// NewToDo returns the To Do calls of c for a reader in zone (nil = UTC).
// Requests go through c's limiter and retry policy at PriorityLow
// (passes) and PriorityHigh (single reads and writes).
func NewToDo(c *Client, zone *time.Location) *ToDo {
	if zone == nil {
		zone = time.UTC
	}
	return &ToDo{c: c, zone: zone}
}

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

func toDoListPath(id string) string { return "me/todo/lists/" + url.PathEscape(id) }

func toDoTasksPath(listID string) string { return toDoListPath(listID) + "/tasks" }

func toDoTaskPath(listID, taskID string) string {
	return toDoTasksPath(listID) + "/" + url.PathEscape(taskID)
}

func (t *ToDo) do(ctx context.Context, r calReq) error {
	r.prefer, r.what = toDoPrefer, "tasks"
	return t.c.calDo(ctx, r)
}

func checkToDoIDs(ids ...string) error {
	for _, id := range ids {
		if !validID(id) {
			return api.NewError(api.CodeInvalidArgument, "graph: bad task or task list id")
		}
	}
	return nil
}

// fields is a JSON object read field by field: a field of the wrong type
// reads as absent instead of failing the whole item.
type fields map[string]json.RawMessage

func objectOf(raw json.RawMessage) (fields, bool) {
	var f fields
	if err := json.Unmarshal(raw, &f); err != nil || f == nil {
		return nil, false
	}
	return f, true
}

func (f fields) str(k string) string {
	var s string
	if v, ok := f[k]; ok && json.Unmarshal(v, &s) == nil {
		return s
	}
	return ""
}

func (f fields) boolean(k string) bool {
	var b bool
	if v, ok := f[k]; ok && json.Unmarshal(v, &b) == nil {
		return b
	}
	return false
}

// present reports a field that is there and not null.
func (f fields) present(k string) bool {
	v, ok := f[k]
	return ok && strings.TrimSpace(string(v)) != "null"
}

func (f fields) into(k string, out any) bool {
	v, ok := f[k]
	return ok && f.present(k) && json.Unmarshal(v, out) == nil
}

func toDoLine(s string, max int) string { return calendar.CleanLine(capString(s, 4*max), max) }

func wellKnownOf(s string) api.TaskListWellKnown {
	switch {
	case strings.EqualFold(s, "defaultList"):
		return api.TaskListWellKnownDefault
	case strings.EqualFold(s, "flaggedEmails"):
		return api.TaskListWellKnownFlaggedEmails
	}
	return api.TaskListWellKnownNone
}

// toDoListOf reads one list; false when its id is unusable.
func toDoListOf(raw json.RawMessage) (ToDoList, bool) {
	f, ok := objectOf(raw)
	if !ok || !validID(f.str("id")) {
		return ToDoList{}, false
	}
	l := ToDoList{
		ID:        f.str("id"),
		Name:      toDoLine(f.str("displayName"), api.MaxTaskListNameBytes),
		WellKnown: wellKnownOf(f.str("wellknownListName")),
		IsOwner:   f.boolean("isOwner"),
		IsShared:  f.boolean("isShared"),
	}
	if e := f.str("@odata.etag"); validID(e) {
		l.ETag = e
	}
	return l, true
}

// Lists lists the account's task lists (at most MaxToDoLists, each id
// once).
func (t *ToDo) Lists(ctx context.Context) ([]ToDoList, error) {
	var out []ToDoList
	seen := map[string]bool{}
	visited := map[string]bool{}
	next := "me/todo/lists"
	for pages := 0; next != "" && len(out) < MaxToDoLists; pages++ {
		if pages >= maxToDoListPages {
			return nil, api.NewError(api.CodeServerError, "graph: task lists over %d pages", maxToDoListPages)
		}
		if !t.c.sameOrigin(next) {
			return nil, api.NewError(api.CodeServerError, "graph: tasks link to another host")
		}
		if visited[next] {
			return nil, api.NewError(api.CodeServerError, "graph: task lists paging loops")
		}
		visited[next] = true
		var pg page[json.RawMessage]
		if err := t.do(ctx, calReq{method: http.MethodGet, url: next, out: &pg, prio: PriorityLow}); err != nil {
			return nil, toDoError(err)
		}
		if len(pg.Value) > maxToDoPageItems {
			return nil, api.NewError(api.CodeServerError, "graph: task lists page over %d items", maxToDoPageItems)
		}
		for _, raw := range pg.Value {
			l, ok := toDoListOf(raw)
			if !ok || seen[l.ID] || len(out) >= MaxToDoLists {
				continue
			}
			seen[l.ID] = true
			out = append(out, l)
		}
		next = pg.NextLink
	}
	return out, nil
}

// toDoStatus is Graph's status as one of the five (notStarted for
// anything else) and the open/done it maps to.
func toDoStatus(s string) (api.TaskStatus, string) {
	for _, k := range toDoStates {
		if strings.EqualFold(s, k) {
			if k == ToDoCompleted {
				return api.TaskDone, k
			}
			return api.TaskOpen, k
		}
	}
	return api.TaskOpen, ToDoNotStarted
}

// ReopenStatus is the status a task taken out of done gets: original
// when it is one of Graph's open states, else notStarted.
func ReopenStatus(original string) string {
	st, k := toDoStatus(original)
	if st != api.TaskOpen {
		return ToDoNotStarted
	}
	return k
}

func importanceOf(s string) api.TaskImportance {
	switch {
	case strings.EqualFold(s, "low"):
		return api.TaskImportanceLow
	case strings.EqualFold(s, "high"):
		return api.TaskImportanceHigh
	}
	return api.TaskImportanceNormal
}

// toDoDueDate reads a dueDateTime as a date: the date of its wall clock
// when that is midnight in its own zone, else the instant in zone rounded
// to the nearest midnight (To Do keeps only a day; a client writing local
// midnight may have it sent back as that instant in UTC). "" when it is
// not a date.
func toDoDueDate(v *dateTimeTimeZone, zone *time.Location) api.Date {
	wall, inst, ok := parseGraphTime(v)
	if !ok {
		return ""
	}
	if wall.Hour() == 0 && wall.Minute() == 0 && wall.Second() == 0 {
		return api.Date(wall.Format(time.DateOnly))
	}
	if zone == nil {
		zone = time.UTC
	}
	l := inst.In(zone).Add(12 * time.Hour)
	return api.Date(time.Date(l.Year(), l.Month(), l.Day(), 0, 0, 0, 0, time.UTC).Format(time.DateOnly))
}

// toDoRecurrence describes Graph's recurrence of a task (a date-based
// series, read as an all-day one); a shape recur cannot hold is Complex.
func toDoRecurrence(pr patternedRecurrence) *api.Recurrence {
	rule, err := ruleFromPattern(pr, true, time.UTC)
	if err != nil {
		return &api.Recurrence{Frequency: frequencyOfPattern(pr.Pattern.Type), Interval: max(1, min(pr.Pattern.Interval, 1000)), Complex: true}
	}
	r := recur.ToAPI(rule, time.UTC)
	return &api.Recurrence{
		Frequency: api.RecurrenceFrequency(r.Frequency), Interval: r.Interval,
		ByDay: r.ByDay, ByMonthDay: r.ByMonthDay, ByMonth: r.ByMonth,
		Until: api.Date(r.Until), Count: r.Count, WeekStart: r.WeekStart, Complex: r.Complex,
	}
}

// toDoNotes reads a task's body as plain text.
func toDoNotes(f fields) (string, bool) {
	var b itemBody
	if !f.into("body", &b) {
		return "", false
	}
	if strings.EqualFold(strings.TrimSpace(b.ContentType), "html") {
		text := calendar.NotesFromHTML(capString(b.Content, 4*api.MaxTaskNotesBytes))
		return calendar.CleanBlock(text, api.MaxTaskNotesBytes), true
	}
	return calendar.CleanBlock(capString(b.Content, 4*api.MaxTaskNotesBytes), api.MaxTaskNotesBytes), false
}

// toDoTaskOf reads one task; false when its id is unusable.
func toDoTaskOf(f fields, zone *time.Location) (ToDoTask, bool) {
	if !validID(f.str("id")) {
		return ToDoTask{}, false
	}
	t := ToDoTask{ID: f.str("id")}
	if e := f.str("@odata.etag"); validID(e) {
		t.ETag = e
	}
	t.Title = toDoLine(f.str("title"), api.MaxTaskTitleBytes)
	t.Notes, t.NotesFromHTML = toDoNotes(f)
	t.Status, t.GraphStatus = toDoStatus(f.str("status"))
	var dt dateTimeTimeZone
	if t.Status == api.TaskDone && f.into("completedDateTime", &dt) {
		if _, inst, ok := parseGraphTime(&dt); ok {
			t.CompletedAt = &inst
		}
	}
	dt = dateTimeTimeZone{}
	if f.into("dueDateTime", &dt) {
		t.Due = toDoDueDate(&dt, zone)
	}
	dt = dateTimeTimeZone{}
	if f.boolean("isReminderOn") && f.into("reminderDateTime", &dt) {
		if _, inst, ok := parseGraphTime(&dt); ok {
			t.RemindAt = &inst
		}
	}
	t.Importance = importanceOf(f.str("importance"))
	if f.present("recurrence") {
		t.Recurring = true
		var pr patternedRecurrence
		if f.into("recurrence", &pr) {
			t.Recurrence = toDoRecurrence(pr)
		} else {
			t.Recurrence = &api.Recurrence{Frequency: api.FrequencyDaily, Interval: 1, Complex: true}
		}
	}
	if s := parseStamp(f.str("createdDateTime")); !s.IsZero() {
		t.Created = &s
	}
	if s := parseStamp(f.str("lastModifiedDateTime")); !s.IsZero() {
		t.Modified = &s
	}
	return t, true
}

// ParseToDoTask reads a task's JSON as the service sends it, cleaned as
// on reading (zone as NewToDo's); an unusable item is serverError.
func ParseToDoTask(raw []byte, zone *time.Location) (ToDoTask, error) {
	if zone == nil {
		zone = time.UTC
	}
	f, ok := objectOf(raw)
	if !ok {
		return ToDoTask{}, api.NewError(api.CodeServerError, "graph: malformed task")
	}
	t, ok := toDoTaskOf(f, zone)
	if !ok {
		return ToDoTask{}, api.NewError(api.CodeServerError, "graph: task without a usable id")
	}
	return t, nil
}

// toDoResync reports a delta failure that asks for a full listing: 410,
// a sync-state code in any case, a resync code, or (only for a stored
// link) a 400 on it.
func toDoResync(err error, stored bool) bool {
	se, ok := statusOf(err)
	if !ok {
		return false
	}
	code := strings.ToLower(se.Code)
	return se.Status == http.StatusGone || strings.HasPrefix(code, "syncstate") || strings.Contains(code, "resync") ||
		(stored && se.Status == http.StatusBadRequest)
}

// DeltaTasks runs one delta pass over a list's tasks, resumed from
// deltaLink ("" = a full listing). Each page goes to fn as it arrives. A
// delta link the service no longer accepts starts over once from
// scratch; that pass and its pages say Full. A link to another host, a
// page linking back to one already walked, and more than the page and
// item bounds are serverError.
func (t *ToDo) DeltaTasks(ctx context.Context, listID, deltaLink string, fn func(ToDoPage) error) (ToDoDelta, error) {
	if err := checkToDoIDs(listID); err != nil {
		return ToDoDelta{}, err
	}
	d, err := t.deltaTasks(ctx, listID, deltaLink, fn)
	if err != nil && deltaLink != "" && errors.Is(err, ErrToDoResync) {
		d, err = t.deltaTasks(ctx, listID, "", fn)
	}
	return d, err
}

func (t *ToDo) deltaTasks(ctx context.Context, listID, deltaLink string, fn func(ToDoPage) error) (ToDoDelta, error) {
	full := deltaLink == ""
	next := deltaLink
	if full {
		next = toDoTasksPath(listID) + "/delta"
	}
	visited := map[string]bool{}
	items := 0
	for n := 0; ; n++ {
		if n >= maxToDoPages {
			return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks delta over %d pages", maxToDoPages)
		}
		if !t.c.sameOrigin(next) {
			return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks link to another host")
		}
		if visited[next] {
			return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks delta paging loops")
		}
		visited[next] = true
		var pg page[json.RawMessage]
		if err := t.do(ctx, calReq{method: http.MethodGet, url: next, out: &pg, prio: PriorityLow}); err != nil {
			if toDoResync(err, n == 0 && !full) {
				return ToDoDelta{}, fmt.Errorf("%w: %s", ErrToDoResync, transport.CleanMessage(err.Error()))
			}
			return ToDoDelta{}, toDoError(err)
		}
		if len(pg.Value) > maxToDoPageItems {
			return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks delta page over %d items", maxToDoPageItems)
		}
		if items += len(pg.Value); items > maxToDoPassItems {
			return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks delta over %d items", maxToDoPassItems)
		}
		if err := fn(t.pageOf(pg.Value, full)); err != nil {
			return ToDoDelta{}, err
		}
		if pg.DeltaLink != "" {
			if !t.c.sameOrigin(pg.DeltaLink) {
				return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks link to another host")
			}
			return ToDoDelta{DeltaLink: pg.DeltaLink, Full: full}, nil
		}
		if pg.NextLink == "" {
			return ToDoDelta{}, api.NewError(api.CodeServerError, "graph: tasks delta ended without a delta link")
		}
		next = pg.NextLink
	}
}

// pageOf reads one page's items in order: the last word on an id wins,
// so a page never names an id both changed and removed, nor twice.
func (t *ToDo) pageOf(values []json.RawMessage, full bool) ToDoPage {
	type entry struct {
		task    *ToDoTask
		removed bool
	}
	var order []string
	last := map[string]entry{}
	put := func(id string, e entry) {
		if _, ok := last[id]; !ok {
			order = append(order, id)
		}
		last[id] = e
	}
	for _, raw := range values {
		f, ok := objectOf(raw)
		if !ok {
			continue
		}
		id := f.str("id")
		if !validID(id) {
			continue
		}
		if f.present("@removed") {
			put(id, entry{removed: true})
			continue
		}
		if task, ok := toDoTaskOf(f, t.zone); ok {
			put(id, entry{task: &task})
		}
	}
	p := ToDoPage{Full: full}
	for _, id := range order {
		if e := last[id]; e.removed {
			p.Removed = append(p.Removed, id)
		} else {
			p.Changed = append(p.Changed, *e.task)
		}
	}
	return p
}

// GetTask fetches one task; 404 is ErrToDoGone.
func (t *ToDo) GetTask(ctx context.Context, listID, taskID string) (ToDoTask, error) {
	return t.getTask(ctx, listID, taskID, PriorityHigh)
}

func (t *ToDo) getTask(ctx context.Context, listID, taskID string, prio Priority) (ToDoTask, error) {
	if err := checkToDoIDs(listID, taskID); err != nil {
		return ToDoTask{}, err
	}
	var raw json.RawMessage
	if err := t.do(ctx, calReq{method: http.MethodGet, url: toDoTaskPath(listID, taskID), out: &raw, prio: prio}); err != nil {
		return ToDoTask{}, toDoError(err)
	}
	return ParseToDoTask(raw, t.zone)
}

// LinkedResources reads a task's linked resources (at most
// MaxToDoLinkedResources), for pairing a moved task again by its
// externalId (U10).
func (t *ToDo) LinkedResources(ctx context.Context, listID, taskID string) ([]ToDoLinkedResource, error) {
	if err := checkToDoIDs(listID, taskID); err != nil {
		return nil, err
	}
	var out []ToDoLinkedResource
	visited := map[string]bool{}
	next := toDoTaskPath(listID, taskID) + "/linkedResources"
	for pages := 0; next != "" && len(out) < MaxToDoLinkedResources; pages++ {
		if pages >= 5 || visited[next] || !t.c.sameOrigin(next) {
			return nil, api.NewError(api.CodeServerError, "graph: unusable linked resources paging")
		}
		visited[next] = true
		var pg page[json.RawMessage]
		if err := t.do(ctx, calReq{method: http.MethodGet, url: next, out: &pg, prio: PriorityLow}); err != nil {
			return nil, toDoError(err)
		}
		for _, raw := range pg.Value {
			f, ok := objectOf(raw)
			if !ok || len(out) >= MaxToDoLinkedResources {
				continue
			}
			lr := ToDoLinkedResource{
				ApplicationName: toDoLine(f.str("applicationName"), api.MaxTaskListNameBytes),
				DisplayName:     toDoLine(f.str("displayName"), api.MaxTaskLinkSubjectBytes),
			}
			if id := f.str("id"); validID(id) {
				lr.ID = id
			}
			if x := f.str("externalId"); validExternalID(x) {
				lr.ExternalID = x
			}
			if u, ok := calendar.SafeLink(f.str("webUrl")); ok {
				lr.WebURL = u
			}
			out = append(out, lr)
		}
		next = pg.NextLink
	}
	return out, nil
}

// validExternalID: a Message-ID the daemon may write or match on.
func validExternalID(s string) bool {
	if s == "" || len(s) > MaxToDoExternalIDBytes {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < 0x21 || s[i] > 0x7e {
			return false
		}
	}
	return true
}

// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

// toDoWriteKeys are the only keys a write sends: never "recurrence".
var toDoWriteKeys = map[string]bool{
	"title": true, "body": true, "dueDateTime": true, "reminderDateTime": true, "isReminderOn": true,
	"importance": true, "status": true, "linkedResources": true,
}

// NotesHTML is plain text as the html body To Do is written with: each
// line escaped, lines joined by <br>.
func NotesHTML(text string) string {
	lines := strings.Split(text, "\n")
	for i, l := range lines {
		lines[i] = htmlEscape(l)
	}
	return strings.Join(lines, "<br>")
}

func htmlEscape(s string) string {
	return strings.NewReplacer("&", "&amp;", "<", "&lt;", ">", "&gt;", `"`, "&quot;", "'", "&#39;").Replace(s)
}

// checkToDoText refuses text a write must not send: not UTF-8 or over
// max bytes (never cut).
func checkToDoText(name, s string, max int) error {
	if !utf8.ValidString(s) {
		return api.NewError(api.CodeInvalidArgument, "graph: task %s is not UTF-8", name)
	}
	if len(s) > max {
		return api.NewError(api.CodeInvalidArgument, "graph: task %s over %d bytes", name, max)
	}
	return nil
}

func checkTitle(s string) (string, error) {
	if err := checkToDoText("title", s, api.MaxTaskTitleBytes); err != nil {
		return "", err
	}
	s = calendar.CleanLine(s, api.MaxTaskTitleBytes)
	if s == "" {
		return "", api.NewError(api.CodeInvalidArgument, "graph: a task needs a title")
	}
	return s, nil
}

func checkNotes(s string) (string, error) {
	if err := checkToDoText("notes", s, api.MaxTaskNotesBytes); err != nil {
		return "", err
	}
	return calendar.CleanBlock(s, api.MaxTaskNotesBytes), nil
}

func checkDue(d api.Date) error {
	if d == "" {
		return nil
	}
	t, err := time.ParseInLocation(time.DateOnly, string(d), time.UTC)
	if err != nil || t.Format(time.DateOnly) != string(d) || t.Year() < recur.MinYear || t.Year() > recur.MaxUntilYear {
		return api.NewError(api.CodeInvalidArgument, "graph: task due date is not a date")
	}
	return nil
}

func checkImportance(i api.TaskImportance) error {
	switch i {
	case api.TaskImportanceLow, api.TaskImportanceNormal, api.TaskImportanceHigh:
		return nil
	}
	return api.NewError(api.CodeInvalidArgument, "graph: unknown task importance")
}

func checkReminder(at *time.Time) error {
	if at != nil && (at.IsZero() || at.Year() < recur.MinYear || at.Year() > recur.MaxUntilYear) {
		return api.NewError(api.CodeInvalidArgument, "graph: bad task reminder")
	}
	return nil
}

// dueWire is a due date as written: midnight UTC of the date, or null.
func dueWire(d api.Date) any {
	if d == "" {
		return nil
	}
	return map[string]string{"dateTime": string(d) + "T00:00:00", "timeZone": "UTC"}
}

func remindWire(body map[string]any, at *time.Time) {
	if at == nil {
		body["isReminderOn"] = false
		return
	}
	body["reminderDateTime"] = map[string]string{"dateTime": at.UTC().Format(toDoWriteTime), "timeZone": "UTC"}
	body["isReminderOn"] = true
}

func notesWire(text string) map[string]string {
	return map[string]string{"content": NotesHTML(text), "contentType": "html"}
}

// sendable refuses a body with a key outside toDoWriteKeys (a guard: the
// recurrence must never be written).
func sendable(body map[string]any) error {
	for k := range body {
		if !toDoWriteKeys[k] {
			return api.NewError(api.CodeInternalError, "graph: task write with field %q", k)
		}
	}
	return nil
}

// ToDoPatchBody is the JSON body of p, checked and cleaned (exported for
// the provider's tests; UpdateTask builds it the same way).
func ToDoPatchBody(p ToDoPatch) (map[string]any, error) {
	body := map[string]any{}
	if p.Title != nil {
		s, err := checkTitle(*p.Title)
		if err != nil {
			return nil, err
		}
		body["title"] = s
	}
	if p.Notes != nil {
		s, err := checkNotes(*p.Notes)
		if err != nil {
			return nil, err
		}
		body["body"] = notesWire(s)
	}
	if p.Due != nil {
		if err := checkDue(*p.Due); err != nil {
			return nil, err
		}
		body["dueDateTime"] = dueWire(*p.Due)
	}
	if p.Reminder != nil {
		if err := checkReminder(p.Reminder.At); err != nil {
			return nil, err
		}
		remindWire(body, p.Reminder.At)
	}
	if p.Importance != nil {
		if err := checkImportance(*p.Importance); err != nil {
			return nil, err
		}
		body["importance"] = string(*p.Importance)
	}
	return body, sendable(body)
}

// CreateTask creates a task in a list and returns it as the service
// stored it.
func (t *ToDo) CreateTask(ctx context.Context, listID string, n ToDoNewTask) (ToDoTask, error) {
	if err := checkToDoIDs(listID); err != nil {
		return ToDoTask{}, err
	}
	title, err := checkTitle(n.Title)
	if err != nil {
		return ToDoTask{}, err
	}
	body := map[string]any{"title": title}
	if n.Notes != "" {
		notes, err := checkNotes(n.Notes)
		if err != nil {
			return ToDoTask{}, err
		}
		if notes != "" {
			body["body"] = notesWire(notes)
		}
	}
	if n.Due != "" {
		if err := checkDue(n.Due); err != nil {
			return ToDoTask{}, err
		}
		body["dueDateTime"] = dueWire(n.Due)
	}
	if n.RemindAt != nil {
		if err := checkReminder(n.RemindAt); err != nil {
			return ToDoTask{}, err
		}
		remindWire(body, n.RemindAt)
	}
	if n.Importance != "" {
		if err := checkImportance(n.Importance); err != nil {
			return ToDoTask{}, err
		}
		body["importance"] = string(n.Importance)
	}
	if n.Link != nil {
		lr, err := linkWire(*n.Link)
		if err != nil {
			return ToDoTask{}, err
		}
		body["linkedResources"] = []map[string]string{lr}
	}
	if err := sendable(body); err != nil {
		return ToDoTask{}, err
	}
	var raw json.RawMessage
	if err := t.do(ctx, calReq{method: http.MethodPost, url: toDoTasksPath(listID), body: body, out: &raw, prio: PriorityHigh}); err != nil {
		return ToDoTask{}, toDoError(err)
	}
	return ParseToDoTask(raw, t.zone)
}

func linkWire(l ToDoLink) (map[string]string, error) {
	if err := checkToDoText("link name", l.DisplayName, api.MaxTaskLinkSubjectBytes); err != nil {
		return nil, err
	}
	if !validExternalID(l.ExternalID) {
		return nil, api.NewError(api.CodeInvalidArgument, "graph: bad task link Message-ID")
	}
	return map[string]string{
		"applicationName": ToDoApplicationName,
		"displayName":     calendar.CleanLine(l.DisplayName, api.MaxTaskLinkSubjectBytes),
		"externalId":      l.ExternalID,
	}, nil
}

// checkTaskVersion fetches the task and compares its @odata.etag with the
// one the caller edited (To Do does not document If-Match, so the
// comparison is the guard; If-Match is sent as well). "" skips it.
func (t *ToDo) checkTaskVersion(ctx context.Context, listID, taskID, etag string) error {
	if err := checkToDoIDs(listID, taskID); err != nil {
		return err
	}
	if etag == "" {
		return nil
	}
	if !validID(etag) {
		return api.NewError(api.CodeInvalidArgument, "graph: bad task version")
	}
	cur, err := t.GetTask(ctx, listID, taskID)
	if err != nil {
		return err
	}
	if cur.ETag != etag {
		return &ToDoConflictError{Server: cur}
	}
	return nil
}

// conflictOf is the conflict after a refused precondition, with the
// server's version (ErrToDoGone when it no longer exists).
func (t *ToDo) conflictOf(ctx context.Context, listID, taskID string) error {
	cur, err := t.GetTask(ctx, listID, taskID)
	if err != nil {
		return err
	}
	return &ToDoConflictError{Server: cur}
}

// patch sends body to the task at version etag, guarded (see
// UpdateTask).
func (t *ToDo) patch(ctx context.Context, listID, taskID, etag string, body map[string]any) (ToDoTask, error) {
	if err := sendable(body); err != nil {
		return ToDoTask{}, err
	}
	if err := t.checkTaskVersion(ctx, listID, taskID, etag); err != nil {
		return ToDoTask{}, err
	}
	if len(body) == 0 {
		return t.GetTask(ctx, listID, taskID)
	}
	var raw json.RawMessage
	err := t.do(ctx, calReq{method: http.MethodPatch, url: toDoTaskPath(listID, taskID), body: body, ifMatch: etag, out: &raw, prio: PriorityHigh})
	if err != nil {
		if isPrecondition(err) {
			return ToDoTask{}, t.conflictOf(ctx, listID, taskID)
		}
		return ToDoTask{}, toDoError(err)
	}
	task, perr := ParseToDoTask(raw, t.zone)
	if perr != nil {
		// A 200/204 without the task: read it.
		return t.GetTask(ctx, listID, taskID)
	}
	return task, nil
}

// UpdateTask applies p (only its set fields) to the task at version etag.
// The task is read first: another @odata.etag is a *ToDoConflictError
// with the server's version; the PATCH carries If-Match: etag and a 412
// is the same conflict. 404 is ErrToDoGone. An empty patch changes
// nothing and returns the current task. etag "" skips the guard.
func (t *ToDo) UpdateTask(ctx context.Context, listID, taskID, etag string, p ToDoPatch) (ToDoTask, error) {
	body, err := ToDoPatchBody(p)
	if err != nil {
		return ToDoTask{}, err
	}
	return t.patch(ctx, listID, taskID, etag, body)
}

// CompleteTask marks the task done (status completed only; the service
// sets completedDateTime), guarded as UpdateTask is; etag "" (a "Done"
// from a notification) writes without the guard.
func (t *ToDo) CompleteTask(ctx context.Context, listID, taskID, etag string) (ToDoTask, error) {
	return t.patch(ctx, listID, taskID, etag, map[string]any{"status": ToDoCompleted})
}

// ReopenTask takes the task out of done, back to original (the
// GraphStatus it had; notStarted when that is not an open state),
// guarded as CompleteTask is.
func (t *ToDo) ReopenTask(ctx context.Context, listID, taskID, etag, original string) (ToDoTask, error) {
	return t.patch(ctx, listID, taskID, etag, map[string]any{"status": ReopenStatus(original)})
}

// DeleteTask deletes the task at version etag, guarded as UpdateTask is.
// A task already gone is ErrToDoGone.
func (t *ToDo) DeleteTask(ctx context.Context, listID, taskID, etag string) error {
	if err := t.checkTaskVersion(ctx, listID, taskID, etag); err != nil {
		return err
	}
	err := t.do(ctx, calReq{method: http.MethodDelete, url: toDoTaskPath(listID, taskID), ifMatch: etag, prio: PriorityHigh})
	if err != nil {
		if isPrecondition(err) {
			return t.conflictOf(ctx, listID, taskID)
		}
		return toDoError(err)
	}
	return nil
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

// isTasksUnavailable reports a mailbox To Do cannot reach through Graph
// (whatever the status the service sends it with).
func isTasksUnavailable(err error) bool {
	se, ok := statusOf(err)
	if !ok {
		return false
	}
	code := strings.ToLower(se.Code)
	return strings.Contains(code, "mailboxnotenabledforrestapi") || strings.Contains(code, "mailboxnotsupportedforrestapi")
}

// isTasksAccessDenied reports a 403 for a token without Tasks.ReadWrite.
func isTasksAccessDenied(err error) bool {
	if isAccessDenied(err) {
		return true
	}
	se, ok := statusOf(err)
	return ok && se.Status == http.StatusForbidden && strings.EqualFold(se.Code, "ErrorInsufficientPermissionsInAccessToken")
}

// toDoError maps a failure: cancelled; the mailbox without To Do
// (ErrTasksUnavailable); access denied (ErrTasksAccessDenied); a missing
// task or list (ErrToDoGone); a refused request (invalidArgument); else
// ToAPIError (401 authRequired, 429/503 after the client's own retries
// serverTimeout).
func toDoError(err error) error {
	if err == nil {
		return nil
	}
	if errors.Is(err, context.Canceled) {
		return api.NewError(api.CodeCancelled, "cancelled")
	}
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae
	}
	msg := transport.CleanMessage(err.Error())
	switch {
	case isTasksUnavailable(err):
		return fmt.Errorf("%w: %s", ErrTasksUnavailable, msg)
	case isTasksAccessDenied(err):
		return fmt.Errorf("%w: %s", ErrTasksAccessDenied, msg)
	case isItemGone(err):
		return fmt.Errorf("%w: %s", ErrToDoGone, msg)
	}
	if se, ok := statusOf(err); ok && se.Status == http.StatusBadRequest {
		return api.NewError(api.CodeInvalidArgument, "graph: %s", msg)
	}
	return ToAPIError(err)
}
