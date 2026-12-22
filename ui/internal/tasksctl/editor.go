// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasksctl

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The New Task / Edit Task window (W3, right): the form and what the user
// changed in it, Save (task.create and then board.linkTask for a task
// made from a case; task.update with only the changed fields), a
// conflict that Reload resolves by taking the server's task and putting
// the user's changed fields back over it, and the question when the
// window closes with changes.

// EditorController is the controller of one editor window.
type EditorController struct {
	source tasksdata.DataSource
	opts   Options

	id       api.TaskID
	task     *api.Task
	orig     tasks.Form
	form     tasks.Form
	changed  tasks.Field
	saving   bool
	conflict bool
	loadErr  *api.Error
	closed   bool

	OnChange   func()
	OnQuestion func(Question)
	OnError    func(Message)
	// OnSaved gets the saved task; OnClose closes the window.
	OnSaved func(api.Task)
	OnClose func()
}

// NewEditor is New Task with form (tasks.NewForm, FromMessage, …).
func NewEditor(source tasksdata.DataSource, opts Options, form tasks.Form) *EditorController {
	return &EditorController{source: source, opts: opts, orig: form, form: form}
}

// EditEditor is Edit Task of id; Start loads it.
func EditEditor(source tasksdata.DataSource, opts Options, id api.TaskID) *EditorController {
	return &EditorController{source: source, opts: opts, id: id}
}

// Start loads the task being edited (nothing for a new one).
func (c *EditorController) Start() {
	if c.id == "" {
		return
	}
	// A cached task without its notes (from a list) is not enough.
	if t, ok := c.source.CachedTask(c.id); ok && (t.Notes != "" || !t.HasNotes) {
		c.take(t)
	}
	c.source.Task(c.id, true, func(t *api.Task, e *api.Error) {
		if c.closed {
			return
		}
		if e != nil {
			c.loadErr = e
			c.notify()
			return
		}
		if c.changed == 0 {
			c.take(*t)
		} else {
			c.task = t
		}
		c.notify()
	})
}

// take makes t the task being edited, its form the original.
func (c *EditorController) take(t api.Task) {
	c.task = &t
	c.orig = tasks.FormOf(t, c.opts.Clock(), c.opts.Env)
	c.form = c.orig
}

func (c *EditorController) notify() {
	if c.OnChange != nil && !c.closed {
		c.OnChange()
	}
}

// Editing reports Edit Task (else New Task).
func (c *EditorController) Editing() bool { return c.id != "" }

// Title is the window's title.
func (c *EditorController) Title() string {
	if c.Editing() {
		return tasks.EditTask(c.opts.Env.Tr)
	}
	return tasks.NewTask(c.opts.Env.Tr)
}

// Ready reports the form can be shown (a task being edited arrived).
func (c *EditorController) Ready() bool { return !c.Editing() || c.task != nil }

// LoadFailed is the load's error ("" none).
func (c *EditorController) LoadFailed() string { return c.opts.ErrorMessage(c.loadErr) }

// Form is the form now.
func (c *EditorController) Form() tasks.Form { return c.form }

// Lists are the List field's choices.
func (c *EditorController) Lists() []api.TaskList {
	return tasks.ListChoices(c.form, c.source.Snapshot().Lists, c.Editing())
}

// ReminderChoices are the Remind field's choices with their texts.
func (c *EditorController) ReminderChoices() ([]tasks.ReminderChoice, []string) {
	cs := tasks.ReminderChoices(c.form)
	texts := make([]string, len(cs))
	for i, ch := range cs {
		texts[i] = tasks.ReminderChoiceTitle(ch, c.form, c.opts.Clock(), c.opts.Env)
	}
	return cs, texts
}

// KeepsTime reports a list that keeps a due time (else the time field
// is off).
func (c *EditorController) KeepsTime() bool {
	l, ok := c.source.Snapshot().List(c.form.ListID)
	return !ok || tasks.KeepsTime(l)
}

