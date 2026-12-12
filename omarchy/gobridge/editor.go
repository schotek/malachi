// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bufio"
	"net/url"
	"os"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/calendardata"
	"github.com/schotek/malachi/ui/internal/recipients"
)

// The New Event / Edit Event window (ui/internal/window/event_editor.go,
// event_editor_popovers.go, event_editor_availability.go,
// event_editor_except.go) without its widgets: one
// calendarctl.EventEditorController at a time, made for the calendar
// controller's New Event (OnNewEvent) or the detail's Edit, and kept until
// it closes (saved, deleted, discarded, closed without changes). Asking
// for another editor while one is open closes that one first, through its
// own close question when it has changes; an edit of the event already
// being edited raises it (the event "editorRaise"). Its state is the event
// "editorState" (EditorState); each control is an action below. Nothing
// is stored before Save.

// The editor's px metrics (event_editor_availability.go) and the time
// fields' steps (event_editor.blp's adjustments).
const (
	availabilityAxisStart  = 8
	availabilityAxisEnd    = 18
	availabilityRowHeight  = 20
	availabilityAxisHeight = 16
	availabilityNameWidth  = 120
	editorLabelWidth       = 110

	hourStep   = 1
	minuteStep = 5
	minutePage = 15
)

// EditorState is the editor (eventEditor.render). Open false: no editor
// (nothing else is set).
type EditorState struct {
	Open bool `json:"open"`
	// Serial is new for every editor opened: the window writes Title,
	// Location and Notes into its fields only when it changes (the GTK
	// window sets them once; what is typed comes back as actions).
	Serial      int    `json:"serial"`
	WindowTitle string `json:"windowTitle"`
	Editing     bool   `json:"editing"`
	// Scope is the series scope of Edit ("this", "thisAndFuture", "all";
	// "" for New Event).
	Scope   string            `json:"scope"`
	Labels  map[string]string `json:"labels"`
	Texts   EditorTexts       `json:"texts"`
	Metrics EditorMetrics     `json:"metrics"`

	Title           string         `json:"title"`
	Calendar        string         `json:"calendar"`
	Calendars       []EditorChoice `json:"calendars"`
	CalendarEnabled bool           `json:"calendarEnabled"`
	AllDay          bool           `json:"allDay"`
	Start           EditorTime     `json:"start"`
	End             EditorTime     `json:"end"`
	// ShowTimes: the hour and minute fields and the zone link (not all
	// day).
	ShowTimes bool   `json:"showTimes"`
	Zone      string `json:"zone"`
	ZoneLink  string `json:"zoneLink"`

	Repeat       string             `json:"repeat"`
	Repeats      []EditorChoice     `json:"repeats"`
	CustomRepeat *CustomRepeatState `json:"customRepeat"`
	Excluded     []ExcludedDay      `json:"excluded"`

	Location        string           `json:"location"`
	Video           VideoState       `json:"video"`
	Attendees       []AttendeeToken  `json:"attendees"`
	AttendeePending string           `json:"attendeePending"`
	Availability    AvailabilityView `json:"availability"`

	Alert  int           `json:"alert"`
	Alerts []AlertChoice `json:"alerts"`
	Notes  string        `json:"notes"`

	Attachments []EditorAttachment `json:"attachments"`
	CanAttach   bool               `json:"canAttach"`

	Problems   []EditorProblem `json:"problems"`
	Errors     []string        `json:"errors"`
	Conflict   bool            `json:"conflict"`
	ShowReload bool            `json:"showReload"`

	Footer         []string `json:"footer"`
	PrimaryLabel   string   `json:"primaryLabel"`
	Saving         bool     `json:"saving"`
	Dirty          bool     `json:"dirty"`
	CanSave        bool     `json:"canSave"`
	SaveKeyAllowed bool     `json:"saveKeyAllowed"`
	DeleteTitle    string   `json:"deleteTitle"`
	CanDelete      bool     `json:"canDelete"`
	FindFreeSlot   bool     `json:"findFreeSlot"`
	FreeSlot       string   `json:"freeSlot"`
	Asking         bool     `json:"asking"`
}

// EditorTexts are the editor's fixed texts.
type EditorTexts struct {
	TitlePlaceholder string `json:"titlePlaceholder"`
	Cancel           string `json:"cancel"`
	Attach           string `json:"attach"`
	NextFreeSlot     string `json:"nextFreeSlot"`
	Reload           string `json:"reload"`
	ZoneSearch       string `json:"zoneSearch"`
	AddVideoCall     string `json:"addVideoCall"`
	PasteLink        string `json:"pasteLink"`
	Remove           string `json:"remove"`
	Done             string `json:"done"`
	ExcludedLabel    string `json:"excludedLabel"`
	Unknown          string `json:"unknown"`
}

