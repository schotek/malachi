// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"os"
	"strconv"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The Calendar's Tasks view (ui/internal/tasks, tasksctl, tasksdata)
// without its widgets: a fifth view next to Day, Week, Month and Agenda
// (the gschema's key calendar-tasks-view; calendar-view keeps the last
// of the four, as the gschema's enumeration has no fifth), the sidebar's Tasks group, the sectioned list
// with its quick-add row, the search of the tasks (Ctrl+F in the view),
// the tasks' lines in the Week's all-day row and the Month's cells, the
// detail, the editor, the Preferences' part and the reminders'
// notifications. The calendar controller knows four views only: while
// the Tasks view shows it keeps the last of them.
//
// The view's state is the event "tasksState" (TasksState); the detail's
// "taskDetailState", the editor's "taskEditorState", the Preferences'
// "tasksPrefsState" (tasks_detail.go, tasks_prefs.go). Every string from
// a server is plain text: the window never reads one as markup.

// The settings of the Tasks view's two display choices (this client's
// own keys: the gschema has none).
const (
	keyTasksInCalendar = "tasks-in-calendar"
	keyTasksHideDone   = "tasks-hide-done-days"
	// keyTasksView: the Calendar shows the Tasks view.
	keyTasksView = "calendar-tasks-view"
)

// The events of the tasks.
const (
	eventTasksState      = "tasksState"
	eventTaskDetailState = "taskDetailState"
	eventTaskEditorState = "taskEditorState"
	eventTaskEditorRaise = "taskEditorRaise"
	eventTaskShowMessage = "taskShowMessage"
)

// The owners of the tasks' questions.
const (
	ownerTasks      = "tasks"      // the view's Delete (over the window)
	ownerTaskDetail = "taskDetail" // the detail's Delete
	ownerTaskEditor = "taskEditor" // the editor's close question
)

// emptySearch is TasksEmpty.Kind of a search without a result.
const emptySearch = -1

// tasksSearchLimit bounds task.search's answer.
const tasksSearchLimit = 200

// tasksPart is the Bridge's tasks.
type tasksPart struct {
	source tasksdata.DataSource
	daemon *tasksdata.DaemonSource
	// token observes the source for the calendar's lines and the alerts.
	token *board.ObserverToken
	ctl   *tasksctl.TasksController
	// shown: the Tasks view shows (calendar-view "tasks").
	shown bool
	out   channel

	// The search of the view (Ctrl+F): the text, its answer, whether
	// one is on its way.
	search    string
	found     []api.Task
	hasFound  bool
	searchGen int

	// quickAddBusy: a quick-add waits for its answer; quickAddSerial
	// grows with each one made, so the window empties its field.
	quickAddBusy   bool
	quickAddSerial int

	// rangeTasks are the tasks of the calendar's visible days (the
	// Week's and Month's lines), of rangeKey; rangeWant the query asked.
	rangeKey   string
	rangeTasks []api.Task
	rangeWant  string

	detail    *taskDetailSession
	detailOut channel
	editor    *taskEditorSession
	editorOut channel
	editorNo  int
	prefs     *tasksctl.PreferencesController
	prefsOut  channel

	// pendingLists opens an editor once the lists are read
	// (withTaskLists).
	pendingLists func(lists []api.TaskList)
}

// taskOptions are the tasks' controllers' options.
func (b *Bridge) taskOptions() tasksctl.Options {
	return tasksctl.Options{
		Env: b.env(), Now: b.now, Loop: b.loop, WeekStart: b.weekStart(),
		RPCText:            func(what string, err error) string { return b.host.RPCText(what, FailureJSON(err)) },
		TasksInCalendar:    b.tasksInCalendar,
		SetTasksInCalendar: func(on bool) { b.writeSetting(keyTasksInCalendar, on) },
		HideDoneDays:       b.tasksHideDone,
		SetHideDoneDays:    func(d int) { b.writeSetting(keyTasksHideDone, d) },
	}
}

// weekStart is the calendar's first day of the week (the controller's
// when it exists, else the locale's).
func (b *Bridge) weekStart() time.Weekday {
	if b.ctl != nil {
		return b.ctl.WeekStart()
	}
	return b.firstDay
}

// tasksInCalendar is "Tasks in week and month" (on unless it reads false).
func (b *Bridge) tasksInCalendar() bool {
	var on bool
	if raw := b.host.Setting(keyTasksInCalendar, nil); raw != nil && json.Unmarshal(raw, &on) == nil {
		return on
	}
	return tasks.DefaultTasksInCalendar
}

