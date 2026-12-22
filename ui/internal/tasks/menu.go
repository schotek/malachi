// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// A row's context menu and the Tasks view's header line, shared by the
// clients that draw them (the Omarchy bridge's taskMenu and
// openTasksShown made them first). No msgid of its own: the labels are
// the keys' titles and the texts of text.go.

// MenuAction is what an item of a row's menu does.
type MenuAction int

// The items, in the menu's order.
const (
	MenuToggle MenuAction = iota
	MenuEdit
	MenuShowInMail
	MenuDelete
)

// MenuItem is an item of a row's context menu. Section: a group starts
// here; Checked: the task is done (Done shows a check mark).
type MenuItem struct {
	Action                    MenuAction
	Label                     string
	Enabled, Section, Checked bool
}

// RowMenu is a row's context menu: Done (checked on a done task; picking
// it switches the task), Edit Task, Show in Mail, and Delete Task in its
// own group. Each is enabled as its key works (CanToggle, CanEdit,
// CanDelete; Show in Mail with a stored message).
func RowMenu(r Row, tr Translator) []MenuItem {
	t := r.Task
	return []MenuItem{
		{Action: MenuToggle, Label: MarkDone(tr), Enabled: r.CanToggle, Checked: r.Checked && !r.Cancelled},
		{Action: MenuEdit, Label: EditTask(tr), Enabled: CanEdit(t)},
		{Action: MenuShowInMail, Label: ShowInMail(tr), Enabled: t.Link != nil && t.Link.MessageID != ""},
		{Action: MenuDelete, Label: KeyTitle(KeyDelete, tr), Enabled: CanDelete(t), Section: true},
	}
}

// KeyTitle is the shortcuts window's title of action a ("" when no key
// does it): "Delete Task", "Mark Task Done or Not Done".
func KeyTitle(a KeyAction, tr Translator) string {
	for _, k := range Keys(tr) {
		if k.Action == a {
			return k.Title
		}
	}
	return ""
}

// OpenRows counts the rows of sections that are not done or cancelled.
func OpenRows(sections []Section) int {
	n := 0
	for _, s := range sections {
		for _, r := range s.Rows {
			if !r.Checked {
				n++
			}
		}
	}
	return n
}

// OpenTasks counts the tasks of ts that are not closed.
func OpenTasks(ts []api.Task) int {
	n := 0
	for _, t := range ts {
		if !IsClosed(t) {
			n++
		}
	}
	return n
}

// HeaderSubtitle is the line under the Tasks view's name in the window's
// bar: the scope and its open tasks, "Today · 4 tasks".
func HeaderSubtitle(scope string, open int, tr Translator) string {
	return calendar.Dot(scope, TaskCount(open, tr), tr)
}

// ListBadge is the badge of a row that says which list the task is of:
// the list's name where the view mixes lists (a smart group, or the
// search's results with searching), "" in a single list, whose heading
// says it already.
func ListBadge(r Row, s Scope, searching bool) string {
	if !searching && s.List != "" {
		return ""
	}
	return r.ListName
}
