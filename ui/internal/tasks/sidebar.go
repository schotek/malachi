// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"github.com/schotek/malachi/backend/pkg/api"
)

// The Calendar sidebar's Tasks group (W1): the smart groups with their
// counts, then the task lists with a checkbox, a colour and the kind
// capsule; the server's lists in the daemon's order, the local list last.

// GroupRow is a smart group's row.
type GroupRow struct {
	Scope Scope
	Title string
	// Count is the open tasks in the group (Today counts the overdue
	// ones too); CountShown is false for Done, which shows no count, and
	// for a count of zero.
	Count      int
	CountShown bool
	// Overdue is how many of Today's are overdue (a client may mark the
	// count).
	Overdue  int
	Selected bool
}

// ListRow is a task list's row (also Preferences').
type ListRow struct {
	Scope     Scope
	List      api.TaskList
	ID        api.TaskListID
	AccountID api.AccountID
	Title     string
	Capsule   string
	Color     string
	// Visible is the checkbox.
	Visible   bool
	ReadOnly  bool
	IsDefault bool
	OpenCount int
	Selected  bool
}

// Sidebar is the group.
type Sidebar struct {
	Heading      string
	Groups       []GroupRow
	ListsHeading string
	Lists        []ListRow
}

// SidebarOf is the group for the lists and counts of taskList.list, with
// sel marked.
func SidebarOf(lists []api.TaskList, counts api.TaskGroupCounts, sel Scope, tr Translator) Sidebar {
	s := Sidebar{Heading: ViewTitle(tr), ListsHeading: ListsHeading(tr)}
	for _, g := range SmartGroups {
		row := GroupRow{Scope: GroupScope(g), Title: GroupTitle(g, tr), Selected: sel.List == "" && sel.Group == g}
		switch g {
		case api.TaskGroupOpen:
			row.Count = counts.Today + counts.Upcoming + counts.NoDate
			row.Overdue = counts.Overdue
		case api.TaskGroupToday:
			row.Count, row.Overdue = counts.Today, counts.Overdue
		case api.TaskGroupUpcoming:
			row.Count = counts.Upcoming
		case api.TaskGroupNoDate:
			row.Count = counts.NoDate
		}
		row.CountShown = g != api.TaskGroupDone && row.Count > 0
		s.Groups = append(s.Groups, row)
	}
	for _, l := range SidebarLists(lists) {
		r := ListRowOf(l, tr)
		r.Selected = sel.List == l.ID
		s.Lists = append(s.Lists, r)
	}
	return s
}

// SidebarLists are lists in the sidebar's order: the server's in the
// daemon's order (account by account), the local list last.
func SidebarLists(lists []api.TaskList) []api.TaskList {
	out := make([]api.TaskList, 0, len(lists))
	var local []api.TaskList
	for _, l := range lists {
		if l.Kind == api.TaskListKindLocal || l.ID == api.TaskListLocal {
			local = append(local, l)
			continue
		}
		out = append(out, l)
	}
	return append(out, local...)
}

// ListRowOf is a list's row.
func ListRowOf(l api.TaskList, tr Translator) ListRow {
	return ListRow{Scope: ListScope(l.ID), List: l, ID: l.ID, AccountID: l.AccountID, Title: ListName(l, tr),
		Capsule: Capsule(l.Kind, tr), Color: l.Color, Visible: l.Visible, ReadOnly: l.ReadOnly,
		IsDefault: l.IsDefault, OpenCount: l.OpenCount}
}

// DefaultList is the list new tasks go to: the one marked default, else
// the local list, else "".
func DefaultList(lists []api.TaskList) api.TaskListID {
	for _, l := range lists {
		if l.IsDefault {
			return l.ID
		}
	}
	for _, l := range lists {
		if l.ID == api.TaskListLocal {
			return l.ID
		}
	}
	return ""
}

// WritableLists are the lists a new task may go to: not read only, not
// Microsoft To Do's flagged e-mails (the daemon refuses a task there).
func WritableLists(lists []api.TaskList) []api.TaskList {
	var out []api.TaskList
	for _, l := range SidebarLists(lists) {
		if l.ReadOnly || l.WellKnown == api.TaskListWellKnownFlaggedEmails {
			continue
		}
		out = append(out, l)
	}
	return out
}

// KeepsTime reports a list whose tasks keep a due time: not Microsoft To
// Do, which keeps the day only.
func KeepsTime(l api.TaskList) bool { return l.Kind != api.TaskListKindGraph }
