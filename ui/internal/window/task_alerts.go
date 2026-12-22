// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"time"

	"github.com/diamondburned/gotk4/pkg/gio/v2"
	"github.com/diamondburned/gotk4/pkg/glib/v2"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// A task's reminder on the desktop (docs/plans/tasks.md W4; the Omarchy
// client's taskAlert): notify.taskAlert due, through the tasks source
// (calendar_tasks.go), is a gio.Notification under taskAlertNotificationID
// with ui/internal/tasks' title and body (plain text), Done only when the
// daemon says the task can be completed, then Snooze a Day. Its click
// dismisses the reminder for every client and shows the task's detail in
// the Tasks view; Done dismisses it and completes the task; Snooze a Day
// is task.snoozeAlert. A reminder dismissed by any client is withdrawn.
// Off with desktop notifications, like the events' alerts; the sound
// follows its own setting.

// The application actions of a reminder (CalendarNotificationActions).
const (
	TaskAlertOpenAction   = "task-alert-open"
	TaskAlertDoneAction   = "task-alert-done"
	TaskAlertSnoozeAction = "task-alert-snooze"

	taskAlertTargetVariantType  = "(ss)"
	taskAlertNotificationPrefix = "task-alert-"
	taskAlertIconName           = "checkbox-checked-symbolic"
)

// taskAlertNotificationID is a reminder's notification id (apart from the
// events' "alert-").
func taskAlertNotificationID(id api.TaskAlertID) string {
	return taskAlertNotificationPrefix + string(id)
}

// TaskAlertTarget is the parameter of the reminder's actions.
type TaskAlertTarget struct {
	AlertID api.TaskAlertID
	TaskID  api.TaskID
}

// TaskAlertTargetType is its type: the alert and the task.
func TaskAlertTargetType() *glib.VariantType { return glib.NewVariantType(taskAlertTargetVariantType) }

// Variant is t as the actions' parameter.
func (t TaskAlertTarget) Variant() *glib.Variant {
	return glib.NewVariantTuple([]*glib.Variant{
		glib.NewVariantString(string(t.AlertID)),
		glib.NewVariantString(string(t.TaskID)),
	})
}

// ParseTaskAlertTarget reads the parameter; false for another type or
// without the alert or the task (the actions are public on the session
// bus: the parameter is trusted no further than a click).
func ParseTaskAlertTarget(v *glib.Variant) (TaskAlertTarget, bool) {
	if v == nil || !v.IsOfType(TaskAlertTargetType()) {
		return TaskAlertTarget{}, false
	}
	t := TaskAlertTarget{AlertID: api.TaskAlertID(v.ChildValue(0).String()), TaskID: api.TaskID(v.ChildValue(1).String())}
	if t.AlertID == "" || t.TaskID == "" {
		return TaskAlertTarget{}, false
	}
	return t, true
}

// taskAlertNote is a reminder's notification without GTK (the tests read
// it): Done only when the task can be completed, then Snooze a Day.
func taskAlertNote(a api.TaskAlert, lists []api.TaskList, now time.Time, env tasks.Env) calendarNote {
	n := tasks.AlertNotification(a, lists, now, env)
	t := TaskAlertTarget{AlertID: a.AlertID, TaskID: a.TaskID}.Variant()
	note := calendarNote{Title: capNotificationText(n.Title), Body: capNotificationText(n.Body),
		Default: notificationButton{Action: "app." + TaskAlertOpenAction, Target: t}}
	if a.CanComplete {
		note.Buttons = append(note.Buttons, notificationButton{tasks.MarkDone(env.Tr), "app." + TaskAlertDoneAction, t})
	}
	note.Buttons = append(note.Buttons, notificationButton{tasks.SnoozeADay(env.Tr), "app." + TaskAlertSnoozeAction, t})
	return note
}

// taskAlert is a reminder from the source: a due one goes to the desktop
// (with desktop notifications on), a dismissed one is withdrawn.
func (w *Window) taskAlert(a api.TaskAlert) {
	if a.AlertID == "" || w.app == nil {
		return
	}
	id := taskAlertNotificationID(a.AlertID)
	if a.State != api.AlertDue {
		w.app.WithdrawNotification(id)
		return
	}
	if w.settings != nil && !w.settings.DesktopNotifications() {
		return
	}
	if w.settings != nil && w.settings.NotificationSound() {
		w.playNewMailSound()
	}
	n := taskAlertNote(a, w.tasksSource().Snapshot().Lists, time.Now(), w.taskOptions().Env).notification()
	n.SetIcon(gio.NewThemedIcon(taskAlertIconName))
	w.app.SendNotification(id, n)
}

// TaskAlertAction answers a reminder's notification.
func (w *Window) TaskAlertAction(action string, t TaskAlertTarget) {
	src := w.tasksSource()
	fail := func(e *api.Error) {
		if e != nil {
			w.log.Warn("task alert", "code", e.Code)
		}
	}
	if w.app != nil {
		w.app.WithdrawNotification(taskAlertNotificationID(t.AlertID))
	}
	switch action {
	case TaskAlertOpenAction:
		src.DismissAlert(api.TaskDismissAlertParams{AlertID: t.AlertID}, fail)
		w.Present()
		w.showTasks()
		w.openTaskDetail(t.TaskID)
	case TaskAlertDoneAction:
		src.DismissAlert(api.TaskDismissAlertParams{AlertID: t.AlertID}, fail)
		src.Task(t.TaskID, true, func(task *api.Task, e *api.Error) {
			if e != nil || task == nil || !tasks.CanToggle(*task) || tasks.IsClosed(*task) {
				fail(e)
				return
			}
			src.Complete(*task, true, func(_ *api.Task, e *api.Error) { fail(e) })
		})
	case TaskAlertSnoozeAction:
		src.SnoozeAlert(api.TaskSnoozeAlertParams{AlertID: t.AlertID, Minutes: tasks.SnoozeMinutes}, fail)
	}
}

// taskAlertActions are the reminder's application actions; a parameter
// they cannot read presents the main window.
func taskAlertActions() []CalendarNotificationAction {
	action := func(name string) CalendarNotificationAction {
		return CalendarNotificationAction{Name: name, Type: TaskAlertTargetType(), Activate: func(w *Window, p *glib.Variant) {
			t, ok := ParseTaskAlertTarget(p)
			if !ok {
				w.Present()
				return
			}
			w.TaskAlertAction(name, t)
		}}
	}
	return []CalendarNotificationAction{
		action(TaskAlertOpenAction), action(TaskAlertDoneAction), action(TaskAlertSnoozeAction),
	}
}