// EditorMetrics are the form's and the availability's px.
type EditorMetrics struct {
	LabelWidth             int `json:"labelWidth"`
	AvailabilityNameWidth  int `json:"availabilityNameWidth"`
	AvailabilityRowHeight  int `json:"availabilityRowHeight"`
	AvailabilityAxisHeight int `json:"availabilityAxisHeight"`
	HourStep               int `json:"hourStep"`
	MinuteStep             int `json:"minuteStep"`
	MinutePage             int `json:"minutePage"`
}

// EditorChoice is a choice of a popup: its id and title (a calendar's
// with its colour).
type EditorChoice struct {
	ID    string `json:"id"`
	Title string `json:"title"`
	Color string `json:"color,omitempty"`
}

// EditorTime is a date button and, when timed, its hour and minute: the
// end of an all-day event is its last day.
type EditorTime struct {
	Date     string `json:"date"`
	DateText string `json:"dateText"`
	Hour     int    `json:"hour"`
	Minute   int    `json:"minute"`
}

// CustomRepeatState is the Custom… popover open (showCustomRepeat), its
// draft: Every [interval] [unit], the days of a weekly rule.
type CustomRepeatState struct {
	Every       string         `json:"every"`
	Interval    int            `json:"interval"`
	MaxInterval int            `json:"maxInterval"`
	Frequency   string         `json:"frequency"`
	Frequencies []EditorChoice `json:"frequencies"`
	Days        []CustomDay    `json:"days"`
	ShowDays    bool           `json:"showDays"`
	Done        string         `json:"done"`
}

// CustomDay is a day's check box of a weekly rule, from Monday.
type CustomDay struct {
	Code  string `json:"code"`
	Title string `json:"title"`
	On    bool   `json:"on"`
}

// ExcludedDay is a left-out day of the row Except.
type ExcludedDay struct {
	Date  string `json:"date"`
	Title string `json:"title"`
}

// VideoState is Add Video Call ▾ (renderVideo).
type VideoState struct {
	// Title is the button's: Add Video Call, the provider or the link's
	// host; Tooltip the link.
	Title   string `json:"title"`
	Tooltip string `json:"tooltip"`
	// Mode is "none", "create" or "link"; URL the link (Paste Link…'s
	// prefill).
	Mode      string         `json:"mode"`
	URL       string         `json:"url"`
	Providers []EditorChoice `json:"providers"`
}

// AttendeeToken is a badge of the attendee field.
type AttendeeToken struct {
	Index   int    `json:"index"`
	Label   string `json:"label"`
	Tooltip string `json:"tooltip"`
	Valid   bool   `json:"valid"`
}

// AvailabilityView is the availability rows (drawAvailability): an axis
// from 8 to 18 o'clock; every x is a fraction 0–1 of the bar's width
// (which starts after availabilityNameWidth).
type AvailabilityView struct {
	Shown   bool              `json:"shown"`
	Pending bool              `json:"pending"`
	Label   string            `json:"label"`
	Hours   []AxisHour        `json:"hours"`
	From    float64           `json:"from"`
	To      float64           `json:"to"`
	Rows    []AvailabilityRow `json:"rows"`
	Summary []string          `json:"summary"`
}

// AxisHour is an hour's line; Text its label ("" every other hour).
type AxisHour struct {
	At   float64 `json:"at"`
	Text string  `json:"text"`
}

// AvailabilityRow is a person's row; Known false shows Texts.Unknown.
type AvailabilityRow struct {
	Label   string     `json:"label"`
	Address string     `json:"address"`
	Known   bool       `json:"known"`
	Busy    []BusySpan `json:"busy"`
}

// BusySpan is a busy span on the axis; tentative drawn lighter.
type BusySpan struct {
	From      float64 `json:"from"`
	To        float64 `json:"to"`
	Tentative bool    `json:"tentative"`
}

// AlertChoice is an Alert popup's choice.
type AlertChoice struct {
	Minutes int    `json:"minutes"`
	Title   string `json:"title"`
}