// tasksHideDone is "Hide done tasks after" in days (0 never).
func (b *Bridge) tasksHideDone() int {
	var d int
	if raw := b.host.Setting(keyTasksHideDone, nil); raw != nil && json.Unmarshal(raw, &d) == nil && d >= 0 {
		return d
	}
	return tasks.DefaultHideDoneDays
}

// taskEnv is the tasks' Env (the calendar's).
func (b *Bridge) taskEnv() tasks.Env { return b.env() }

// TaskSource is the tasks' source, made and started on the first ask: the
// sample tasks in samples mode (their writes change the samples, so a
// preview can be tried), else the daemon's.
func (b *Bridge) TaskSource() tasksdata.DataSource {
	t := &b.tasks
	if t.source != nil {
		return t.source
	}
	// The invented tasks with the calendar's samples, or alone over a
	// daemon with MALACHI_TASKS_SAMPLES=1.
	if b.samples || os.Getenv("MALACHI_TASKS_SAMPLES") == "1" {
		m := tasksdata.NewSampleSource(b.now(), b.loc, b.loop)
		m.EmulatesWrites = true
		t.source = m
	} else {
		d := tasksdata.NewDaemonSource(b.caller, b.loop, tasksdata.DaemonOptions{Loc: b.loc, Now: b.now})
		t.daemon, t.source = d, d
		d.Start()
	}
	t.token = t.source.Observe(b.taskSourceChanged)
	return t.source
}

// taskSourceChanged follows the source: the calendar's lines ask again
// when the tasks changed, a reminder goes to the desktop.
func (b *Bridge) taskSourceChanged(ch tasksdata.Change) {
	switch ch.Kind {
	case tasksdata.ChangeTasks:
		b.tasks.rangeKey, b.tasks.rangeWant = "", ""
		if b.tasks.search != "" {
			b.runTaskSearch()
		}
		b.changed()
	case tasksdata.ChangeSnapshot:
		b.runPendingLists()
		b.changed()
		b.tasksChanged()
	case tasksdata.ChangeAlert:
		if ch.Alert != nil {
			b.taskAlert(*ch.Alert)
		}
	}
}

// ensureTasks makes the view's controller (the stored scope is Today).
func (b *Bridge) ensureTasks() *tasksctl.TasksController {
	if b.tasks.ctl != nil {
		return b.tasks.ctl
	}
	b.newTasksCtl(tasks.DefaultScope(), "")
	return b.tasks.ctl
}

// newTasksCtl (re)makes the controller over scope with sel selected; a
// display choice changed is a new controller, as its sections are made
// with them.
func (b *Bridge) newTasksCtl(scope tasks.Scope, sel api.TaskID) {
	if b.tasks.ctl != nil {
		b.tasks.ctl.Close()
	}
	c := tasksctl.NewTasksController(b.TaskSource(), b.taskOptions(), scope)
	c.OnChange = b.tasksChanged
	c.OnQuestion = func(q tasksctl.Question) { b.taskQuestion(ownerTasks, q) }
	c.OnError = b.taskMessage
	c.OnOpenDetail = b.openTaskDetail
	c.OnOpenEditor = b.openTaskEditor
	c.OnShowMessage = b.showTaskMessage
	c.OnSignIn = b.signIn
	b.tasks.ctl = c
	c.Start()
	if sel != "" {
		c.Select(sel)
	}
}

// taskMessage shows a refused write as the calendar's toast.
func (b *Bridge) taskMessage(m tasksctl.Message) {
	if m.Text != "" {
		b.emit(eventToast, textEvent{Text: m.Text})
	}
}

// taskQuestion asks a tasks' question: Cancel the default, the
// confirmation destructive (the Delete question is the only one asked
// here; the editor's close question goes through editorCloseQuestion).
func (b *Bridge) taskQuestion(owner string, q tasksctl.Question) {
	b.eventQuestion(owner, q.Question, func(a tasksctl.Answer) {
		if q.Answer != nil {
			q.Answer(a)
		}
	})
}

// showTaskMessage is Show in Mail: the window turns to Mail and opens
// the message.
func (b *Bridge) showTaskMessage(account api.AccountID, message api.MessageID) {
	b.emit(eventTaskShowMessage, struct {
		Account string `json:"account"`
		Message string `json:"message"`
	}{string(account), string(message)})
}

