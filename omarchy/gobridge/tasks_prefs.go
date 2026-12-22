// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
)

// Preferences → Calendar's tasks (W5): the two display choices (Tasks in
// week and month, Hide done tasks after) and, per account, Synchronise
// tasks with its lists (visible, default); the local list last. Made
// with the Calendar's part (prefsEnter) and gone with it; its rows are
// sections of the Calendar page's state (tasksPrefsSections), its changes
// prefsSet and prefsActivate with rows named "tasks…" and "taskList".

// tasksPrefsEnter starts the part (prefsEnter).
func (b *Bridge) tasksPrefsEnter() {
	t := &b.tasks
	if t.prefs != nil {
		b.tasksPrefsChanged()
		return
	}
	c := tasksctl.NewPreferencesController(b.TaskSource(), b.taskOptions())
	c.OnChange = b.tasksPrefsChanged
	c.OnError = func(m tasksctl.Message) {
		if m.Text != "" {
			b.prefsToast(m.Text)
		}
	}
	c.OnSignIn = b.signIn
	t.prefs = c
	c.Start()
	b.tasksPrefsChanged()
}

// tasksPrefsLeave ends it (prefsLeave).
func (b *Bridge) tasksPrefsLeave() {
	t := &b.tasks
	if t.prefs == nil {
		return
	}
	t.prefs.Close()
	t.prefs = nil
	b.tasksPrefsChanged()
}

func (b *Bridge) tasksPrefsChanged() {
	if b.stopped {
		return
	}
	b.prefsChanged()
}

// The rows of the part on the Calendar page.
const (
	rowTasksInCalendar = "tasksInCalendar"
	rowTasksHideDone   = "tasksHideDone"
	rowTasksDefault    = "tasksDefault"
	rowTasksSync       = "tasksSync"
	rowTasksStatus     = "tasksStatus"
	rowTasksConsent    = "tasksConsent"
	rowTasksNote       = "tasksNote"
	rowTaskList        = "taskList"
)

// isTasksRow is a row of the part.
func isTasksRow(row string) bool { return strings.HasPrefix(row, "task") }

// tasksPrefsSections are the part's sections of the Calendar page: the
// display choices and the default list, then a group per account (its
// switch, its state, Allow Tasks…, its lists as check boxes with their
// colour); none while the part is not open.
func (b *Bridge) tasksPrefsSections() []PrefsSectionState {
	p := b.tasksPrefsState()
	if !p.Open {
		return nil
	}
	display := PrefsGroupState{ID: "tasks", Title: p.Title, Enabled: true, Rows: []PrefsRowState{
		{ID: rowTasksInCalendar, Kind: rowToggle, Title: p.InCalendarTitle, Enabled: true, On: p.InCalendar,
			Options: []PrefsOption{}, Days: []PrefsDay{}}}}
	hide := PrefsRowState{ID: rowTasksHideDone, Kind: rowChoice, Title: p.HideDoneTitle, Enabled: true,
		Value: p.HideDone, Options: []PrefsOption{}, Days: []PrefsDay{}}
	for _, c := range p.HideDoneChoices {
		hide.Options = append(hide.Options, PrefsOption{Value: c.ID, Title: c.Title})
	}
	display.Rows = append(display.Rows, hide)
	// The default list: the lists' heading, and that new tasks go there.
	tr := b.taskEnv().Tr
	def := PrefsRowState{ID: rowTasksDefault, Kind: rowChoice, Title: tasks.ListsHeading(tr),
		Subtitle: tasks.EmptyBody(tasks.EmptyNothing, "", tr), Enabled: true, Options: []PrefsOption{},
		Days: []PrefsDay{}}
	for _, g := range p.Groups {
		for _, l := range g.Lists {
			if l.ReadOnly {
				continue
			}
			def.Options = append(def.Options, PrefsOption{Value: l.ID, Title: l.Title})
			if l.IsDefault {
				def.Value = l.ID
			}
		}
	}
	if len(def.Options) > 0 {
		display.Rows = append(display.Rows, def)
	}
	out := []PrefsSectionState{{Kind: "tasks", Title: p.Title, Groups: []PrefsGroupState{display}}}
	for _, g := range p.Groups {
		grp := PrefsGroupState{ID: "tasks:" + g.Account, Title: g.Title, Badge: g.Capsule, Enabled: true,
			Rows: []PrefsRowState{}}
		row := func(r PrefsRowState) {
			r.Enabled = true
			r.Options, r.Days = []PrefsOption{}, []PrefsDay{}
			grp.Rows = append(grp.Rows, r)
		}
		if !g.Local {
			row(PrefsRowState{ID: rowTasksSync, Kind: rowToggle, Title: g.SyncTitle, On: g.Sync})
		}
		if g.Status != "" {
			row(PrefsRowState{ID: rowTasksStatus, Kind: rowInfo, Title: g.Status})
		}
		if g.Consent {
			row(PrefsRowState{ID: rowTasksConsent, Kind: rowInfo, Title: g.Allow, ButtonLabel: g.Allow,
				ButtonStyle: "suggested"})
		}
		if g.Note != "" {
			row(PrefsRowState{ID: rowTasksNote, Kind: rowInfo, Title: g.Note, Dim: true})
		}
		for _, l := range g.Lists {
			note := ""
			if l.IsDefault {
				note = p.DefaultBadge
			}
			row(PrefsRowState{ID: rowTaskList, Kind: rowCalendar, Title: l.Title, Key: l.ID, Color: l.Color,
				On: l.Visible, Note: note})
		}
		if len(grp.Rows) == 0 {
			continue
		}
		out = append(out, PrefsSectionState{Kind: "tasksAccount", AccountID: g.Account, Title: g.Title,
			Badge: g.Capsule, Groups: []PrefsGroupState{grp}})
	}
	return out
}