// EditorAttachment is an attachment's tile.
type EditorAttachment struct {
	ID          string `json:"id"`
	Filename    string `json:"filename"`
	ContentType string `json:"contentType"`
	Size        int64  `json:"size"`
}

// EditorProblem is a problem of the last Save: its kind (problemNames) and
// sentence.
type EditorProblem struct {
	Kind string `json:"kind"`
	Text string `json:"text"`
}

// editorSession is the editor open.
type editorSession struct {
	ctl    *calendarctl.EventEditorController
	serial int
	// custom is the Custom… popover's draft (nil: closed).
	custom *customDraft
	asking int
	// saved hears the event once the editor saved it (openProposedEvent:
	// the board links its deadline's event), nil for any other editor.
	saved func(api.Event)
}

// customDraft is the Custom… popover's values.
type customDraft struct {
	frequency api.RecurrenceFrequency
	interval  int
	days      []time.Weekday
}

// customFrequencies are the Custom… popover's units.
var customFrequencies = []api.RecurrenceFrequency{api.FrequencyDaily, api.FrequencyWeekly, api.FrequencyMonthly,
	api.FrequencyYearly}

// newEvent is New Event with the controller's defaults (openEventEditor).
func (b *Bridge) newEvent(d calendar.Defaults) {
	b.replaceEditor(func() *calendarctl.EventEditorController {
		return calendarctl.NewEventEditor(b.Source(), b.options(), &d, "")
	})
}

// openProposedEvent is New Event filled with ev in calendarID ("" the
// editor's own choice) (Window.openProposedEventWith): the form counts as
// changed, and nothing is created before Save; saved hears the event
// created (the board's Add to Calendar… links it to its case).
func (b *Bridge) openProposedEvent(ev api.EventInput, calendarID api.CalendarID, saved func(api.Event)) {
	b.replaceEditor(func() *calendarctl.EventEditorController {
		b.nextSaved = saved
		return calendarctl.NewEventEditorFrom(b.Source(), b.options(), ev, calendarID)
	})
}

// editEvent is Edit Event of e with scope (editEvent): an editor of e
// already open is raised instead.
func (b *Bridge) editEvent(e api.Event, scope api.EditScope, findFreeSlot bool) {
	if s := b.editor; s != nil && editorEdits(s.ctl, e, scope) {
		b.emit(eventEditorRaise, struct{}{})
		if findFreeSlot {
			s.ctl.NextFreeSlot()
		}
		return
	}
	b.replaceEditor(func() *calendarctl.EventEditorController {
		return calendarctl.EditEventEditor(b.Source(), b.options(), e, scope, findFreeSlot)
	})
}

// editorEdits reports that ctl edits e with scope.
func editorEdits(ctl *calendarctl.EventEditorController, e api.Event, scope api.EditScope) bool {
	ev, s, ok := ctl.Editing()
	return ok && ev.EventID != "" && ev.EventID == e.EventID && s == scope &&
		(scope == api.EditScopeAll || ev.RecurrenceID == e.RecurrenceID)
}

// replaceEditor opens the editor build makes; one open closes first (with
// its question when it has changes), a Cancel keeps it.
func (b *Bridge) replaceEditor(build func() *calendarctl.EventEditorController) {
	old := b.editor
	if old == nil {
		b.startEditor(build())
		return
	}
	old.ctl.Close(func(mayClose bool) {
		if mayClose && b.editor == nil {
			b.startEditor(build())
		}
	})
}

// startEditor shows ctl (newEventEditor, present).
func (b *Bridge) startEditor(ctl *calendarctl.EventEditorController) {
	b.editorSerial++
	s := &editorSession{ctl: ctl, serial: b.editorSerial, saved: b.nextSaved}
	b.nextSaved = nil
	b.editor = s
	b.wireEditor(s)
	if !b.timeZonesSent {
		b.timeZonesSent = true
		b.emit(eventTimeZones, zonesEvent{Zones: timeZoneNames()})
	}
	b.editorChanged()
	ctl.Start()
}

// closeEditor closes the editor open, if any, and withdraws its
// questions (closeUnasked, teardown).
func (b *Bridge) closeEditor() {
	s := b.editor
	if s == nil {
		return
	}
	b.editor = nil
	s.ctl.OnChange = nil
	s.ctl.Stop()
	b.withdraw(ownerEditor)
	b.editorChanged()
}