// tasksChanged publishes the view's state once per drain.
func (b *Bridge) tasksChanged() {
	if b.tasks.ctl == nil || b.stopped {
		return
	}
	b.schedule(&b.tasks.out, eventTasksState, func() any { return b.tasksState() })
	if b.tasks.shown {
		// The window's bar counts the rows shown.
		b.changed()
	}
}

// showTasks is the Tasks view chosen (its entry in the view switcher,
// Ctrl+Shift+5, the sidebar's groups).
func (b *Bridge) showTasks() {
	b.ensureTasks()
	if !b.tasks.shown {
		b.tasks.shown = true
		b.writeSetting(keyTasksView, true)
		b.closeDetail()
		b.emit(eventClosePopover, struct{}{})
	}
	b.changed()
	b.tasksChanged()
}

// hideTasks is another view chosen (the controller writes calendar-view).
func (b *Bridge) hideTasks() {
	if !b.tasks.shown {
		return
	}
	b.tasks.shown = false
	b.writeSetting(keyTasksView, false)
	b.closeTaskDetail()
	b.clearTaskSearch()
	b.changed()
	b.tasksChanged()
}

// storedTasksView reads calendar-tasks-view at the first entry (also
// calendar-view "tasks", which another client may write).
func (b *Bridge) storedTasksView() bool {
	var on bool
	if raw := b.host.Setting(keyTasksView, nil); raw != nil && json.Unmarshal(raw, &on) == nil && on {
		return true
	}
	var nick string
	raw := b.host.Setting(keyCalendarView, nil)
	return raw != nil && json.Unmarshal(raw, &nick) == nil && nick == tasks.ViewNick
}

// --- The state ---------------------------------------------------------------

// TasksState is the Tasks view (W1).
type TasksState struct {
	Shown     bool   `json:"shown"`
	ViewTitle string `json:"viewTitle"`
	// Title is the scope's title (the page's heading in the view).
	Title    string            `json:"title"`
	Scope    string            `json:"scope"`
	Sidebar  TasksSidebarState `json:"sidebar"`
	Sections []TaskSection     `json:"sections"`
	Selected string            `json:"selected"`
	// Empty is why there is no row (nil: rows).
	Empty    *TasksEmpty   `json:"empty"`
	Failed   string        `json:"failed"`
	Consents []TaskConsent `json:"consents"`
	// QuickAdd is the row under the list; Serial grows with each task it
	// made (the field empties).
	QuickAdd TasksQuickAdd `json:"quickAdd"`
	Keys     []KeyHintText `json:"keys"`
	// Search is the search's text ("" none); Searching: its answer waits.
	Search    string     `json:"search"`
	Searching bool       `json:"searching"`
	Texts     TasksTexts `json:"texts"`
}

// TasksSidebarState is the sidebar's Tasks group.
type TasksSidebarState struct {
	Heading      string          `json:"heading"`
	Groups       []TaskGroupRow  `json:"groups"`
	ListsHeading string          `json:"listsHeading"`
	Lists        []TaskListEntry `json:"lists"`
}

// TaskGroupRow is a smart group.
type TaskGroupRow struct {
	Scope    string `json:"scope"`
	Title    string `json:"title"`
	Count    string `json:"count"`
	Overdue  bool   `json:"overdue"`
	Selected bool   `json:"selected"`
}

// TaskListEntry is a list (the sidebar's and the Preferences').
type TaskListEntry struct {
	Scope     string `json:"scope"`
	ID        string `json:"id"`
	Title     string `json:"title"`
	Capsule   string `json:"capsule"`
	Color     string `json:"color"`
	Visible   bool   `json:"visible"`
	ReadOnly  bool   `json:"readOnly"`
	IsDefault bool   `json:"isDefault"`
	Count     string `json:"count"`
	Selected  bool   `json:"selected"`
}

// TaskSection is a heading with its rows.
type TaskSection struct {
	Kind  int       `json:"kind"`
	Title string    `json:"title"`
	Rows  []TaskRow `json:"rows"`
}