// Repeat is the read-only Repeat field and its note ("" none).
func (c *EditorController) Repeat() (text, note string) {
	if c.task == nil {
		return tasks.NoRepeat(c.opts.Env.Tr), ""
	}
	text = tasks.RepeatText(*c.task, c.opts.Clock(), c.opts.Env)
	if c.task.Recurrence != nil {
		note = tasks.RepeatFieldNote(c.opts.Env.Tr)
	}
	return text, note
}

func (c *EditorController) edit(f tasks.Field, change func(*tasks.Form)) {
	if c.saving {
		return
	}
	change(&c.form)
	c.changed |= f
	c.notify()
}

// SetTitle, SetList, SetDueDate, SetDueTime, SetReminder, SetImportance,
// SetNotes and RemoveMessage change the form.
func (c *EditorController) SetTitle(s string) {
	c.edit(tasks.ChangedTitle, func(f *tasks.Form) { f.Title = s })
}

// SetList chooses the list of a new task.
func (c *EditorController) SetList(id api.TaskListID) {
	if c.Editing() {
		return
	}
	c.edit(0, func(f *tasks.Form) {
		f.ListID = id
		if l, ok := c.source.Snapshot().List(id); ok && !tasks.KeepsTime(l) {
			f.SetDueTime("")
		}
	})
}

// SetDueDate sets the due date ("" none).
func (c *EditorController) SetDueDate(d api.Date) {
	c.edit(tasks.ChangedDue|tasks.ChangedReminder, func(f *tasks.Form) { f.SetDueDate(d) })
}

// SetDueTime sets the due time ("" the day).
func (c *EditorController) SetDueTime(t string) {
	c.edit(tasks.ChangedDue|tasks.ChangedReminder, func(f *tasks.Form) { f.SetDueTime(t) })
}

// SetReminder chooses a reminder.
func (c *EditorController) SetReminder(r tasks.ReminderChoice) {
	c.edit(tasks.ChangedReminder, func(f *tasks.Form) { f.Reminder = r })
}

// SetImportance chooses the importance.
func (c *EditorController) SetImportance(i api.TaskImportance) {
	c.edit(tasks.ChangedImportance, func(f *tasks.Form) { f.Importance = i })
}

// SetNotes sets the notes.
func (c *EditorController) SetNotes(s string) {
	c.edit(tasks.ChangedNotes, func(f *tasks.Form) { f.Notes = s })
}

// RemoveMessage is the ✕ of "From message".
func (c *EditorController) RemoveMessage() {
	c.edit(tasks.ChangedMessage, func(f *tasks.Form) { f.RemoveMessage() })
}

// Dirty reports changes Save would send.
func (c *EditorController) Dirty() bool {
	if !c.Editing() {
		return c.changed != 0
	}
	return c.task != nil && !tasks.EmptyPatch(c.form.Patch(c.orig, c.opts.Clock(), c.opts.Env))
}

// Problems are what Save refuses, as sentences.
func (c *EditorController) Problems() []string {
	var out []string
	for _, p := range tasks.Validate(c.form, c.validLists()) {
		out = append(out, tasks.ProblemText(p, c.opts.Env.Tr))
	}
	return out
}

// validLists are the lists the form may name: an edited task's own list
// counts as writable unless the task is read only.
func (c *EditorController) validLists() []api.TaskList {
	lists := c.source.Snapshot().Lists
	if c.Editing() && c.task != nil && !c.task.ReadOnly {
		out := make([]api.TaskList, len(lists))
		for i, l := range lists {
			if l.ID == c.task.ListID {
				l.ReadOnly = false
			}
			out[i] = l
		}
		return out
	}
	return lists
}

// CanSave reports Save works.
func (c *EditorController) CanSave() bool {
	return c.Ready() && !c.saving && !c.conflict && len(tasks.Validate(c.form, c.validLists())) == 0 &&
		(!c.Editing() || !c.task.ReadOnly)
}