// wireEditor connects the controller's callbacks (wireController).
func (b *Bridge) wireEditor(s *editorSession) {
	c := s.ctl
	mine := func() bool { return b.editor == s }
	c.OnChange = func() {
		if mine() {
			b.editorChanged()
		}
	}
	closeIt := func() {
		if mine() {
			b.closeEditor()
		}
	}
	c.OnSaved = func(e api.Event) {
		closeIt()
		if s.saved != nil {
			s.saved(e)
		}
	}
	c.OnClose = closeIt
	c.OnReload = func(fresh api.Event, scope api.EditScope) {
		if !mine() {
			return
		}
		b.closeEditor()
		b.startEditor(calendarctl.EditEventEditor(b.Source(), b.options(), fresh, scope, false))
	}
	c.OnError = func(string) {}
	asked := func(ask func(calendar.Question, func(calendarctl.Answer))) func(calendar.Question, func(calendarctl.Answer)) {
		return func(q calendar.Question, answer func(calendarctl.Answer)) {
			s.asking++
			b.editorChanged()
			ask(q, func(a calendarctl.Answer) {
				s.asking = max(0, s.asking-1)
				answer(a)
				b.editorChanged()
			})
		}
	}
	c.OnQuestion = asked(b.editorCloseQuestion)
	c.OnDeleteQuestion = asked(b.editorDeleteQuestion)
	c.ConfirmDelete = b.confirmDelete
}

// editorChanged publishes the editor's state in the next drain.
func (b *Bridge) editorChanged() {
	b.schedule(&b.editorOut, eventEditorState, func() any { return b.EditorState() })
}

// editorAction runs an editor action; ok false when name is none.
func (b *Bridge) editorAction(name string, a Args) (taken, ok bool) {
	if !strings.HasPrefix(name, "editor") {
		return false, false
	}
	s := b.editor
	if s == nil {
		return false, true
	}
	c := s.ctl
	in, z := c.Input(), c.Zone()
	switch name {
	case "editorSetTitle":
		c.SetTitle(a.Text)
	case "editorSetLocation":
		c.SetLocation(a.Text)
	case "editorSetNotes":
		c.SetNotes(a.Text)
	case "editorSetCalendar":
		c.SetCalendar(api.CalendarID(a.Calendar))
	case "editorSetAllDay":
		c.SetAllDay(a.On)
	case "editorSetStartDate", "editorSetEndDate":
		// A day of a date popover (dayPicked).
		d, err := time.ParseInLocation(time.DateOnly, a.Date, z)
		if err != nil {
			return false, true
		}
		y, m, day := d.Date()
		switch {
		case name == "editorSetStartDate":
			st := in.Start.In(z)
			h, mi := st.Hour(), st.Minute()
			if in.AllDay {
				h, mi = 0, 0
			}
			c.SetStart(time.Date(y, m, day, h, mi, 0, 0, z))
		case in.AllDay:
			c.SetEnd(calendar.AddDays(time.Date(y, m, day, 0, 0, 0, 0, z), 1))
		default:
			e := in.End.In(z)
			c.SetEnd(time.Date(y, m, day, e.Hour(), e.Minute(), 0, 0, z))
		}
	case "editorSetStartTime", "editorSetEndTime":
		// The hour and minute fields (timeChanged).
		if a.Hour < 0 || a.Hour > 23 || a.Minute < 0 || a.Minute > 59 {
			return false, true
		}
		if name == "editorSetStartTime" {
			st := in.Start.In(z)
			c.SetStart(time.Date(st.Year(), st.Month(), st.Day(), a.Hour, a.Minute, 0, 0, z))
		} else {
			e := in.End.In(z)
			c.SetEnd(time.Date(e.Year(), e.Month(), e.Day(), a.Hour, a.Minute, 0, 0, z))
		}
	case "editorSetZone":
		l, err := time.LoadLocation(a.Zone)
		if err != nil || a.Zone == "" || a.Zone == "Local" {
			return false, true
		}
		c.SetZone(l)
	case "editorSetRepeat":
		r, known := repeatOf(a.Repeat)
		if !known {
			return false, true
		}
		if r == calendar.RepeatCustom {
			b.openCustomRepeat(s)
		} else {
			c.SetRepeat(r)
		}
	case "editorSetCustomRepeat":
		return b.setCustomRepeat(s, a), true
	case "editorApplyCustomRepeat":
		d := s.custom
		if d == nil {
			return false, true
		}
		s.custom = nil
		c.SetRecurrence(calendar.CustomRecurrence(d.frequency, d.interval, d.days, in.Start.In(z)))
		b.editorChanged()
	case "editorCloseCustomRepeat":
		s.custom = nil
		b.editorChanged()
	case "editorRemoveExcludedDate":
		c.RemoveExcludedDate(api.Date(a.Date))
	case "editorSetAlert":
		c.SetAlert(a.Minutes)
	case "editorAttendeeText":
		// The attendee field's text after a keystroke: what a separator
		// completed becomes a badge (attendeePending is what stays).
		c.EditAttendees(func(t *recipients.Tokens) { t.SetPending(a.Text) })
		b.editorChanged()
	case "editorPasteAttendees":
		c.EditAttendees(func(t *recipients.Tokens) { t.Paste(a.Text) })
		b.editorChanged()
	case "editorCommitAttendees":
		c.EditAttendees(func(t *recipients.Tokens) { t.Commit() })
		b.editorChanged()
	case "editorAddAttendee":
		if strings.TrimSpace(a.Address) == "" {
			return false, true
		}
		c.EditAttendees(func(t *recipients.Tokens) { t.Add(api.Address{Name: a.Name, Address: a.Address}) })
	case "editorRemoveAttendee":
		c.EditAttendees(func(t *recipients.Tokens) { t.Remove(a.Index) })
	case "editorSetVideoCall":
		var v *api.VideoCallInput
		switch a.Mode {
		case "", "none":
		case "create":
			v = &api.VideoCallInput{Mode: api.VideoCallCreate, Provider: a.Provider}
		case "link":
			v = &api.VideoCallInput{Mode: api.VideoCallLink, URL: a.URL}
		default:
			return false, true
		}
		// False: nothing changed (a link that is no https link, a provider
		// not offered); the window rings the bell.
		return c.SetVideoCall(v), true
	case "editorAttach":
		if a.Path == "" {
			return false, true
		}
		c.Attach(a.Path)
	case "editorRemoveAttachment":
		c.RemoveAttachment(a.Attachment)
	case "editorNextFreeSlot":
		c.NextFreeSlot()
	case "editorReload":
		c.Reload()
	case "editorSave":
		// The typed attendee counts as the field would commit it (save).
		if c.Saving() {
			return false, true
		}
		c.EditAttendees(func(t *recipients.Tokens) { t.Commit() })
		c.Save(nil)
	case "editorSaveKey":
		// Ctrl+S: saves only without attendees.
		if !c.SaveKeyAllowed() || c.Saving() {
			return false, true
		}
		c.Save(nil)
	case "editorDelete":
		c.Delete(nil)
	case "editorClose":
		// The window's close button, Cancel and Escape: with changes the
		// question first.
		if s.asking > 0 {
			return false, true
		}
		c.Close(nil)
	default:
		return false, false
	}
	return true, true
}