// TaskRow is a task's row (W1).
type TaskRow struct {
	ID         string   `json:"id"`
	Title      string   `json:"title"`
	Checked    bool     `json:"checked"`
	Cancelled  bool     `json:"cancelled"`
	CanToggle  bool     `json:"canToggle"`
	ToggleNote string   `json:"toggleNote"`
	Chips      []string `json:"chips"`
	Due        string   `json:"due"`
	Overdue    bool     `json:"overdue"`
	Important  bool     `json:"important"`
	Color      string   `json:"color"`
	ListName   string   `json:"listName"`
	// Badge is the list's name where the view mixes lists (a smart group,
	// the search): which list the task is of; "" in a single list.
	Badge    string `json:"badge"`
	HasNotes bool   `json:"hasNotes"`
	Subtasks string `json:"subtasks"`
	Selected bool   `json:"selected"`
	// Menu is the row's context menu (the mouse's way to what the keys
	// do): an item's id is the action it runs with {task}.
	Menu []TaskMenuItem `json:"menu"`
}

// TaskMenuItem is a row of a task's context menu. Section: a group starts
// here; Checked: the task is done.
type TaskMenuItem struct {
	ID      string `json:"id"`
	Label   string `json:"label"`
	Enabled bool   `json:"enabled"`
	Section bool   `json:"section"`
	Checked bool   `json:"checked"`
}

// TasksEmpty is the empty state.
type TasksEmpty struct {
	Kind  int    `json:"kind"`
	Title string `json:"title"`
	Body  string `json:"body"`
}

// TaskConsent is an account's banner (Allow Tasks…).
type TaskConsent struct {
	Account string `json:"account"`
	Text    string `json:"text"`
	Button  string `json:"button"`
	SignIn  bool   `json:"signIn"`
	Advice  string `json:"advice"`
}

// TasksQuickAdd is the quick-add row.
type TasksQuickAdd struct {
	Placeholder string `json:"placeholder"`
	Enabled     bool   `json:"enabled"`
	Busy        bool   `json:"busy"`
	Serial      int    `json:"serial"`
}

// KeyHintText is a key bar's hint.
type KeyHintText struct {
	Key  string `json:"key"`
	Text string `json:"text"`
}

// TasksTexts are the view's fixed texts.
type TasksTexts struct {
	NewTask    string `json:"newTask"`
	ShowInMail string `json:"showInMail"`
	Edit       string `json:"edit"`
	Delete     string `json:"delete"`
}

func (b *Bridge) tasksState() TasksState {
	c := b.ensureTasks()
	env := b.taskEnv()
	tr := env.Tr
	t := &b.tasks
	st := TasksState{Shown: t.shown, ViewTitle: tasks.ViewTitle(tr), Title: c.Title(), Scope: c.Scope().Key(),
		Sidebar: tasksSidebar(c.Sidebar()), Sections: []TaskSection{}, Selected: string(c.Selected()),
		Failed: c.Failed(), Consents: []TaskConsent{}, Keys: []KeyHintText{}, Search: t.search,
		Texts: TasksTexts{NewTask: tasks.NewTask(tr), ShowInMail: tasks.ShowInMail(tr), Edit: tasks.EditTask(tr),
			Delete: tr.T("Delete Task")}}
	if t.search != "" {
		st.Searching = !t.hasFound
		st.Sections = b.taskSections(tasks.Sections(t.found, tasks.ListScope("search"), tasks.SectionOptions{
			Now: b.now(), Env: env, WeekStart: b.weekStart(), HideDoneDays: tasks.HideDoneNever,
			Lists: t.source.Snapshot().Lists}), "", c.Scope(), true)
		if t.hasFound && len(st.Sections) == 0 {
			// The window words it (this client's own text).
			st.Empty = &TasksEmpty{Kind: emptySearch}
		}
	} else {
		st.Sections = b.taskSections(c.Sections(), c.Selected(), c.Scope(), false)
		if kind, title, body, empty := c.Empty(); empty {
			st.Empty = &TasksEmpty{Kind: int(kind), Title: title, Body: body}
		}
	}
	for _, cs := range c.Consents() {
		st.Consents = append(st.Consents, TaskConsent{Account: string(cs.AccountID), Text: cs.Text, Button: cs.Button,
			SignIn: cs.SignIn, Advice: cs.Advice})
	}
	f := c.NewForm()
	st.QuickAdd = TasksQuickAdd{Placeholder: tasks.QuickAddPlaceholder(tr), Enabled: f.ListID != "" && t.search == "",
		Busy: t.quickAddBusy, Serial: t.quickAddSerial}
	for _, k := range tasks.KeyHints(tr) {
		st.Keys = append(st.Keys, KeyHintText{Key: k.Key, Text: k.Text})
	}
	return st
}

