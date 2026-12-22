// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4/pkg/gio/v2"
	"github.com/diamondburned/gotk4/pkg/glib/v2"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The tasks' ways in from Mail (docs/plans/tasks.md T5, U15, W4; the
// Omarchy client's gobridge/tasks_links.go): Create Task… for one message,
// in its context menu (contextmenu.CreateTask) and in More Actions of the
// main window, opens New Task prefilled by tasks.FromMessage; nothing is
// stored before Save. The Board's are in board_tasks.go.

// taskLinks is what the ways in keep (windowTasks.links).
type taskLinks struct {
	// pending is the latest withTaskLists waiting for the lists; token
	// follows the source meanwhile.
	pending func([]api.TaskList)
	token   *board.ObserverToken
}

// createTaskAction is the action of Create Task… (win.create-task).
const createTaskAction = "create-task"

// setupCreateTask adds win.create-task and its item to More Actions
// (more), shown while the selection offers it; called once from
// setupMailToolbar.
func (w *Window) setupCreateTask(more *gio.Menu) {
	w.addAction(createTaskAction, false, w.createTaskFromSelection)
	section := gio.NewMenu()
	item := gio.NewMenuItem(tasks.CreateTaskFromMessage(i18n.Tr), "win."+createTaskAction)
	item.SetAttributeValue("hidden-when", glib.NewVariantString("action-disabled"))
	section.AppendItem(item)
	more.AppendSection("", section)
}

// refreshCreateTask enables win.create-task for the selection (from
// setMessageActionsSensitive and the message menu).
func (w *Window) refreshCreateTask(on bool) bool {
	offer := on && w.canCreateTask(w.selectedRows())
	if a := w.actions[createTaskAction]; a != nil {
		a.SetEnabled(offer)
	}
	return offer
}

// canCreateTask reports whether Create Task… is offered for rows: one
// row (a conversation's stands for its newest folder member) outside the
// outbox and the drafts, not an issue's event (tasks.OffersFromMessage).
func (w *Window) canCreateTask(rows []listRow) bool {
	if len(rows) != 1 {
		return false
	}
	m := rows[0].Message
	f, _ := w.model.folder(folderKey{Account: m.AccountID, Folder: m.FolderID})
	return tasks.OffersFromMessage(m, f.Role == api.RoleOutbox, w.model.inDrafts(m))
}

// createTaskFromSelection is win.create-task.
func (w *Window) createTaskFromSelection() {
	rows := w.selectedRows()
	if !w.canCreateTask(rows) {
		return
	}
	m := rows[0].Message
	w.createTaskFromMessage(api.MessageRef{AccountID: m.AccountID, MessageID: m.ID}, m.Subject)
}

// createTaskFromMessage opens New Task for message ref: the subject as
// the title, selected, and the message a removable link.
func (w *Window) createTaskFromMessage(ref api.MessageRef, subject string) {
	if ref.AccountID == "" || ref.MessageID == "" {
		return
	}
	w.withTaskLists(func(lists []api.TaskList) {
		w.openTaskEditor(tasksctl.EditorRequest{Form: tasks.FromMessage(subject, ref, lists)})
	})
}

// withTaskLists runs do with the task lists once the source has read
// them (at once when it has, or failed to: the editor then says what is
// missing); a second call while they load replaces the first, so the
// editor opens once.
func (w *Window) withTaskLists(do func([]api.TaskList)) {
	src := w.tasksSource()
	l := &w.cal.tasks.links
	if snap := src.Snapshot(); snap.Phase != tasksdata.PhaseLoading {
		l.pending = nil
		do(snap.Lists)
		return
	}
	l.pending = do
	if l.token != nil {
		return
	}
	l.token = src.Observe(func(tasksdata.Change) {
		snap := src.Snapshot()
		if snap.Phase == tasksdata.PhaseLoading {
			return
		}
		l.token.Cancel()
		l.token = nil
		if do := l.pending; do != nil {
			l.pending = nil
			do(snap.Lists)
		}
	})
}

// revealCaseTask is a click on a case's "In Tasks" mark: the Tasks view
// with the task selected, in the Open group (the Done group for a done
// one), where it is listed whatever its list and due date.
func (w *Window) revealCaseTask(m tasks.CaseMark) {
	if m.Task == "" {
		return
	}
	g := api.TaskGroupOpen
	if m.Done {
		g = api.TaskGroupDone
	}
	w.revealTasks(tasks.GroupScope(g), m.Task)
}