// openCustomRepeat opens the Custom… popover with the rule's values
// (showCustomRepeat): weekly every week on the start's day without one.
func (b *Bridge) openCustomRepeat(s *editorSession) {
	c := s.ctl
	in, z := c.Input(), c.Zone()
	start := in.Start.In(z)
	d := &customDraft{frequency: api.FrequencyWeekly, interval: 1}
	var codes []string
	if cur := c.Recurrence(); cur != nil {
		if slices.Contains(customFrequencies, cur.Frequency) {
			d.frequency = cur.Frequency
		}
		d.interval = min(max(1, cur.Interval), api.MaxRecurrenceInterval)
		codes = cur.ByDay
	}
	for k := range 7 {
		day := time.Weekday(k)
		on := day == start.Weekday()
		if len(codes) > 0 {
			on = slices.Contains(codes, calendar.DayCode(day))
		}
		if on {
			d.days = append(d.days, day)
		}
	}
	s.custom = d
	b.editorChanged()
}

// setCustomRepeat is a change of the Custom… popover: the unit, the
// interval and the days checked (every value; Days as day codes).
func (b *Bridge) setCustomRepeat(s *editorSession, a Args) bool {
	d := s.custom
	if d == nil {
		return false
	}
	f := api.RecurrenceFrequency(a.Frequency)
	if !slices.Contains(customFrequencies, f) {
		return false
	}
	d.frequency = f
	d.interval = min(max(1, a.Interval), api.MaxRecurrenceInterval)
	d.days = nil
	for _, code := range a.Days {
		if day, ord, ok := calendar.ParseDayCode(code); ok && ord == 0 && !slices.Contains(d.days, day) {
			d.days = append(d.days, day)
		}
	}
	b.editorChanged()
	return true
}

