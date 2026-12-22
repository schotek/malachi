// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import "github.com/schotek/malachi/backend/pkg/api"

// MessagePill is the list pill of message s: TaskPill while an open task
// is linked to it (api.MessageSummary.HasTask), else "" (U19).
func MessagePill(s api.MessageSummary, tr Translator) string {
	if !s.HasTask {
		return ""
	}
	return TaskPill(tr)
}

// ThreadPill is the list pill of conversation t: TaskPill while a member
// in scope has an open linked task (api.ThreadSummary.TaskCount), else "".
func ThreadPill(t api.ThreadSummary, tr Translator) string {
	if t.TaskCount <= 0 {
		return ""
	}
	return TaskPill(tr)
}

// OffersFromMessage reports whether Create Task… is offered for message s
// (U15, W4): not in the outbox or the drafts, and not for an issue's
// event (a Jira comment or description is a message like any other).
func OffersFromMessage(s api.MessageSummary, outbox, drafts bool) bool {
	if outbox || drafts || s.ID == "" {
		return false
	}
	return s.Issue == nil || s.Issue.Item != api.IssueItemEvent
}
