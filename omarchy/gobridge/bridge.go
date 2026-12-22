// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"encoding/json"
	"log/slog"
	"os"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/calendardata"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The Calendar of the Omarchy client: the GTK window's calendar glue
// (ui/internal/window/calendar.go calendarSource, calendarOptions,
// ensureCalendar, wireController; calendar_notify.go;
// calendar_sync_offer.go) without its widgets. The controller and the
// source are the GTK client's own; what the GTK page draws is written
// into one JSON state (state.go) with the same helpers its widgets call,
// so that every rule of the layout stays in Go, and what the user does
// comes back as actions (actions.go). Everything here runs on the main
// thread: in a call of the application, or in a drain of the loop.

// The settings the controller reads and writes (the gschema's names).
const (
	keyCalendarView             = "calendar-view"
	keyAccountServicesDismissed = "account-services-dismissed"
	keyConfirmDelete            = "confirm-delete"
)

// Bridge is the Calendar's page without its widgets.
type Bridge struct {
	host   Host
	loop   *Loop
	caller *Caller
	// samples: the invented sample calendar instead of the daemon's.
	samples bool
	// firstDay is the locale's first day of the week.
	firstDay time.Weekday
	loc      *time.Location
	now      func() time.Time

	source calendardata.DataSource
	daemon *calendardata.DaemonSource
	ctl    *calendarctl.CalendarController

	// entered: the Calendar shows (enter, until leave); started: the
	// controller follows the source (the first enter).
	entered bool
	started bool
	// queued: a publish waits in the loop; last is the state published
	// last.
	queued bool
	last   []byte
	// monthRowHeight is the height of a week row of the Month as the
	// window last reported it (0: not yet), for the pills that fit.
	monthRowHeight int
	// pendingDetail is the occurrence key whose detail opens once the
	// range it is in has loaded (show).
	pendingDetail string
	// questions are the questions asked and not answered yet, by id
	// (questions.go).
	questions    map[int]pendingQuestion
	nextQuestion int

	// detail is the event detail open (nil none), editor the editor open
	// (nil none): one of each at a time (detail.go, editor.go). Each
	// publishes its own state through its channel.
	detail        *detailSession
	editor        *editorSession
	detailOut     channel
	editorOut     channel
	editorSerial  int
	timeZonesSent bool
	// nextSaved is the saved callback of the editor being opened
	// (openProposedEvent), taken by startEditor.
	nextSaved func(api.Event)

	// prefs is Preferences → Calendar while the Preferences show (nil
	// otherwise), wizard the Add CalDAV Calendar sheet open (nil none):
	// neither needs the Calendar page entered, only the source (prefs.go,
	// caldav.go).
	prefs     *prefsSession
	wizard    *caldavSession
	prefsOut  channel
	caldavOut channel

	// cards are the invitation cards on screen in Mail, by the handle the
	// window chose (invitation.go): they need only the source.
	cards map[string]*cardSession

	// alerts are the application's alerts (alerts.go), made on the first
	// alert or notification action; stopped: Stop ran (an answer of a
	// notification's message.get comes to nothing).
	alerts  *calendarctl.CalendarAlertsController
	stopped bool

	// tasks are the Tasks view and the tasks' parts (tasks.go).
	tasks tasksPart
}

// channel is a state published apart from the main one (the detail's,
// the editor's): one publish per drain, only when it differs.
type channel struct {
	queued bool
	last   []byte
}

// NewBridge is the calendar over host: the samples when samples is set,
// else the daemon's through caller. firstDay is the locale's first day of
// the week. Nothing is made before the first enter.
func NewBridge(host Host, loop *Loop, caller *Caller, samples bool, firstDay time.Weekday) *Bridge {
	return &Bridge{host: host, loop: loop, caller: caller, samples: samples, firstDay: firstDay,
		loc: namedLocal(), now: time.Now, questions: map[int]pendingQuestion{}}
}

// env is how the calendar writes its texts with dates: the application's
// catalogs and strftime, the local zone (Window.calendarEnv).
func (b *Bridge) env() calendar.Env {
	return calendar.Env{Tr: translator{b.host}, Format: b.host.Strftime, Loc: b.loc}
}

// options are the controller's options (Window.calendarOptions).
func (b *Bridge) options() calendarctl.Options {
	return calendarctl.Options{
		Env: b.env(), Now: b.now, Loop: b.loop, LocaleFirstDay: b.firstDay,
		RPCText: func(what string, err error) string { return b.host.RPCText(what, FailureJSON(err)) },
		View:    b.storedView,
		SetView: func(nick string) { b.writeSetting(keyCalendarView, nick) },
	}
}