// The ids of the Repeat choices.
var repeatNames = map[calendar.Repeat]string{
	calendar.RepeatNever: "never", calendar.RepeatDaily: "daily", calendar.RepeatWeekly: "weekly",
	calendar.RepeatBiweekly: "biweekly", calendar.RepeatMonthly: "monthly", calendar.RepeatYearly: "yearly",
	calendar.RepeatCustom: "custom",
}

func repeatOf(name string) (calendar.Repeat, bool) {
	for r, n := range repeatNames {
		if n == name {
			return r, true
		}
	}
	return 0, false
}

// The kinds of a problem.
var problemNames = map[calendar.Problem]string{
	calendar.ProblemNoCalendar: "noCalendar", calendar.ProblemEndBeforeStart: "endBeforeStart",
	calendar.ProblemTitleTooLong: "titleTooLong", calendar.ProblemLocationTooLong: "locationTooLong",
	calendar.ProblemNotesTooLong: "notesTooLong", calendar.ProblemTooManyAttendees: "tooManyAttendees",
	calendar.ProblemInvalidAttendee: "invalidAttendee", calendar.ProblemTooManyAlerts: "tooManyAlerts",
}

// The ids of the form's labels.
var fieldNames = map[calendar.Field]string{
	calendar.FieldCalendar: "calendar", calendar.FieldAllDay: "allDay", calendar.FieldStart: "start",
	calendar.FieldEnd: "end", calendar.FieldRepeat: "repeat", calendar.FieldLocation: "location",
	calendar.FieldAttendees: "attendees", calendar.FieldAvailability: "availability",
	calendar.FieldAlert: "alert", calendar.FieldNotes: "notes",
}

