// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"encoding/json"
	"os"
	"time"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
	"github.com/schotek/malachi/ui/internal/tasksdata"
	"github.com/schotek/malachi/ui/internal/widget"
)

// The tasks of the GTK window (docs/plans/tasks.md; the Omarchy client,
// omarchy/gobridge/tasks*.go, is the reference of the behaviour). One
// source for the window, made on the first ask, and its views: the Tasks
// view (tasks_page.go), a task's detail (tasks_detail.go) and the New
// Task / Edit Task window (task_editor.go), all thin over
// ui/internal/tasks, tasksdata and tasksctl.
//
// The Tasks view is a page of the window's mode stack beside the
// Calendar's, shown while the window is in Calendar mode: board.Mode has
// no value of its own for it (its values and board-start-mode keep their
// meaning), the mode switches have a "tasks" toggle after Calendar, and
// the window's mode stays board.ModeCalendar while the view shows, so the
// mail's gates hold as in the Calendar. calendar-tasks-view remembers it
// as the Omarchy client does: written true when the view shows, false
// when the Calendar is chosen instead (its toggle, Ctrl+3, a view's key,
// Show in Calendar); leaving for Mail or the Board keeps it, and a window
// whose start lands in the Calendar shows the Tasks view while it is true
// (decideStart, window.go).
//
// The API for the rest of the window (the parts of later waves: Create
// Task… from a message, the Board's Add to Tasks…, the assistant's card,
// the calendar's task lines, Preferences and the reminders):
//
//	w.tasksSource()                  the source (its Snapshot, Observe, writes)
//	w.taskOptions()                  the controllers' options
//	w.openTaskEditor(r)              New Task (r.TaskID "") or Edit Task; one
//	                                 editor at a time, the same task's raised
//	w.openTaskEditorWith(r, saved)   … with saved called after a save
//	w.openTaskDetail(id)             the detail, beside the task's row
//	w.openTaskDetailAt(id, anchor)   … pointing at anchor (a widget of the
//	                                 Tasks or the Calendar page)
//	w.revealTasks(scope, id)         the Tasks view at scope, id selected
//	w.showTasks(), w.hideTasks()     the view shown, left for the calendar's

// tasksSamplesEnv is tasksdata.SamplesEnv (MALACHI_TASKS_SAMPLES): the
// invented tasks over a daemon; MALACHI_CALENDAR_SAMPLES brings them too.
var tasksSamples = os.Getenv(tasksdata.SamplesEnv) == "1"

// tasksSearchLimit bounds task.search's answer (the Omarchy client's).
const tasksSearchLimit = 200

// windowTasks are the window's tasks: the source and what shows them.
type windowTasks struct {
	source tasksdata.DataSource
	daemon *tasksdata.DaemonSource
	token  *board.ObserverToken
	// shown: the Tasks view is the mode stack's page.
	shown  bool
	page   *tasksPage
	detail *taskDetail
	editor *taskEditor
	// lines are the calendar's lines of tasks (calendar_tasks.go).
	lines calendarTaskRange
	// links are the ways in from Mail and the Board (tasks_links.go).
	links taskLinks
}

// taskOptions are the options of every tasks controller of the window.
// The display preferences (tasks in the calendar, hide done tasks after)
// are the gschema's keys (calendar_tasks.go).
func (w *Window) taskOptions() tasksctl.Options {
	return tasksctl.Options{
		Env: w.calendarEnv(), Loop: glibLoop{}, WeekStart: w.dateWeekStart, RPCText: widget.RPCErrorText,
		TasksInCalendar: w.tasksInCalendar, SetTasksInCalendar: w.setTasksInCalendar,
		HideDoneDays: w.tasksHideDoneDays, SetHideDoneDays: w.setTasksHideDoneDays,
	}
}

// tasksSource is the window's tasks source, made and started on the first
// ask: the samples (their writes change them, so a preview can be tried)
// with MALACHI_TASKS_SAMPLES=1 or MALACHI_CALENDAR_SAMPLES=1 or without a
// client, else the daemon's over the window's client.
func (w *Window) tasksSource() tasksdata.DataSource {
	t := &w.cal.tasks
	if t.source != nil {
		return t.source
	}
	if tasksSamples || calendarSamples || w.client == nil {
		m := tasksdata.NewSampleSource(time.Now(), time.Local, glibLoop{})
		m.EmulatesWrites = true
		t.source = m
	} else {
		d := tasksdata.NewDaemonSource(w.client, glibLoop{}, tasksdata.DaemonOptions{Loc: time.Local, Log: w.log})
		t.daemon, t.source = d, d
		d.Start()
	}
	t.token = t.source.Observe(w.tasksSourceChanged)
	return t.source
}

