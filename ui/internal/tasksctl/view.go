// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasksctl

import (
	"strings"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The Tasks view (W1): the sidebar's group, the list's sections for the
// chosen scope, the selection (kept across every refresh by id, else the
// next row), the check boxes, the quick-add row, the keys, and what opens
// from here (the detail, the editor, the message in Mail).

// EditorRequest is what the view asks the client to open in the editor.
type EditorRequest struct {
	// TaskID is the task to edit; "" for a new task with Form.
	TaskID api.TaskID
	Form   tasks.Form
	// Focus is the field the editor opens at (FieldDue for the key d).
	Focus tasks.FieldLabel
}

// Consent is a Microsoft account whose tasks need a new permission (W5).
type Consent struct {
	AccountID api.AccountID
	Text      string
	// Button is Allow Tasks…; SignIn false means the sign-in is not the
	// daemon's (Advice says where).
	Button string
	SignIn bool
	Advice string
}

// TasksController is the Tasks view's controller.
type TasksController struct {
	source tasksdata.DataSource
	opts   Options
	token  *board.ObserverToken

	scope    tasks.Scope
	tasks    []api.Task
	loaded   bool
	failed   *api.Error
	sections []tasks.Section
	order    []api.TaskID
	selected api.TaskID
	gen      int

	// OnChange: the sidebar, the sections, the selection or the state
	// changed.
	OnChange func()
	// OnQuestion asks (Delete).
	OnQuestion func(Question)
	// OnError shows a refused write.
	OnError func(Message)
	// OnOpenDetail opens a task's detail; OnOpenEditor the editor.
	OnOpenDetail func(api.TaskID)
	OnOpenEditor func(EditorRequest)
	// OnShowMessage shows a message in Mail.
	OnShowMessage func(account api.AccountID, message api.MessageID)
	// OnSignIn starts the tasks' sign-in of an account (Allow Tasks…).
	OnSignIn func(api.AccountID)
}

// NewTasksController is the view's controller over source; Start begins.
func NewTasksController(source tasksdata.DataSource, opts Options, scope tasks.Scope) *TasksController {
	return &TasksController{source: source, opts: opts, scope: scope}
}

// Start observes the source and loads the scope.
func (c *TasksController) Start() {
	if c.token != nil {
		return
	}
	c.token = c.source.Observe(c.changed)
	c.load()
}

// Close stops observing.
func (c *TasksController) Close() {
	if c.token != nil {
		c.token.Cancel()
		c.token = nil
	}
	c.gen++
}

func (c *TasksController) changed(ch tasksdata.Change) {
	switch ch.Kind {
	case tasksdata.ChangeSnapshot:
		c.rebuild()
		c.notify()
		if !c.loaded && c.source.Snapshot().Phase == tasksdata.PhaseReady {
			c.load()
		}
	case tasksdata.ChangeTasks:
		c.load()
	case tasksdata.ChangeError:
		if ch.Task != "" && c.OnError != nil {
			c.OnError(Message{Text: tasks.ToggleFailed(ch.Err, c.opts.Env.Tr), Reload: ch.Err != nil && ch.Err.Code == api.CodeTaskConflict})
		}
	}
}

func (c *TasksController) notify() {
	if c.OnChange != nil {
		c.OnChange()
	}
}

// load asks the scope's queries: the cached answers at once, then the
// source's.
func (c *TasksController) load() {
	c.gen++
	gen := c.gen
	qs := tasks.Queries(c.scope)
	if all, ok := c.cached(qs); ok {
		c.tasks, c.loaded, c.failed = all, true, nil
		c.rebuild()
		c.notify()
	}
	results := make([][]api.Task, len(qs))
	left := len(qs)
	var failed *api.Error
	for i, q := range qs {
		c.source.Tasks(q, func(ts []api.Task, e *api.Error) {
			if gen != c.gen || tasksdata.Superseded(e) {
				return
			}
			results[i] = ts
			if e != nil && failed == nil {
				failed = e
			}
			if left--; left > 0 {
				return
			}
			if failed != nil {
				c.failed = failed
				if !c.loaded {
					c.notify()
				}
				return
			}
			var all []api.Task
			for _, r := range results {
				all = append(all, r...)
			}
			c.tasks, c.loaded, c.failed = all, true, nil
			c.rebuild()
			c.notify()
		})
	}
}

func (c *TasksController) cached(qs []api.TaskListParams) ([]api.Task, bool) {
	var all []api.Task
	for _, q := range qs {
		ts, ok := c.source.CachedTasks(q)
		if !ok {
			return nil, false
		}
		all = append(all, ts...)
	}
	return all, true
}

// rebuild makes the sections and reconciles the selection.
func (c *TasksController) rebuild() {
	snap := c.source.Snapshot()
	c.sections = tasks.Sections(c.tasks, c.scope, tasks.SectionOptions{Now: c.opts.Clock(), Env: c.opts.Env,
		WeekStart: c.opts.WeekStart, HideDoneDays: c.opts.hideDone(), Lists: snap.Lists})
	order := tasks.RowOrder(c.sections)
	c.selected = tasks.Reconcile(c.order, order, c.selected)
	c.order = order
}

// Scope is what the view shows.
func (c *TasksController) Scope() tasks.Scope { return c.scope }

// SetScope shows a smart group or a list (the sidebar); the selection is
// dropped.
func (c *TasksController) SetScope(s tasks.Scope) {
	if s == c.scope {
		return
	}
	c.scope, c.selected, c.order, c.tasks, c.loaded, c.failed = s, "", nil, nil, false, nil
	c.sections = nil
	c.notify()
	c.load()
}

// Sidebar is the sidebar's Tasks group.
func (c *TasksController) Sidebar() tasks.Sidebar {
	snap := c.source.Snapshot()
	return tasks.SidebarOf(snap.Lists, snap.Counts, c.scope, c.opts.Env.Tr)
}

// SetVisible is a list's checkbox in the sidebar.
func (c *TasksController) SetVisible(id api.TaskListID, visible bool) {
	c.source.SetVisible(id, visible)
}

// Title is the view's heading: the group's or the list's name.
func (c *TasksController) Title() string {
	if c.scope.List != "" {
		if l, ok := c.source.Snapshot().List(c.scope.List); ok {
			return tasks.ListName(l, c.opts.Env.Tr)
		}
	}
	return tasks.GroupTitle(c.scope.Group, c.opts.Env.Tr)
}

// Sections are the list's sections.
func (c *TasksController) Sections() []tasks.Section { return c.sections }

// Empty is why the view has no rows; false when it has some.
func (c *TasksController) Empty() (kind tasks.EmptyKind, title, body string, empty bool) {
	if len(c.sections) > 0 {
		return 0, "", "", false
	}
	if !c.loaded && c.failed != nil {
		// The load failed: Failed says why there is no row, and nothing
		// is loading any more.
		return 0, "", "", false
	}
	tr := c.opts.Env.Tr
	snap := c.source.Snapshot()
	switch {
	case snap.Phase == tasksdata.PhaseUnavailable:
		kind = tasks.EmptyNoBackend
	case !c.loaded:
		kind = tasks.EmptyLoading
	case c.scope.List != "":
		if l, ok := snap.List(c.scope.List); ok && !l.Visible {
			kind = tasks.EmptyHidden
		}
	}
	key := ""
	for _, k := range tasks.Keys(tr) {
		if k.Action == tasks.KeyNew {
			key = tasks.KeyLabel(k, tr)
		}
	}
	return kind, tasks.EmptyTitle(kind, c.scope, tr), tasks.EmptyBody(kind, key, tr), true
}

// Failed is the error of the last load that failed ("" none).
func (c *TasksController) Failed() string {
	if c.failed == nil {
		return ""
	}
	return c.opts.ErrorMessage(c.failed)
}

// Consents are the banners of the accounts whose tasks need a permission.
func (c *TasksController) Consents() []Consent {
	snap := c.source.Snapshot()
	tr := c.opts.Env.Tr
	var out []Consent
	for _, a := range snap.Accounts {
		if a.Status != api.TaskSyncConsentRequired {
			continue
		}
		who := snap.AccountLabel(a.AccountID)
		cs := Consent{AccountID: a.AccountID, Text: tasks.ConsentBanner(who, tr), Button: tasks.AllowTasks(tr), SignIn: true}
		if acc, ok := snap.MailAccount(a.AccountID); ok && acc.Config.Graph != nil && acc.Config.Graph.Source == api.GraphSourceGOA {
			cs.SignIn, cs.Button, cs.Advice = false, "", tasks.ConsentOnline(tr)
		}
		out = append(out, cs)
	}
	return out
}

// SignIn is a consent banner's button.
func (c *TasksController) SignIn(id api.AccountID) {
	if c.OnSignIn != nil {
		c.OnSignIn(id)
	}
}

// Selected is the selected task ("" none).
func (c *TasksController) Selected() api.TaskID { return c.selected }

// Select selects a row ("" none).
func (c *TasksController) Select(id api.TaskID) {
	if id != "" {
		if _, ok := tasks.FindRow(c.sections, id); !ok {
			return
		}
	}
	if id == c.selected {
		return
	}
	c.selected = id
	c.notify()
}

// MoveSelection is ↑/↓ (and k/j).
func (c *TasksController) MoveSelection(delta int) {
	c.Select(tasks.MoveSelection(c.order, c.selected, delta))
}

// row is the row of id.
func (c *TasksController) row(id api.TaskID) (tasks.Row, bool) { return tasks.FindRow(c.sections, id) }

// Toggle is a row's check box: done or not done at once, back with a
// sentence when the daemon refuses.
func (c *TasksController) Toggle(id api.TaskID) {
	r, ok := c.row(id)
	if !ok || !r.CanToggle {
		return
	}
	c.source.Complete(r.Task, !r.Checked, nil)
}

// Delete asks and deletes a task.
func (c *TasksController) Delete(id api.TaskID) {
	r, ok := c.row(id)
	if !ok || !tasks.CanDelete(r.Task) {
		return
	}
	deleteTask(c.source, c.opts, r.Task, c.OnQuestion, c.OnError, nil)
}

// deleteTask asks q and deletes t; after runs once it is gone.
func deleteTask(source tasksdata.DataSource, opts Options, t api.Task, ask func(Question), fail func(Message), after func()) {
	q := tasks.DeleteQuestion(t, source.Snapshot().Lists, opts.Env.Tr)
	run := func(a Answer) {
		if a != AnswerConfirm {
			return
		}
		source.Delete(api.TaskDeleteParams{TaskID: t.ID, Version: t.Version}, func(e *api.Error) {
			if e != nil && e.Code != api.CodeTaskNotFound {
				if fail != nil {
					fail(opts.message(e))
				}
				return
			}
			if after != nil {
				after()
			}
		})
	}
	if ask == nil {
		return
	}
	ask(Question{Question: q, Answer: run})
}

// OpenDetail opens a task's detail (Return).
func (c *TasksController) OpenDetail(id api.TaskID) {
	if _, ok := c.row(id); ok && c.OnOpenDetail != nil {
		c.OnOpenDetail(id)
	}
}

// Edit opens a task in the editor at field (e, d).
func (c *TasksController) Edit(id api.TaskID, focus tasks.FieldLabel) {
	r, ok := c.row(id)
	if !ok || !tasks.CanEdit(r.Task) || c.OnOpenEditor == nil {
		return
	}
	c.OnOpenEditor(EditorRequest{TaskID: id, Focus: focus})
}

// ShowInMail shows the task's message (m).
func (c *TasksController) ShowInMail(id api.TaskID) {
	r, ok := c.row(id)
	if !ok || r.Task.Link == nil || r.Task.Link.MessageID == "" || c.OnShowMessage == nil {
		return
	}
	c.OnShowMessage(r.Task.Link.AccountID, r.Task.Link.MessageID)
}

// NewForm is New Task's form in the scope: the list's, else the default
// list; due today in the Today group.
func (c *TasksController) NewForm() tasks.Form {
	lists := c.source.Snapshot().Lists
	writable := tasks.WritableLists(lists)
	id := tasks.DefaultList(lists)
	if _, ok := tasks.ListOf(writable, c.scope.List); ok {
		id = c.scope.List
	}
	if _, ok := tasks.ListOf(writable, id); !ok {
		id = ""
		if len(writable) > 0 {
			id = writable[0].ID
		}
	}
	f := tasks.NewForm(id)
	if c.scope.List == "" && c.scope.Group == api.TaskGroupToday {
		f.DueDate = calendar.DateOf(c.opts.Clock(), c.opts.loc())
	}
	return f
}

// NewTask opens New Task (n, +).
func (c *TasksController) NewTask() {
	if c.OnOpenEditor != nil {
		c.OnOpenEditor(EditorRequest{Form: c.NewForm(), Focus: tasks.FieldTitle})
	}
}

// QuickAdd creates a task with title in the scope's list (the row under
// the list, W1): the words are never read for a date; done gets the
// error (nil after it was made).
func (c *TasksController) QuickAdd(title string, done func(*api.Error)) {
	f := c.NewForm()
	f.Title = strings.TrimSpace(title)
	if f.Title == "" || f.ListID == "" {
		return
	}
	in := f.Input(c.opts.Clock(), c.opts.Env)
	c.source.Create(api.TaskCreateParams{ListID: f.ListID, Task: in}, func(t *api.Task, e *api.Error) {
		if e != nil && c.OnError != nil {
			c.OnError(c.opts.message(e))
		}
		if e == nil && t != nil {
			c.selected = t.ID
		}
		if done != nil {
			done(e)
		}
	})
}

// HandleKey acts on a key press of the view; inText: the keyboard is in
// a text field. False when the key is not the view's.
func (c *TasksController) HandleKey(p calendar.Press, inText bool) bool {
	a, ok := tasks.KeyFor(p, tasks.KeyContext{InTasks: true, InCalendar: true, InText: inText, Selected: c.selected != ""}, c.opts.Env.Tr)
	if !ok {
		return false
	}
	id := c.selected
	switch a {
	case tasks.KeyTasksView:
		return false
	case tasks.KeyNew:
		c.NewTask()
	case tasks.KeyToggle:
		c.Toggle(id)
	case tasks.KeyDetail:
		c.OpenDetail(id)
	case tasks.KeyEdit:
		c.Edit(id, tasks.FieldTitle)
	case tasks.KeyDue:
		c.Edit(id, tasks.FieldDue)
	case tasks.KeyDelete:
		c.Delete(id)
	case tasks.KeyShowInMail:
		c.ShowInMail(id)
	case tasks.KeySelectPrevious:
		c.MoveSelection(-1)
	case tasks.KeySelectNext:
		c.MoveSelection(1)
	case tasks.KeyEscape:
		return false
	}
	return true
}

// Rebuild makes the sections again from the tasks it has (a display
// setting changed, as "Hide done tasks").
func (c *TasksController) Rebuild() {
	c.rebuild()
	c.notify()
}