// EditorState is the editor's state now (render and the fixed texts of
// setTexts).
func (b *Bridge) EditorState() EditorState {
	s := b.editor
	// The editor needs no view of the Calendar: the Board's Add to
	// Calendar… opens it before the Calendar was ever entered.
	if s == nil {
		return EditorState{}
	}
	c := s.ctl
	tr := translator{b.host}
	env := b.env()
	in, z := c.Input(), c.Zone()
	zenv := calendar.Env{Tr: env.Tr, Format: env.Format, Loc: z}
	colors := b.colors()

	out := EditorState{Open: true, Serial: s.serial, WindowTitle: c.WindowTitle(), Labels: map[string]string{},
		Texts: EditorTexts{TitlePlaceholder: calendar.TitlePlaceholder(tr), Cancel: calendar.Cancel(tr),
			Attach: calendar.Attach(tr), NextFreeSlot: calendar.NextFreeSlotButton(tr), Reload: c.ReloadTitle(),
			ZoneSearch: calendar.ZoneSearch(tr), AddVideoCall: calendar.AddVideoCall(tr),
			PasteLink: calendar.PasteLink(tr), Remove: tr.T("Remove"), Done: board.Done(tr),
			ExcludedLabel: c.ExcludedLabel(), Unknown: calendar.Unknown(tr)},
		Metrics: EditorMetrics{LabelWidth: editorLabelWidth, AvailabilityNameWidth: availabilityNameWidth,
			AvailabilityRowHeight: availabilityRowHeight, AvailabilityAxisHeight: availabilityAxisHeight,
			HourStep: hourStep, MinuteStep: minuteStep, MinutePage: minutePage},
		Title: in.Title, Calendar: string(in.CalendarID), AllDay: in.AllDay, ShowTimes: !in.AllDay,
		Zone: string(calendardata.ZoneName(z)), ZoneLink: c.TimeZoneLink(),
		Location: in.Location, Notes: in.Notes, Alert: c.Alert(),
		Calendars: []EditorChoice{}, Repeats: []EditorChoice{}, Excluded: []ExcludedDay{},
		Attendees: []AttendeeToken{}, Alerts: []AlertChoice{}, Attachments: []EditorAttachment{},
		Problems: []EditorProblem{}, Errors: []string{}, Footer: c.Footer(),
		PrimaryLabel: c.PrimaryLabel(), Saving: c.Saving(), Dirty: c.HasChanges(), CanSave: !c.Saving(),
		SaveKeyAllowed: c.SaveKeyAllowed(), Asking: s.asking > 0,
		AttendeePending: c.Attendees().Pending()}
	if _, scope, ok := c.Editing(); ok {
		out.Editing, out.Scope = true, string(scope)
	}
	for _, f := range calendar.Fields {
		out.Labels[fieldNames[f]] = calendar.FieldLabel(f, tr)
	}

	cals := c.Calendars()
	for _, k := range cals {
		out.Calendars = append(out.Calendars, EditorChoice{ID: string(k.ID), Title: k.Title, Color: colors.of(k.ID)})
	}
	out.CalendarEnabled = len(cals) > 1

	start := in.Start.In(z)
	out.Start = EditorTime{Date: dateText(start), DateText: calendar.DayMonthYearText(start, zenv),
		Hour: start.Hour(), Minute: start.Minute()}
	end := in.End.In(z)
	shownEnd := end
	if in.AllDay {
		shownEnd = calendar.AddDays(calendar.StartOfDay(in.End, z), -1)
	}
	out.End = EditorTime{Date: dateText(shownEnd), DateText: calendar.DayMonthYearText(shownEnd, zenv),
		Hour: end.Hour(), Minute: end.Minute()}

	out.Repeat = repeatNames[c.RepeatChoice()]
	for _, r := range c.RepeatChoices() {
		out.Repeats = append(out.Repeats, EditorChoice{ID: repeatNames[r], Title: c.RepeatTitle(r)})
	}
	if d := s.custom; d != nil {
		out.CustomRepeat = customState(d, start, z, zenv, tr)
	}
	for _, d := range c.ExcludedDates() {
		out.Excluded = append(out.Excluded, ExcludedDay{Date: string(d), Title: c.ExcludedTitle(d)})
	}

	out.Video = videoState(c, tr)
	for i, t := range c.Attendees().Items() {
		out.Attendees = append(out.Attendees, AttendeeToken{Index: i, Label: t.Label(), Tooltip: t.Tooltip(),
			Valid: t.Valid()})
	}
	out.Availability = b.availability(c, in)
	out.FindFreeSlot = !in.AllDay && len(cals) > 0
	out.FreeSlot = c.FreeSlotText()

	// The Alert popup: the choices for All Day, plus a stored value
	// outside them (fillAlerts).
	values := slices.Clone(c.AlertChoices())
	if !slices.Contains(values, c.Alert()) {
		values = append(values, c.Alert())
	}
	for _, m := range values {
		out.Alerts = append(out.Alerts, AlertChoice{Minutes: m, Title: c.AlertTitle(m)})
	}

	for _, a := range c.Attachments() {
		out.Attachments = append(out.Attachments, EditorAttachment{ID: a.ID, Filename: a.Filename,
			ContentType: a.ContentType, Size: a.Size})
	}
	out.CanAttach = len(c.Attachments()) < api.MaxEventAttachments

	for _, p := range c.Problems() {
		out.Problems = append(out.Problems, EditorProblem{Kind: problemNames[p], Text: calendar.ProblemText(p, tr)})
	}
	out.Errors = append(out.Errors, c.ProblemTexts()...)
	if e := c.Error(); e != "" {
		out.Errors = append(out.Errors, e)
	}
	out.Conflict = c.Conflict()
	title, editing := c.DeleteTitle()
	out.ShowReload = c.Conflict() && editing
	if editing {
		out.DeleteTitle, out.CanDelete = title, true
	}
	return out
}

// customState is the Custom… popover's draft as it shows: the units in
// the interval's number, the days from Monday of the start's week.
func customState(d *customDraft, start time.Time, z *time.Location, env calendar.Env, tr calendar.Translator) *CustomRepeatState {
	out := &CustomRepeatState{Every: calendar.EveryLabel(tr), Interval: d.interval,
		MaxInterval: api.MaxRecurrenceInterval, Frequency: string(d.frequency), Frequencies: []EditorChoice{},
		Days: []CustomDay{}, ShowDays: d.frequency == api.FrequencyWeekly, Done: board.Done(tr)}
	for _, f := range customFrequencies {
		out.Frequencies = append(out.Frequencies, EditorChoice{ID: string(f), Title: calendar.IntervalUnit(f, d.interval, tr)})
	}
	first := calendar.StartOfDay(start, z)
	var week []time.Time
	for k := range 7 {
		week = append(week, calendar.AddDays(first, k))
	}
	slices.SortFunc(week, func(a, b time.Time) int { return (int(a.Weekday())+6)%7 - (int(b.Weekday())+6)%7 })
	for _, day := range week {
		out.Days = append(out.Days, CustomDay{Code: calendar.DayCode(day.Weekday()),
			Title: calendar.ShortWeekdayText(day, env), On: slices.Contains(d.days, day.Weekday())})
	}
	return out
}

