// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package tasksctl is the tasks' controllers, like calendarctl for the
// calendar: the Tasks view (TasksController), a task's detail
// (DetailController), the New Task / Edit Task window (EditorController)
// and the tasks' part of Preferences → Calendar (PreferencesController),
// over a tasksdata.DataSource. Pure Go without widgets: a client's view
// reads their models, calls their methods and answers their hooks
// (OnChange, OnQuestion, OnError, …). Every method runs on the main loop.
package tasksctl

import (
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// Answer is a question's answer (calendarctl's).
type Answer = calendarctl.Answer

// The answers.
const (
	AnswerCancel      = calendarctl.AnswerCancel
	AnswerConfirm     = calendarctl.AnswerConfirm
	AnswerAlternative = calendarctl.AnswerAlternative
)

// Question is what a controller asks, with where its answer goes.
type Question struct {
	calendar.Question
	Answer func(Answer)
}

// Message is a sentence a controller wants shown (a toast or a banner);
// Reload offers the button that shows the server's task.
type Message struct {
	Text   string
	Reload bool
}

// Options are what the controllers are made with.
type Options struct {
	Env  tasks.Env
	Now  func() time.Time
	Loop board.Loop
	// WeekStart is the locale's first day (This Week).
	WeekStart time.Weekday
	// RPCText is the client's text of an RPC error it has no sentence of.
	RPCText func(what string, err error) string
	// The two display settings of Preferences (W5), kept by the client
	// (its settings store); nil getters mean the defaults.
	TasksInCalendar    func() bool
	SetTasksInCalendar func(bool)
	HideDoneDays       func() int
	SetHideDoneDays    func(int)
}

// Clock is now.
func (o Options) Clock() time.Time {
	if o.Now == nil {
		return time.Now()
	}
	return o.Now()
}

// loc is the zone of the dates.
func (o Options) loc() *time.Location {
	if o.Env.Loc == nil {
		return time.Local
	}
	return o.Env.Loc
}

// hideDone is the "hide done tasks" setting.
func (o Options) hideDone() int {
	if o.HideDoneDays == nil {
		return tasks.DefaultHideDoneDays
	}
	return o.HideDoneDays()
}

// tasksInCalendar is the "tasks in week and month" setting.
func (o Options) tasksInCalendar() bool {
	if o.TasksInCalendar == nil {
		return tasks.DefaultTasksInCalendar
	}
	return o.TasksInCalendar()
}

// ErrorMessage is a refused write's sentence: the tasks' own, the
// preview's, else the client's RPC text.
func (o Options) ErrorMessage(e *api.Error) string {
	if e == nil {
		return ""
	}
	if tasksdata.IsPreview(e) {
		return tasks.PreviewOnly(o.Env.Tr)
	}
	if t, ok := tasks.ErrorText(e, o.Env.Tr); ok {
		return t
	}
	what := tasks.ViewTitle(o.Env.Tr)
	if o.RPCText == nil {
		return what
	}
	return o.RPCText(what, e)
}

// message is e as a Message, with Reload for a conflict.
func (o Options) message(e *api.Error) Message {
	return Message{Text: o.ErrorMessage(e), Reload: e != nil && e.Code == api.CodeTaskConflict}
}