// storedView is calendar-view; the default when it cannot be read.
func (b *Bridge) storedView() string {
	var nick string
	// "tasks" is the Tasks view, not the controller's (tasks.go).
	if raw := b.host.Setting(keyCalendarView, nil); raw != nil && json.Unmarshal(raw, &nick) == nil &&
		nick != tasks.ViewNick {
		return nick
	}
	return calendar.DefaultView.Nick()
}

// dismissed is account-services-dismissed.
func (b *Bridge) dismissed() []string {
	var list []string
	if raw := b.host.Setting(keyAccountServicesDismissed, nil); raw != nil {
		_ = json.Unmarshal(raw, &list)
	}
	return list
}

func (b *Bridge) writeSetting(key string, value any) {
	raw, err := json.Marshal(value)
	if err == nil {
		b.host.Setting(key, raw)
	}
}

// Source is the calendar source, made and started on the first ask: the
// samples in samples mode, else the daemon's (Window.calendarSource).
func (b *Bridge) Source() calendardata.DataSource {
	if b.source != nil {
		return b.source
	}
	if b.samples {
		b.source = calendardata.NewSampleSource(b.now(), b.loc, b.loop)
		return b.source
	}
	d := calendardata.NewDaemonSource(b.caller, b.loop, calendardata.DaemonOptions{Loc: b.loc})
	b.daemon, b.source = d, d
	d.Start()
	return d
}

// ensure makes the controller and wires it (ensureCalendar,
// wireController, wireSyncOffer). A second call does nothing.
func (b *Bridge) ensure() {
	if b.ctl != nil {
		return
	}
	c := calendarctl.NewCalendarController(b.Source(), b.options())
	c.OnChange = b.changed
	c.OnError = func(text string) { b.emit(eventToast, textEvent{Text: text}) }
	c.OnOpenDetail = b.openDetail
	c.OnRemove = b.remove
	c.OnNewEvent = b.newEvent
	c.OnClosePopover = func() {
		b.closeDetail()
		b.emit(eventClosePopover, struct{}{})
	}
	c.OnSignIn = b.signIn
	c.OnQuestion = b.ask
	c.Dismissed = b.dismissed
	c.SetDismissed = func(list []string) { b.writeSetting(keyAccountServicesDismissed, list) }
	b.ctl = c
	b.tasks.shown = b.storedTasksView()
}

// Enter is the Calendar shown (enterCalendar): the controller made and
// started on the first, the state published.
func (b *Bridge) Enter() {
	b.ensure()
	b.entered = true
	if !b.started {
		b.started = true
		b.ctl.Start()
	}
	// The sidebar's Tasks group and the view.
	b.ensureTasks()
	b.tasksChanged()
	b.changed()
}

// Leave is the Calendar left for another mode (leaveCalendar): the detail
// closes (the editor, a window of its own in the GTK client, stays); the
// controller keeps its state for the next entry.
func (b *Bridge) Leave() {
	if b.ctl == nil {
		return
	}
	b.entered = false
	b.pendingDetail = ""
	b.closeDetail()
	b.closeTaskDetail()
	b.emit(eventClosePopover, struct{}{})
}

// signIn is a state row's Sign In… (calendarSignIn): the samples can only
// say they are a preview.
func (b *Bridge) signIn(id api.AccountID) {
	if b.samples {
		b.emit(eventToast, textEvent{Text: calendar.PreviewOnly(translator{b.host})})
		return
	}
	b.emit(eventSignIn, accountEvent{Account: string(id)})
}

// Notify is a daemon notification: the four calendar notifications go to
// the source (calendarNotification); a source not made yet needs none,
// its first load reads everything. notify.eventAlert goes to the alerts
// too (calendarAlert), whether or not the Calendar ever showed.
func (b *Bridge) Notify(method string, params json.RawMessage) {
	if b.stopped {
		return
	}
	if tasksdata.IsTasksNotification(method) {
		// A reminder needs the source, which then reads everything.
		if b.tasks.source != nil || method == api.NotifyTaskAlert {
			b.TaskSource().Handle(method, params)
		}
		return
	}
	if !calendardata.IsCalendarNotification(method) {
		return
	}
	if b.source != nil {
		b.source.Handle(method, params)
	}
	if method == api.NotifyEventAlert {
		b.alertsCtl().Handle(method, params)
	}
}

// AccountsChanged is notify.accountsChanged (calendarAccountsChanged).
func (b *Bridge) AccountsChanged() {
	if b.daemon != nil {
		b.daemon.AccountsChanged()
	}
	if b.tasks.daemon != nil {
		b.tasks.daemon.AccountsChanged()
	}
}