// videoState is Add Video Call ▾ (renderVideo).
func videoState(c *calendarctl.EventEditorController, tr calendar.Translator) VideoState {
	out := VideoState{Title: calendar.AddVideoCall(tr), Mode: "none", Providers: []EditorChoice{}}
	for _, p := range c.VideoProviders() {
		out.Providers = append(out.Providers, EditorChoice{ID: p, Title: calendar.VideoProviderName(p, tr)})
	}
	v := c.VideoCall()
	if v == nil {
		return out
	}
	switch v.Mode {
	case api.VideoCallCreate:
		out.Mode, out.Title = "create", calendar.VideoProviderName(v.Provider, tr)
	case api.VideoCallLink:
		out.Mode, out.URL, out.Tooltip = "link", v.URL, v.URL
		if u, err := url.Parse(v.URL); err == nil && u.Host != "" {
			out.Title = board.CleanLine(u.Host, 200)
		}
	}
	return out
}

// availability is the availability rows on the axis of 8 to 18 o'clock
// of the start's day (drawAvailability).
func (b *Bridge) availability(c *calendarctl.EventEditorController, in calendar.Input) AvailabilityView {
	tr := translator{b.host}
	env := b.env()
	out := AvailabilityView{Shown: c.ShowsAvailability(), Pending: c.AvailabilityPending(),
		Label: calendar.FieldLabel(calendar.FieldAvailability, tr), Hours: []AxisHour{}, Rows: []AvailabilityRow{},
		Summary: []string{}}
	if !out.Shown {
		return out
	}
	from, to := c.AvailabilityDay()
	d := from.In(b.loc)
	axisFrom := time.Date(d.Year(), d.Month(), d.Day(), availabilityAxisStart, 0, 0, 0, b.loc)
	axisTo := time.Date(d.Year(), d.Month(), d.Day(), availabilityAxisEnd, 0, 0, 0, b.loc)
	x := func(t time.Time) float64 {
		total := axisTo.Sub(axisFrom).Seconds()
		if total <= 0 {
			return 0
		}
		return min(max(t.Sub(axisFrom).Seconds()/total, 0), 1)
	}
	instant := func(f float64) time.Time { return from.Add(time.Duration(f * float64(to.Sub(from)))) }
	for h := availabilityAxisStart; h <= availabilityAxisEnd; h++ {
		t := time.Date(d.Year(), d.Month(), d.Day(), h, 0, 0, 0, b.loc)
		hour := AxisHour{At: x(t)}
		if (h-availabilityAxisStart)%2 == 0 {
			hour.Text = calendar.TimeText(t, env)
		}
		out.Hours = append(out.Hours, hour)
	}
	out.From, out.To = x(in.Start), x(in.End)
	for _, r := range c.AvailabilityRows() {
		row := AvailabilityRow{Label: r.Label, Address: r.Address, Known: r.Known, Busy: []BusySpan{}}
		for _, span := range r.Busy {
			f, t := x(instant(span.From)), x(instant(span.To))
			if t <= f {
				continue
			}
			row.Busy = append(row.Busy, BusySpan{From: f, To: t, Tentative: span.ShowAs == api.ShowAsTentative})
		}
		out.Rows = append(out.Rows, row)
	}
	out.Summary = append(out.Summary, c.AvailabilitySummary()...)
	return out
}

// timeZoneNames are the zones the time-zone popover lists
// (readZoneNames): zone1970.tab's (else zone.tab's), UTC and the local
// one, sorted.
func timeZoneNames() []string {
	seen := map[string]bool{"UTC": true}
	if z := string(calendardata.ZoneName(time.Local)); z != "" {
		seen[z] = true
	}
	for _, p := range []string{"/usr/share/zoneinfo/zone1970.tab", "/usr/share/zoneinfo/zone.tab"} {
		f, err := os.Open(p)
		if err != nil {
			continue
		}
		sc := bufio.NewScanner(f)
		for sc.Scan() {
			line := sc.Text()
			if line == "" || line[0] == '#' {
				continue
			}
			if fields := strings.Split(line, "\t"); len(fields) >= 3 && fields[2] != "" {
				seen[fields[2]] = true
			}
		}
		_ = f.Close()
	}
	out := make([]string, 0, len(seen))
	for z := range seen {
		out = append(out, z)
	}
	slices.Sort(out)
	return out
}
