// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The tasks' entry points outside the Tasks view (docs/plans/tasks.md T5,
// W4): New Task from a message (Create Task… of the message menu, U15),
// from a board case's to-do or deadline (U16, U11, board_tasks.go) and
// from the assistant's card (U17, assistant_tasks.go). Each opens the
// editor prefilled; nothing is stored before Save.

// withTaskLists runs do with the task lists once the source has read them
// (at once when it has, or failed to: the editor then says what is
// missing); a second call while the lists load replaces the first.
func (b *Bridge) withTaskLists(do func(lists []api.TaskList)) {
	src := b.TaskSource()
	if snap := src.Snapshot(); snap.Phase != tasksdata.PhaseLoading {
		do(snap.Lists)
		return
	}
	b.tasks.pendingLists = do
}

// runPendingLists is the deferred withTaskLists on the source's snapshot.
func (b *Bridge) runPendingLists() {
	do := b.tasks.pendingLists
	if do == nil {
		return
	}
	snap := b.TaskSource().Snapshot()
	if snap.Phase == tasksdata.PhaseLoading {
		return
	}
	b.tasks.pendingLists = nil
	do(snap.Lists)
}

// openTaskForm opens New Task with f (no task id: Save creates it, then
// links the case f names).
func (b *Bridge) openTaskForm(f tasks.Form, onSaved func(api.Task)) {
	b.openTaskEditorWith(tasksctl.EditorRequest{Form: f}, onSaved)
}

// createTaskFromMessage is Create Task… of the message menu: the subject
// is the title, selected, and the message a removable link.
func (b *Bridge) createTaskFromMessage(account api.AccountID, message api.MessageID, subject string) bool {
	if account == "" || message == "" {
		return false
	}
	ref := api.MessageRef{AccountID: account, MessageID: message}
	b.withTaskLists(func(lists []api.TaskList) {
		b.openTaskForm(tasks.FromMessage(subject, ref, lists), nil)
	})
	return true
}