// ConnectionChanged mirrors the daemon connection into the source
// (calendarConnectionChanged).
func (b *Bridge) ConnectionChanged(connected bool) {
	if b.daemon != nil {
		b.daemon.ConnectionChanged(connected)
	}
	if b.tasks.daemon != nil {
		b.tasks.daemon.ConnectionChanged(connected)
	}
}

// settingsKeyOfCalendar reports a key whose change elsewhere the calendar
// follows (SettingsChanged): account-services-dismissed.
func settingsKeyOfCalendar(key string) bool {
	return key == keyAccountServicesDismissed || key == keyTasksInCalendar || key == keyTasksHideDone
}

// SettingsChanged: a key the controller reads changed elsewhere (another
// window's Not Now, a removed account's offers pruned).
func (b *Bridge) SettingsChanged() {
	if b.started {
		b.changed()
	}
	b.tasksDisplayChanged()
}

// Stop ends the calendar: no answer is taken any more.
func (b *Bridge) Stop() {
	b.closeDetail()
	b.closeEditor()
	b.closeCalDAV()
	b.prefsLeave()
	b.closeCards()
	b.stopTasks()
	if b.ctl != nil {
		b.ctl.Stop()
	}
	if b.daemon != nil {
		b.daemon.Stop()
	}
	b.entered = false
	b.stopped = true
}

// changed is the controller's OnChange: one publish for every change made
// before the next drain.
func (b *Bridge) changed() {
	if b.queued || !b.started {
		return
	}
	b.queued = true
	b.loop.Post(b.publish)
}

// publish hands the window the state when it differs from the last, then
// opens a detail show waited for.
func (b *Bridge) publish() {
	b.queued = false
	raw, err := json.Marshal(b.State())
	if err == nil && !bytes.Equal(raw, b.last) {
		b.last = raw
		b.host.Emit(eventState, raw)
	}
	b.openPendingDetail()
}

// openPendingDetail opens show's detail once the controller has the
// range and the Calendar shows: the selected occurrence; nothing when the
// range has loaded without it.
func (b *Bridge) openPendingDetail() {
	if b.pendingDetail == "" || b.ctl == nil {
		return
	}
	if o, ok := b.ctl.SelectedOccurrence(); ok && calendar.OccurrenceKey(o) == b.pendingDetail {
		if !b.entered {
			// An invitation card's Show in Calendar: the window turns to
			// the Calendar after it (enter publishes, and opens it then;
			// leave forgets it).
			return
		}
		b.pendingDetail = ""
		b.openDetail(o)
		return
	}
	if !b.ctl.Loading() {
		b.pendingDetail = ""
	}
}

// schedule publishes the state of ch as kind in the next drain, once
// for every change made before it, and only when it differs from the
// last.
func (b *Bridge) schedule(ch *channel, kind string, state func() any) {
	if ch.queued {
		return
	}
	ch.queued = true
	b.loop.Post(func() {
		ch.queued = false
		raw, err := json.Marshal(state())
		if err == nil && !bytes.Equal(raw, ch.last) {
			ch.last = raw
			b.host.Emit(kind, raw)
		}
	})
}

// confirmDelete is the Mail preference "Ask before moving to the Trash"
// (confirm-delete, calendarConfirmDelete): true unless it reads false.
func (b *Bridge) confirmDelete() bool {
	var on bool
	if raw := b.host.Setting(keyConfirmDelete, nil); raw != nil && json.Unmarshal(raw, &on) == nil {
		return on
	}
	return true
}

// emit hands the window an event with its JSON.
func (b *Bridge) emit(kind string, payload any) {
	raw, err := json.Marshal(payload)
	if err != nil {
		return
	}
	b.host.Emit(kind, raw)
}

// namedLocal is the local zone under its IANA name (Europe/Prague), not
// Go's "Local": an event saved in it carries the name as its timeZone,
// and the daemon takes IANA names only (event.create's "timeZone is not
// an IANA zone"). The local zone itself where no name is found.
func namedLocal() *time.Location {
	name := string(calendardata.ZoneName(time.Local))
	if name == "" || name == "Local" {
		return time.Local
	}
	l, err := time.LoadLocation(name)
	if err != nil {
		return time.Local
	}
	return l
}

// appLog is the app's stderr, where the bridges tell what failed (a
// call's method and code, an assistant's error): no names, addresses or
// mail.
var appLog = slog.New(slog.NewTextHandler(os.Stderr, nil))