// tasksSidebar is the sidebar's group as the window draws it.
func tasksSidebar(s tasks.Sidebar) TasksSidebarState {
	out := TasksSidebarState{Heading: s.Heading, ListsHeading: s.ListsHeading, Groups: []TaskGroupRow{},
		Lists: []TaskListEntry{}}
	for _, g := range s.Groups {
		row := TaskGroupRow{Scope: g.Scope.Key(), Title: g.Title, Overdue: g.Overdue > 0, Selected: g.Selected}
		if g.CountShown {
			row.Count = strconv.Itoa(g.Count)
		}
		out.Groups = append(out.Groups, row)
	}
	for _, l := range s.Lists {
		out.Lists = append(out.Lists, listEntry(l))
	}
	return out
}

// listEntry is a list's row.
func listEntry(l tasks.ListRow) TaskListEntry {
	e := TaskListEntry{Scope: l.Scope.Key(), ID: string(l.ID), Title: l.Title, Capsule: l.Capsule, Color: l.Color,
		Visible: l.Visible, ReadOnly: l.ReadOnly, IsDefault: l.IsDefault, Selected: l.Selected}
	if l.OpenCount > 0 {
		e.Count = strconv.Itoa(l.OpenCount)
	}
	return e
}

// openTasksShown counts the tasks the view lists that are not closed
// (the search's results while it shows).
func (b *Bridge) openTasksShown() int {
	n := 0
	if b.tasks.search != "" {
		for _, t := range b.tasks.found {
			if t.Status != api.TaskDone && t.Status != api.TaskCancelled {
				n++
			}
		}
		return n
	}
	for _, s := range b.ensureTasks().Sections() {
		for _, r := range s.Rows {
			if !r.Checked {
				n++
			}
		}
	}
	return n
}

// taskSections are sections with sel marked.
func (b *Bridge) taskSections(ss []tasks.Section, sel api.TaskID, scope tasks.Scope, searching bool) []TaskSection {
	out := make([]TaskSection, 0, len(ss))
	for _, s := range ss {
		sec := TaskSection{Kind: int(s.Kind), Title: s.Title, Rows: make([]TaskRow, 0, len(s.Rows))}
		for _, r := range s.Rows {
			row := taskRow(r, b.taskEnv().Tr)
			row.Selected = sel != "" && r.ID == sel
			row.Badge = tasks.ListBadge(r, scope, searching)
			sec.Rows = append(sec.Rows, row)
		}
		out = append(out, sec)
	}
	return out
}

// taskRow is a row as the window draws it.
func taskRow(r tasks.Row, tr tasks.Translator) TaskRow {
	out := TaskRow{ID: string(r.ID), Title: r.Title, Checked: r.Checked, Cancelled: r.Cancelled,
		CanToggle: r.CanToggle, ToggleNote: r.ToggleNote, Chips: []string{}, Due: r.Due, Overdue: r.Overdue,
		Important: r.Important, Color: r.Color, ListName: r.ListName, HasNotes: r.HasNotes, Subtasks: r.Subtasks}
	for _, ch := range r.Chips {
		out.Chips = append(out.Chips, ch.Text)
	}
	out.Menu = taskMenu(r, tr)
	return out
}

// taskMenu is a row's context menu: Done (checked on a done task; a pick
// switches it), Edit Task, Show in Mail, and Delete Task in its own group.
// Each is enabled as its key works (tasks.CanToggle, CanEdit, CanDelete;
// Show in Mail with a stored message).
func taskMenu(r tasks.Row, tr tasks.Translator) []TaskMenuItem {
	t := r.Task
	return []TaskMenuItem{
		{ID: "taskToggle", Label: tasks.MarkDone(tr), Enabled: r.CanToggle, Checked: r.Checked && !r.Cancelled},
		{ID: "taskEdit", Label: tasks.EditTask(tr), Enabled: tasks.CanEdit(t)},
		{ID: "taskShowInMail", Label: tasks.ShowInMail(tr), Enabled: t.Link != nil && t.Link.MessageID != ""},
		{ID: "taskDelete", Label: tr.T("Delete Task"), Enabled: tasks.CanDelete(t), Section: true},
	}
}

// --- The search --------------------------------------------------------------

// setTaskSearch is the search field's text in the Tasks view.
func (b *Bridge) setTaskSearch(text string) {
	text = board.CleanLine(text, 256)
	if text == b.tasks.search {
		return
	}
	if text == "" {
		b.clearTaskSearch()
		return
	}
	b.tasks.search = text
	b.runTaskSearch()
}