// tasksPrefsRow is prefsSet or prefsActivate of the part's row.
func (b *Bridge) tasksPrefsRow(name string, a Args) bool {
	switch {
	case name == "prefsActivate" && a.Row == rowTasksConsent:
		taken, _ := b.tasksPrefsAction("tasksPrefsSignIn", Args{Account: a.AccountID})
		return taken
	case name != "prefsSet":
		return false
	case a.Row == rowTasksInCalendar:
		taken, _ := b.tasksPrefsAction("tasksPrefsInCalendar", Args{On: a.On})
		return taken
	case a.Row == rowTasksHideDone:
		taken, _ := b.tasksPrefsAction("tasksPrefsHideDone", Args{Text: string(a.Value)})
		return taken
	case a.Row == rowTasksDefault:
		taken, _ := b.tasksPrefsAction("tasksPrefsDefault", Args{List: string(a.Value)})
		return taken
	case a.Row == rowTasksSync:
		taken, _ := b.tasksPrefsAction("tasksPrefsSync", Args{Account: a.AccountID, On: a.On})
		return taken
	case a.Row == rowTaskList:
		taken, _ := b.tasksPrefsAction("tasksPrefsVisible", Args{List: a.Key, On: a.On})
		return taken
	}
	return false
}

// TasksPrefsState is the part. Open false: none.
type TasksPrefsState struct {
	Open bool `json:"open"`
	// Title heads the part ("Tasks").
	Title           string           `json:"title"`
	InCalendar      bool             `json:"inCalendar"`
	InCalendarTitle string           `json:"inCalendarTitle"`
	HideDone        string           `json:"hideDone"`
	HideDoneTitle   string           `json:"hideDoneTitle"`
	HideDoneChoices []TaskChoice     `json:"hideDoneChoices"`
	Groups          []TasksPrefGroup `json:"groups"`
	DefaultBadge    string           `json:"defaultBadge"`
}

// TasksPrefGroup is an account's tasks (or the local list's group).
type TasksPrefGroup struct {
	Account   string          `json:"account"`
	Title     string          `json:"title"`
	Capsule   string          `json:"capsule"`
	Local     bool            `json:"local"`
	Sync      bool            `json:"sync"`
	SyncTitle string          `json:"syncTitle"`
	Status    string          `json:"status"`
	Consent   bool            `json:"consent"`
	Allow     string          `json:"allow"`
	Note      string          `json:"note"`
	Lists     []TaskListEntry `json:"lists"`
}

func (b *Bridge) tasksPrefsState() TasksPrefsState {
	c := b.tasks.prefs
	if c == nil {
		return TasksPrefsState{HideDoneChoices: []TaskChoice{}, Groups: []TasksPrefGroup{}}
	}
	tr := b.taskEnv().Tr
	out := TasksPrefsState{Open: true, Title: tasks.ViewTitle(tr), InCalendar: c.TasksInCalendar(),
		InCalendarTitle: tasks.TasksInCalendarTitle(tr), HideDone: strconv.Itoa(c.HideDoneDays()),
		HideDoneTitle: tasks.HideDoneTitle(tr), HideDoneChoices: []TaskChoice{}, Groups: []TasksPrefGroup{},
		DefaultBadge: tasks.DefaultBadge(tr)}
	days, texts := c.HideDoneChoices()
	for i, d := range days {
		out.HideDoneChoices = append(out.HideDoneChoices, TaskChoice{ID: strconv.Itoa(d), Title: texts[i]})
	}
	for _, g := range c.Groups() {
		pg := TasksPrefGroup{Account: string(g.AccountID), Title: g.Title, Capsule: g.Capsule, Local: g.Local,
			Sync: g.Sync, SyncTitle: g.SyncTitle, Status: g.Status, Consent: g.Consent, Note: g.Note,
			Lists: []TaskListEntry{}}
		if g.Local {
			pg.Title = tasks.LocalGroupTitle(tr)
		}
		if g.Consent {
			pg.Allow = tasks.AllowTasks(tr)
		}
		for _, l := range g.Lists {
			pg.Lists = append(pg.Lists, listEntry(l))
		}
		out.Groups = append(out.Groups, pg)
	}
	return out
}