// tasksSourceChanged follows the source: the search asks again when the
// tasks changed.
func (w *Window) tasksSourceChanged(ch tasksdata.Change) {
	w.calendarTasksSourceChanged(ch)
	p := w.cal.tasks.page
	if p == nil {
		return
	}
	switch ch.Kind {
	case tasksdata.ChangeTasks:
		if p.search != "" {
			p.runSearch()
		}
	case tasksdata.ChangeSnapshot:
		p.apply()
	}
}

// tasksNotification hands notify.tasksChanged and notify.taskAlert to the
// source, if one was made.
func (w *Window) tasksNotification(method string, params json.RawMessage) {
	if s := w.cal.tasks.source; s != nil || method == api.NotifyTaskAlert {
		// A reminder makes the source: it goes to the desktop.
		w.tasksSource().Handle(method, params)
	}
}

// tasksAccountsChanged: the daemon's tasks source lists the accounts again.
func (w *Window) tasksAccountsChanged() {
	if d := w.cal.tasks.daemon; d != nil {
		d.AccountsChanged()
	}
}

// tasksConnectionChanged: the daemon's tasks source loads again.
func (w *Window) tasksConnectionChanged(connected bool) {
	if d := w.cal.tasks.daemon; d != nil {
		d.ConnectionChanged(connected)
	}
}

// signInScopes are what a browser sign-in asks for besides the mail
// (startBrowserSignIn, sync.go).
type signInScopes struct {
	Calendar, Tasks bool
}

// tasksSignIn is a tasks consent banner's Allow Tasks…: the account's
// sign-in in the browser with the tasks scope (account.oauthStart tasks:
// true). The daemon completes it and announces it; the source follows.
func (w *Window) tasksSignIn(id api.AccountID) {
	if tasksSamples || calendarSamples || w.client == nil {
		w.Toast(tasks.PreviewOnly(i18n.Tr))
		return
	}
	w.startBrowserSignIn(id, "", signInScopes{Tasks: true})
}

// tasksMessage shows a controller's sentence as a toast.
func (w *Window) tasksMessage(m tasksctl.Message) {
	if m.Text != "" {
		w.Toast(m.Text)
	}
}

// askTaskQuestion asks a tasks question on parent (the window when nil):
// the Delete question with Cancel the default and the confirmation
// destructive, as the calendar's (askEventQuestion's responses).
func (w *Window) askTaskQuestion(q tasksctl.Question) {
	w.askEventQuestion(q.Question, func(a tasksctl.Answer) {
		if q.Answer != nil {
			q.Answer(a)
		}
	})
}

// showTaskMessage is Show in Mail of a task: the window in Mail with the
// message selected in its folder, as Show Invitation in Mail.
func (w *Window) showTaskMessage(account api.AccountID, message api.MessageID) {
	if message == "" {
		w.Toast(tasks.MessageNotStored(i18n.Tr))
		return
	}
	w.closeTaskDetail()
	if tasksSamples || calendarSamples || w.client == nil {
		w.Toast(tasks.PreviewOnly(i18n.Tr))
		return
	}
	w.showInvitationInMail(api.MessageRef{AccountID: account, MessageID: message})
}

// showTasks shows the Tasks view: the window in Calendar mode with the
// view's page (the mode switches' Tasks toggle, Ctrl+Shift+5).
func (w *Window) showTasks() {
	if w.mode != board.ModeCalendar {
		w.setModeTo(board.ModeCalendar, true)
		if w.mode != board.ModeCalendar {
			return
		}
	}
	p := w.ensureTasksPage()
	t := &w.cal.tasks
	if !t.shown {
		t.shown = true
		w.closeEventDetail()
	}
	if w.settings != nil {
		w.settings.SetCalendarTasksView(true)
	}
	w.modeStack.SetVisibleChildName(tasks.ViewNick)
	w.syncModeSwitches(board.ModeCalendar)
	p.apply()
	p.focusList()
}

// hideTasks shows the calendar's page again in Calendar mode (its
// toggle, Ctrl+3, a view's key, Show in Calendar).
func (w *Window) hideTasks() {
	w.forgetTasksView()
	if !w.cal.tasks.shown {
		return
	}
	w.leaveTasks()
	if w.mode == board.ModeCalendar {
		w.modeStack.SetVisibleChildName(board.ModeCalendar.Nick())
		w.syncModeSwitches(board.ModeCalendar)
	}
}

// forgetTasksView writes calendar-tasks-view false: the Calendar was
// chosen instead of the Tasks view.
func (w *Window) forgetTasksView() {
	if w.settings != nil {
		w.settings.SetCalendarTasksView(false)
	}
}

// tasksViewStored reports calendar-tasks-view: the Tasks view shown last.
func (w *Window) tasksViewStored() bool {
	return w.settings != nil && w.settings.CalendarTasksView()
}

// startMode enters the mode the window's start decided (decideStart): the
// Calendar at the Tasks view when it was shown last.
func (w *Window) startMode(m board.Mode) {
	if m == board.ModeCalendar && w.tasksViewStored() {
		w.showTasks()
		return
	}
	w.setMode(m)
}