// runTaskSearch asks task.search for the text.
func (b *Bridge) runTaskSearch() {
	t := &b.tasks
	t.searchGen++
	gen := t.searchGen
	t.hasFound = false
	q := t.search
	b.tasksChanged()
	b.changed()
	b.TaskSource().Search(api.TaskSearchParams{Query: q, IncludeDone: true, Limit: tasksSearchLimit},
		func(r *api.TaskSearchResult, e *api.Error) {
			if gen != t.searchGen {
				return
			}
			t.found, t.hasFound = nil, true
			if e != nil {
				b.taskMessage(tasksctl.Message{Text: b.taskOptions().ErrorMessage(e)})
			} else if r != nil {
				t.found = r.Tasks
			}
			b.tasksChanged()
			b.changed()
		})
}

// clearTaskSearch ends the search.
func (b *Bridge) clearTaskSearch() {
	t := &b.tasks
	if t.search == "" && !t.hasFound {
		return
	}
	t.searchGen++
	t.search, t.found, t.hasFound = "", nil, false
	b.tasksChanged()
	b.changed()
}

// taskOf is a task the view or the search shows.
func (b *Bridge) taskOf(id api.TaskID) (api.Task, bool) {
	if b.tasks.ctl != nil {
		if r, ok := tasks.FindRow(b.tasks.ctl.Sections(), id); ok {
			return r.Task, true
		}
	}
	for _, t := range b.tasks.found {
		if t.ID == id {
			return t, true
		}
	}
	for _, t := range b.tasks.rangeTasks {
		if t.ID == id {
			return t, true
		}
	}
	if b.tasks.source != nil {
		return b.tasks.source.CachedTask(id)
	}
	return api.Task{}, false
}

// toggleTask is a check box: the view's rows through the controller,
// the search's and the calendar's lines through the source.
func (b *Bridge) toggleTask(id api.TaskID) bool {
	if c := b.tasks.ctl; c != nil && b.tasks.search == "" {
		if _, ok := tasks.FindRow(c.Sections(), id); ok {
			c.Toggle(id)
			return true
		}
	}
	t, ok := b.taskOf(id)
	if !ok || !tasks.CanToggle(t) {
		return false
	}
	b.TaskSource().Complete(t, !tasks.IsClosed(t), func(_ *api.Task, e *api.Error) {
		if e != nil {
			b.taskMessage(tasksctl.Message{Text: tasks.ToggleFailed(e, b.taskEnv().Tr)})
		}
	})
	return true
}

// --- The calendar's lines ----------------------------------------------------

// TaskLine is a day's line of tasks in the Week's all-day row and in a
// Month's cell (W2).
type TaskLine struct {
	// ID is the task the line shows ("" for the Month's count line).
	ID        string `json:"id"`
	Text      string `json:"text"`
	More      string `json:"more"`
	Checked   bool   `json:"checked"`
	CanToggle bool   `json:"canToggle"`
	Overdue   bool   `json:"overdue"`
	Color     string `json:"color"`
	// Tooltip names the task with its due text and list.
	Tooltip string `json:"tooltip"`
}

// rangeTaskDays are the tasks of [from, to) by day, nil while they load
// or with the preference off; the first ask for a range starts its
// load, whose answer publishes again.
func (b *Bridge) rangeTaskDays(from, to time.Time) map[api.Date][]api.Task {
	if !b.tasksInCalendar() {
		return nil
	}
	env := b.taskEnv()
	q := tasks.RangeQuery(from, to, env)
	key := string(q.From) + "/" + string(q.To)
	t := &b.tasks
	src := b.TaskSource()
	if ts, ok := src.CachedTasks(q); ok {
		t.rangeKey, t.rangeTasks = key, ts
	} else if t.rangeWant != key {
		t.rangeWant = key
		src.Tasks(q, func(ts []api.Task, e *api.Error) {
			if t.rangeWant != key || tasksdata.Superseded(e) {
				return
			}
			if e == nil {
				t.rangeKey, t.rangeTasks = key, ts
			}
			b.changed()
		})
	}
	if t.rangeKey != key {
		return nil
	}
	return tasks.ByDay(t.rangeTasks, env)
}

// taskSnapshotLists are the task lists known (none before the source).
func (b *Bridge) taskSnapshotLists() []api.TaskList {
	if b.tasks.source == nil {
		return nil
	}
	return b.tasks.source.Snapshot().Lists
}