// tasksPrefsAction is the part's actions.
func (b *Bridge) tasksPrefsAction(name string, a Args) (taken, ok bool) {
	switch name {
	case "tasksPrefsInCalendar", "tasksPrefsHideDone", "tasksPrefsSync", "tasksPrefsVisible", "tasksPrefsDefault",
		"tasksPrefsSignIn":
	default:
		return false, false
	}
	c := b.tasks.prefs
	if c == nil {
		return false, true
	}
	switch name {
	case "tasksPrefsInCalendar":
		c.SetTasksInCalendar(a.On)
		b.tasks.rangeKey, b.tasks.rangeWant = "", ""
		b.changed()
	case "tasksPrefsHideDone":
		d, err := strconv.Atoi(a.Text)
		if err != nil || d < 0 {
			return false, true
		}
		c.SetHideDoneDays(d)
		b.tasksDisplayChanged()
	case "tasksPrefsSync":
		c.SetSync(api.AccountID(a.Account), a.On)
	case "tasksPrefsVisible":
		c.SetVisible(api.TaskListID(a.List), a.On)
	case "tasksPrefsDefault":
		c.SetDefault(api.TaskListID(a.List))
	case "tasksPrefsSignIn":
		c.SignIn(api.AccountID(a.Account))
	}
	b.tasksPrefsChanged()
	return true, true
}

// tasksDisplayChanged is a display choice changed (here or elsewhere):
// the view's sections are made again.
func (b *Bridge) tasksDisplayChanged() {
	t := &b.tasks
	if t.ctl != nil {
		b.newTasksCtl(t.ctl.Scope(), t.ctl.Selected())
		b.tasksChanged()
	}
	t.rangeKey, t.rangeWant = "", ""
	b.changed()
	b.tasksPrefsChanged()
}

// --- The reminders -----------------------------------------------------------

// taskAlertPrefix starts a reminder's notification key (apart from the
// events' "alert-").
const taskAlertPrefix = "task-alert-"

// The actions of a reminder's notification.
const (
	taskAlertDefault = "default"
	taskAlertDone    = "done"
	taskAlertSnooze  = "snooze"
)

// taskAlert is a notify.taskAlert: a due reminder goes to the desktop
// (Done only when the task may be completed, then Snooze a Day), a
// dismissed one is withdrawn. Off with desktop notifications.
func (b *Bridge) taskAlert(a api.TaskAlert) {
	key := taskAlertPrefix + string(a.AlertID)
	if a.State != api.AlertDue {
		b.emit(eventAlertWithdraw, keyEvent{Key: key})
		return
	}
	if !b.desktopNotifications() {
		return
	}
	env := b.taskEnv()
	n := tasks.AlertNotification(a, b.TaskSource().Snapshot().Lists, b.now(), env)
	ev := alertEvent{Key: key, AlertID: string(a.AlertID), Title: n.Title, Body: n.Body, Actions: []noteAction{},
		Target: []string{string(a.AlertID), string(a.TaskID)}}
	if a.CanComplete {
		ev.Actions = append(ev.Actions, noteAction{ID: taskAlertDone, Label: tasks.MarkDone(env.Tr)})
	}
	ev.Actions = append(ev.Actions, noteAction{ID: taskAlertSnooze, Label: tasks.SnoozeADay(env.Tr)})
	b.emit(eventAlertShow, ev)
}

// taskAlertActivated answers a reminder's notification: the click shows
// the task's detail in the Tasks view (dismissed), Done completes it
// (dismissed), Snooze a Day snoozes it. The target came back over the
// session bus: it is read, never trusted further than a click.
func (b *Bridge) taskAlertActivated(a Args) bool {
	if len(a.Target) != 2 || a.Key != taskAlertPrefix+a.Target[0] || a.Target[0] == "" || a.Target[1] == "" {
		b.emit(eventPresent, struct{}{})
		return false
	}
	alert, task := api.TaskAlertID(a.Target[0]), api.TaskID(a.Target[1])
	src := b.TaskSource()
	fail := func(e *api.Error) {
		if e != nil {
			appLog.Warn("task alert", "code", e.Code)
		}
	}
	switch a.Action {
	case taskAlertDefault:
		src.DismissAlert(api.TaskDismissAlertParams{AlertID: alert}, fail)
		b.emit(eventShowInCalendar, struct{}{})
		b.showTasks()
		b.openTaskDetail(task)
	case taskAlertDone:
		src.DismissAlert(api.TaskDismissAlertParams{AlertID: alert}, fail)
		src.Task(task, true, func(t *api.Task, e *api.Error) {
			if e != nil || t == nil || !tasks.CanToggle(*t) || tasks.IsClosed(*t) {
				fail(e)
				return
			}
			src.Complete(*t, true, func(_ *api.Task, e *api.Error) { fail(e) })
		})
	case taskAlertSnooze:
		src.SnoozeAlert(api.TaskSnoozeAlertParams{AlertID: alert, Minutes: tasks.SnoozeMinutes}, fail)
	default:
		return false
	}
	return true
}

// tasksTick follows the minute: the view's day changes at midnight.
func (b *Bridge) tasksTick(time.Time) {
	b.tasksChanged()
	b.taskDetailChanged()
}
