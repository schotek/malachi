// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasksctl

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// A task's detail (W3, left): task.get with the notes and the link, kept
// current while it is open, closed when the task is gone.

// DetailController is the controller of one task's detail.
type DetailController struct {
	source tasksdata.DataSource
	opts   Options
	id     api.TaskID
	token  *board.ObserverToken
	task   *api.Task
	err    *api.Error
	closed bool

	OnChange      func()
	OnClose       func()
	OnQuestion    func(Question)
	OnError       func(Message)
	OnOpenEditor  func(EditorRequest)
	OnShowMessage func(account api.AccountID, message api.MessageID)
}

// NewDetailController is the detail of id.
func NewDetailController(source tasksdata.DataSource, opts Options, id api.TaskID) *DetailController {
	return &DetailController{source: source, opts: opts, id: id}
}

// Start loads the task and follows its changes.
func (c *DetailController) Start() {
	if c.token != nil {
		return
	}
	if t, ok := c.source.CachedTask(c.id); ok {
		c.task = &t
	}
	c.token = c.source.Observe(func(ch tasksdata.Change) {
		switch {
		case ch.Kind == tasksdata.ChangeTask && ch.Task == c.id:
			if t, ok := c.source.CachedTask(c.id); ok {
				c.task = &t
				c.notify()
			}
		case ch.Kind == tasksdata.ChangeTasks:
			c.load()
		}
	})
	c.load()
}

func (c *DetailController) load() {
	c.source.Task(c.id, true, func(t *api.Task, e *api.Error) {
		if c.closed {
			return
		}
		if e != nil {
			if e.Code == api.CodeTaskNotFound {
				c.Close()
				return
			}
			c.err = e
			c.notify()
			return
		}
		c.task, c.err = t, nil
		c.notify()
	})
}

// Close stops following the task and tells OnClose.
func (c *DetailController) Close() {
	if c.closed {
		return
	}
	c.closed = true
	if c.token != nil {
		c.token.Cancel()
	}
	if c.OnClose != nil {
		c.OnClose()
	}
}

func (c *DetailController) notify() {
	if c.OnChange != nil && !c.closed {
		c.OnChange()
	}
}

// Detail is the detail's content; false before the task arrived.
func (c *DetailController) Detail() (tasks.Detail, bool) {
	if c.task == nil {
		return tasks.Detail{}, false
	}
	return tasks.DetailOf(*c.task, c.source.Snapshot().Lists, c.opts.Clock(), c.opts.Env), true
}

// Failed is the load's error ("" none).
func (c *DetailController) Failed() string { return c.opts.ErrorMessage(c.err) }

// Toggle is the check box (Space).
func (c *DetailController) Toggle() {
	if c.task == nil || !tasks.CanToggle(*c.task) {
		return
	}
	c.source.Complete(*c.task, !tasks.IsClosed(*c.task), func(t *api.Task, e *api.Error) {
		if e != nil {
			if c.OnError != nil {
				c.OnError(Message{Text: tasks.ToggleFailed(e, c.opts.Env.Tr), Reload: e.Code == api.CodeTaskConflict})
			}
			c.notify()
			return
		}
		if t != nil && !c.closed {
			keep := c.task
			nt := *t
			if keep != nil && nt.Notes == "" && len(nt.Links) == 0 {
				nt.Notes, nt.Links = keep.Notes, keep.Links
			}
			c.task = &nt
			c.notify()
		}
	})
}

// Edit opens the editor (e).
func (c *DetailController) Edit() {
	if c.task == nil || !tasks.CanEdit(*c.task) || c.OnOpenEditor == nil {
		return
	}
	c.OnOpenEditor(EditorRequest{TaskID: c.id, Focus: tasks.FieldTitle})
}

// ShowInMail shows the message the task was made from (m).
func (c *DetailController) ShowInMail() {
	if c.task == nil || c.task.Link == nil || c.task.Link.MessageID == "" || c.OnShowMessage == nil {
		return
	}
	c.OnShowMessage(c.task.Link.AccountID, c.task.Link.MessageID)
}

// Delete asks and deletes the task; the detail closes after.
func (c *DetailController) Delete() {
	if c.task == nil || !tasks.CanDelete(*c.task) {
		return
	}
	deleteTask(c.source, c.opts, *c.task, c.OnQuestion, c.OnError, c.Close)
}