// taskLine is a cell's line as the window draws it.
func (b *Bridge) taskLine(c tasks.CellLine) *TaskLine {
	l := &TaskLine{Text: c.Text, More: c.More, Checked: c.AllChecked}
	if r := c.Row; r != nil {
		l.ID, l.Checked, l.CanToggle, l.Overdue, l.Color = string(r.ID), r.Checked, r.CanToggle, r.Overdue, r.Color
		l.Tooltip = r.Title
		if r.Due != "" {
			l.Tooltip = calendar.Dot(l.Tooltip, r.Due, b.taskEnv().Tr)
		}
		if r.ListName != "" {
			l.Tooltip = calendar.Dot(l.Tooltip, r.ListName, b.taskEnv().Tr)
		}
	}
	return l
}

// weekTaskLines are the lines of the days of the Week or the Day, one per
// day (nil none).
func (b *Bridge) weekTaskLines(days []time.Time) []*TaskLine {
	if len(days) == 0 {
		return nil
	}
	by := b.rangeTaskDays(days[0], calendar.AddDays(days[len(days)-1], 1))
	if by == nil {
		return nil
	}
	lists := b.tasks.source.Snapshot().Lists
	out := make([]*TaskLine, len(days))
	some := false
	for i, d := range days {
		if c, ok := tasks.WeekCell(by[calendar.DateOf(d, b.loc)], lists, b.now(), b.taskEnv()); ok {
			out[i], some = b.taskLine(c), true
		}
	}
	if !some {
		return nil
	}
	return out
}

// --- The actions -------------------------------------------------------------

// revealTasks is the Tasks view asked for from outside the Calendar (the
// Board's line of today's tasks, the Assistant's card): the main window
// turns to it (showInCalendar), scope ("" the one on show) with task
// selected.
func (b *Bridge) revealTasks(scope string, task api.TaskID) bool {
	if b.stopped {
		return false
	}
	b.emit(eventShowInCalendar, struct{}{})
	taken, ok := b.tasksAction("tasksShow", Args{Scope: scope, Task: string(task)})
	return taken && ok
}

// tasksAction runs the tasks' actions (the names start with "task");
// false when the name is not one of them.
func (b *Bridge) tasksAction(name string, a Args) (taken, ok bool) {
	switch name {
	case "tasksShow":
		b.Enter()
		if a.Scope != "" {
			b.ensureTasks().SetScope(tasks.ParseScope(a.Scope))
			b.clearTaskSearch()
		}
		b.showTasks()
		if a.Task != "" {
			b.ensureTasks().Select(api.TaskID(a.Task))
		}
		return true, true
	case "tasksHide":
		// Calendar in the window's bar: back to the view calendar-view
		// holds.
		if !b.tasks.shown {
			return false, true
		}
		b.hideTasks()
		return true, true
	case "taskOpenFromCalendar":
		// A task's line in the Week or the Month: its detail over the
		// calendar.
		if a.Task == "" {
			return false, true
		}
		b.openTaskDetail(api.TaskID(a.Task))
		return true, true
	case "tasksSelect":
		b.ensureTasks().Select(api.TaskID(a.Task))
		return true, true
	case "tasksMoveSelection":
		b.ensureTasks().MoveSelection(a.Delta)
		return true, true
	case "taskToggle":
		return b.toggleTask(api.TaskID(a.Task)), true
	case "taskOpen":
		if a.Task == "" {
			return false, true
		}
		if c := b.ensureTasks(); b.tasks.search == "" {
			c.Select(api.TaskID(a.Task))
		}
		b.openTaskDetail(api.TaskID(a.Task))
		return true, true
	case "taskEdit":
		id := api.TaskID(a.Task)
		if id == "" {
			return false, true
		}
		focus := tasks.FieldTitle
		if a.Field == "due" {
			focus = tasks.FieldDue
		}
		b.openTaskEditor(tasksctl.EditorRequest{TaskID: id, Focus: focus})
		return true, true
	case "taskDelete":
		t, found := b.taskOf(api.TaskID(a.Task))
		if !found || !tasks.CanDelete(t) {
			return false, true
		}
		if c := b.tasks.ctl; c != nil {
			if _, inView := tasks.FindRow(c.Sections(), t.ID); inView {
				c.Delete(t.ID)
				return true, true
			}
		}
		b.deleteTaskAsked(t, ownerTasks)
		return true, true
	case "taskShowInMail":
		t, found := b.taskOf(api.TaskID(a.Task))
		if !found || t.Link == nil {
			return false, true
		}
		if t.Link.MessageID == "" {
			// Malachi Mail keeps no copy of the message: say so.
			b.emit(eventToast, textEvent{Text: tasks.MessageNotStored(b.taskEnv().Tr)})
			return false, true
		}
		b.showTaskMessage(t.Link.AccountID, t.Link.MessageID)
		return true, true
	case "taskCreateFromMessage":
		return b.createTaskFromMessage(api.AccountID(a.Account), api.MessageID(a.MessageID), a.Text), true
	case "tasksNew":
		b.ensureTasks().NewTask()
		return true, true
	case "tasksQuickAdd":
		return b.quickAdd(a.Text), true
	case "tasksSignIn":
		b.ensureTasks().SignIn(api.AccountID(a.Account))
		return true, true
	case "tasksSetVisible":
		if a.List == "" {
			return false, true
		}
		b.TaskSource().SetVisible(api.TaskListID(a.List), a.Visible)
		return true, true
	case "tasksSearch":
		b.setTaskSearch(a.Text)
		return true, true
	case "tasksClearSearch":
		b.clearTaskSearch()
		return true, true
	case "taskAlertActivated":
		return b.taskAlertActivated(a), true
	}
	if taken, isOurs := b.taskDetailAction(name, a); isOurs {
		return taken, true
	}
	if taken, isOurs := b.taskEditorAction(name, a); isOurs {
		return taken, true
	}
	if taken, isOurs := b.tasksPrefsAction(name, a); isOurs {
		return taken, true
	}
	return false, false
}