// leaveTasks is the view left (another mode, the calendar's page): its
// detail closes and its search ends; the scope and the selection stay;
// calendar-tasks-view stays as it is.
func (w *Window) leaveTasks() {
	t := &w.cal.tasks
	if !t.shown {
		return
	}
	t.shown = false
	w.closeTaskDetail()
	if p := t.page; p != nil {
		p.endSearch()
	}
}

// revealTasks shows the Tasks view at scope with task selected ("" none).
func (w *Window) revealTasks(scope tasks.Scope, task api.TaskID) {
	w.showTasks()
	p := w.cal.tasks.page
	if p == nil || w.mode != board.ModeCalendar {
		return
	}
	p.endSearch()
	p.ctl.SetScope(scope)
	if task != "" {
		p.pendingSelect = task
		p.selectPending()
	}
}

// addTasksToggle adds the Tasks view's toggle to a mode switch after
// Calendar, once.
func addTasksToggle(g *adw.ToggleGroup) {
	if g.ToggleByName(tasks.ViewNick) != nil {
		return
	}
	t := adw.NewToggle()
	t.SetName(tasks.ViewNick)
	t.SetIconName("checkbox-checked-symbolic")
	t.SetTooltip(tasks.ViewTitle(i18n.Tr))
	g.Add(t)
}

// modeSwitchName is the toggle a mode switch shows for mode m: Tasks while
// the Tasks view shows in Calendar mode.
func modeSwitchName(m board.Mode, tasksShown bool) string {
	if m == board.ModeCalendar && tasksShown {
		return tasks.ViewNick
	}
	return m.Nick()
}

// --- The detail and the editor -----------------------------------------------

// openTaskDetail opens id's detail beside its row in the Tasks view.
func (w *Window) openTaskDetail(id api.TaskID) { w.openTaskDetailAt(id, nil) }

// openTaskDetailAt opens id's detail pointing at anchor (nil: the task's
// row in the Tasks view); the detail of another task closes first.
func (w *Window) openTaskDetailAt(id api.TaskID, anchor gtk.Widgetter) {
	if id == "" {
		return
	}
	d := w.ensureTaskDetail()
	if d == nil {
		return
	}
	if anchor == nil {
		if p := w.cal.tasks.page; p != nil {
			if r := p.rowWidget(id); r != nil {
				anchor = r
			}
		}
	}
	d.open(id, anchor)
}

// closeTaskDetail closes the detail, if open.
func (w *Window) closeTaskDetail() {
	if d := w.cal.tasks.detail; d != nil {
		d.close()
	}
}

// taskDetailShown reports the detail open (a question it asked included).
func (w *Window) taskDetailShown() bool {
	d := w.cal.tasks.detail
	return d != nil && d.ctl != nil && (d.popover.IsVisible() || d.questions > 0)
}

// openTaskEditor opens New Task (no TaskID) or Edit Task.
func (w *Window) openTaskEditor(r tasksctl.EditorRequest) { w.openTaskEditorWith(r, nil) }

// openTaskEditorWith is openTaskEditor with saved called after the task
// was saved. The editor of the same task is raised; another editor goes
// through its own close question first.
func (w *Window) openTaskEditorWith(r tasksctl.EditorRequest, saved func(api.Task)) {
	t := &w.cal.tasks
	if ed := t.editor; ed != nil {
		if r.TaskID != "" && ed.id == r.TaskID {
			ed.win.Present()
			return
		}
		ed.win.Present()
		ed.ctl.Close(func(closed bool) {
			if closed {
				w.openTaskEditorWith(r, saved)
			}
		})
		return
	}
	newTaskEditor(w, r, saved).present()
}

// deleteTaskAsked is Delete on a task outside the view's rows (a search
// result): the controllers' question (tasks.DeleteQuestion), then
// task.delete; a task already gone counts as deleted.
func (w *Window) deleteTaskAsked(t api.Task) {
	if !tasks.CanDelete(t) {
		return
	}
	src := w.tasksSource()
	q := tasks.DeleteQuestion(t, src.Snapshot().Lists, i18n.Tr)
	w.askEventQuestion(q, func(a tasksctl.Answer) {
		if a != tasksctl.AnswerConfirm {
			return
		}
		src.Delete(api.TaskDeleteParams{TaskID: t.ID, Version: t.Version}, func(e *api.Error) {
			if e != nil && e.Code != api.CodeTaskNotFound {
				w.Toast(w.taskOptions().ErrorMessage(e))
			}
		})
	})
}

// toggleTaskOf is a check box of a task outside the view's rows: done or
// not done through the source, a refusal as a toast.
func (w *Window) toggleTaskOf(t api.Task) {
	if !tasks.CanToggle(t) {
		return
	}
	w.tasksSource().Complete(t, !tasks.IsClosed(t), func(_ *api.Task, e *api.Error) {
		if e != nil {
			w.Toast(tasks.ToggleFailed(e, i18n.Tr))
		}
	})
}
