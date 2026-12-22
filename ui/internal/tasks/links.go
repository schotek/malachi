// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
)

// What a board case shows of the tasks made of it (U11, U16): beside each
// to-do the assistant noted, Add to Tasks… until the user made a task of
// it, then In Tasks (or In Tasks, done); beside the deadline To Tasks…
// next to Add to Calendar…, then the same mark. The case and the task are
// never kept in step: done on one does nothing to the other, the mark only
// says whether the task is done. A done case offers nothing new, as the
// deadline's Add to Calendar… (board.DeadlineOffered).

// CaseMark is the state of a to-do or of the deadline of a case.
type CaseMark struct {
	// Offered: Add to Tasks… (To Tasks… at the deadline) is offered.
	Offered bool
	// Task is the task made of it ("" none); Done says it is done.
	Task api.TaskID
	Done bool
}

// CaseItemMark is the mark of the case's to-do number item (an index into
// its annotation's Tasks, board.TaskItems); the zero mark when the notes
// do not count or have no such item.
func CaseItemMark(c board.Case, annotated bool, item int) CaseMark {
	a := board.AnnotationOf(c, annotated)
	if a == nil || item < 0 || item >= len(a.Tasks) {
		return CaseMark{}
	}
	for _, l := range a.TaskLinks {
		if l.Item == item && l.TaskID != "" {
			return CaseMark{Task: l.TaskID, Done: l.Done}
		}
	}
	return CaseMark{Offered: !c.Visibility.IsDone() && board.CleanLine(a.Tasks[item], api.MaxTaskTitleBytes) != ""}
}

// CaseDueMark is the mark of the case's deadline; the zero mark when the
// notes do not count or have no deadline.
func CaseDueMark(c board.Case, annotated bool) CaseMark {
	a := board.AnnotationOf(c, annotated)
	if a == nil || a.Due == nil {
		return CaseMark{}
	}
	if a.DueTask != "" {
		return CaseMark{Task: a.DueTask, Done: a.DueTaskDone}
	}
	return CaseMark{Offered: !c.Visibility.IsDone()}
}

// MarkText is a made task's mark: In Tasks, or In Tasks, done; "" when
// no task was made.
func MarkText(m CaseMark, tr Translator) string {
	switch {
	case m.Task == "":
		return ""
	case m.Done:
		return InTasksDone(tr)
	}
	return InTasks(tr)
}

// MessageNotStored is the detail's line under the message a task was made
// from when Malachi Mail keeps no copy of it (Task.Link.MessageID absent):
// Show in Mail has nothing to show.
func MessageNotStored(tr Translator) string {
	// TRANSLATORS: the task detail, under the message the task was made
	// from, when that message is no longer stored (deleted, or older than
	// the mail kept offline): Show in Mail cannot open it.
	return tr.T("This message is not stored in Malachi Mail.")
}

// DeadlineToTasksMenu is the case's menu item beside "Add Deadline to
// Calendar…" (the menu has no deadline beside it to say what "To Tasks…"
// takes).
func DeadlineToTasksMenu(tr Translator) string {
	// TRANSLATORS: an item of a board case's menu, next to "Add Deadline to
	// Calendar…": opens New Task with the case's deadline.
	return tr.T("Add Deadline to Tasks…")
}