// quickAdd is the quick-add row's Enter.
func (b *Bridge) quickAdd(title string) bool {
	t := &b.tasks
	if t.quickAddBusy {
		return false
	}
	c := b.ensureTasks()
	f := c.NewForm()
	if f.ListID == "" || board.CleanLine(title, api.MaxTaskTitleBytes) == "" {
		return false
	}
	t.quickAddBusy = true
	b.tasksChanged()
	c.QuickAdd(board.CleanLine(title, api.MaxTaskTitleBytes), func(e *api.Error) {
		t.quickAddBusy = false
		if e == nil {
			t.quickAddSerial++
		}
		b.tasksChanged()
	})
	return true
}

// tasksKey is a key of the Calendar with the tasks: Ctrl+Shift+5 shows
// the Tasks view anywhere in the Calendar; while it shows, its keys go to
// its controller, Ctrl+Shift+1–4 leave it for another view, Escape
// closes its detail; nothing else of the calendar's keys runs there.
// taken: the key was used; handled: the tasks decided (no calendar key).
func (b *Bridge) tasksKey(p calendar.Press, a Args) (taken, handled bool) {
	tr := b.taskEnv().Tr
	if act, ok := tasks.KeyFor(p, tasks.KeyContext{InCalendar: true, InText: a.InText}, tr); ok && act == tasks.KeyTasksView {
		b.showTasks()
		return true, true
	}
	if !b.tasks.shown {
		return false, false
	}
	if p.Primary && p.Shift && p.Rune >= '1' && p.Rune <= '4' {
		v := calendar.Views[p.Rune-'1']
		b.setCalendarView(v)
		return true, true
	}
	if p.Special == calendar.SpecialEscape {
		if b.tasks.detail != nil {
			b.closeTaskDetail()
			return true, true
		}
		return false, true
	}
	if b.tasks.search != "" {
		// The results: Space, Return, e, d, Delete and m on the row the
		// window has selected come as actions of their own.
		return false, true
	}
	return b.ensureTasks().HandleKey(p, a.InText), true
}

// setCalendarView is a view chosen while the Tasks view may show.
func (b *Bridge) setCalendarView(v calendar.View) {
	if b.tasks.shown {
		b.hideTasks()
	}
	b.ctl.SetView(v)
	b.changed()
}

// stopTasks ends the tasks (Stop).
func (b *Bridge) stopTasks() {
	t := &b.tasks
	b.closeTaskDetail()
	b.closeTaskEditor()
	b.tasksPrefsLeave()
	if t.ctl != nil {
		t.ctl.Close()
	}
	if t.token != nil {
		t.token.Cancel()
		t.token = nil
	}
	if t.daemon != nil {
		t.daemon.Stop()
	}
}