// Saving reports a Save on its way.
func (c *EditorController) Saving() bool { return c.saving }

// Conflict reports a Save refused because the task changed elsewhere;
// Reload resolves it.
func (c *EditorController) Conflict() bool { return c.conflict }

// Save saves (Ctrl+Enter) and closes the window after a successful save.
func (c *EditorController) Save() { c.save(nil) }

func (c *EditorController) save(after func()) {
	if !c.CanSave() {
		return
	}
	if after == nil {
		after = c.close
	}
	now := c.opts.Clock()
	if c.Editing() {
		patch := c.form.Patch(c.orig, now, c.opts.Env)
		if tasks.EmptyPatch(patch) {
			after()
			return
		}
		c.saving = true
		c.notify()
		c.source.Update(api.TaskUpdateParams{TaskID: c.id, Version: c.task.Version, Task: patch}, func(t *api.Task, e *api.Error) {
			c.saved(t, e, after)
		})
		return
	}
	c.saving = true
	c.notify()
	f := c.form
	c.source.Create(api.TaskCreateParams{ListID: f.ListID, Task: f.Input(now, c.opts.Env), Message: f.Message}, func(t *api.Task, e *api.Error) {
		if e == nil && t != nil && f.Case != nil {
			p := *f.Case
			p.TaskID = t.ID
			c.source.LinkCase(p, func(le *api.Error) {
				if le != nil && c.OnError != nil {
					c.OnError(c.opts.message(le))
				}
			})
		}
		c.saved(t, e, after)
	})
}

func (c *EditorController) saved(t *api.Task, e *api.Error, after func()) {
	c.saving = false
	if e != nil {
		if e.Code == api.CodeTaskConflict {
			c.conflict = true
		}
		if c.OnError != nil {
			c.OnError(c.opts.message(e))
		}
		c.notify()
		return
	}
	if t != nil && c.OnSaved != nil {
		c.OnSaved(*t)
	}
	c.changed = 0
	if t != nil && c.Editing() {
		c.take(*t)
	}
	after()
}

// Reload resolves a conflict: the server's task, with the fields the user
// changed put back over it; Save then sends them against its version.
func (c *EditorController) Reload() {
	server, ok := c.source.CachedTask(c.id)
	if !ok {
		c.source.Task(c.id, true, func(t *api.Task, e *api.Error) {
			if e != nil {
				if c.OnError != nil {
					c.OnError(c.opts.message(e))
				}
				return
			}
			c.reloadFrom(*t)
		})
		return
	}
	c.reloadFrom(server)
}

func (c *EditorController) reloadFrom(server api.Task) {
	mine := c.form
	c.task = &server
	c.orig = tasks.FormOf(server, c.opts.Clock(), c.opts.Env)
	c.form = tasks.Merge(c.orig, mine, c.changed)
	c.conflict = false
	c.notify()
}

// Close is Escape or the window's close button: with changes it asks
// Save, Discard or Cancel; closed tells whether the window goes.
func (c *EditorController) Close(closed func(bool)) {
	report := func(b bool) {
		if closed != nil {
			closed(b)
		}
	}
	if c.saving {
		report(false)
		return
	}
	if !c.Dirty() || c.OnQuestion == nil {
		c.close()
		report(true)
		return
	}
	q := tasks.CloseQuestion(c.Editing(), c.opts.Env.Tr)
	c.OnQuestion(Question{Question: q, Answer: func(a Answer) {
		switch a {
		case AnswerConfirm:
			if !c.CanSave() {
				report(false)
				return
			}
			c.save(func() {
				c.close()
				report(true)
			})
		case AnswerAlternative:
			c.close()
			report(true)
		default:
			report(false)
		}
	}})
}

func (c *EditorController) close() {
	if c.closed {
		return
	}
	c.closed = true
	if c.OnClose != nil {
		c.OnClose()
	}
}
