// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package widget

import "github.com/diamondburned/gotk4/pkg/gtk/v4"

// The "Task" pill of a row whose message (or one of whose conversation's
// members) has an open linked task (api.MessageSummary.HasTask,
// api.ThreadSummary.TaskCount; tasks.TaskPill; docs/plans/tasks.md U19).
// It is made from Go at the end of the subject line on first use and
// found again by its widget name, so message_row.blp keeps its lines.

// taskPillName is the pill's widget name in the subject line.
const taskPillName = "task_pill"

// applyInvitationAndTask is applyInvitation, then the task pill: text
// shown, "" hidden.
func (r *MessageRow) applyInvitationAndTask(text string) {
	r.applyInvitation()
	l := r.taskPill(text != "")
	if l == nil {
		return
	}
	l.SetText(text)
	l.SetVisible(text != "")
}

// taskPill is the subject line's task pill, made when create and missing.
func (r *MessageRow) taskPill(create bool) *gtk.Label {
	for c := r.subjectLine.FirstChild(); c != nil; c = gtk.BaseWidget(c).NextSibling() {
		if gtk.BaseWidget(c).Name() == taskPillName {
			l, _ := c.(*gtk.Label)
			return l
		}
	}
	if !create {
		return nil
	}
	l := NewPill()
	l.SetName(taskPillName)
	l.AddCSSClass("task-pill")
	r.subjectLine.Append(l)
	return l
}

// TaskPill is the task pill's text while it shows, "" otherwise (tests).
func (r *MessageRow) TaskPill() string {
	if l := r.taskPill(false); l != nil && l.Visible() {
		return l.Text()
	}
	return ""
}
