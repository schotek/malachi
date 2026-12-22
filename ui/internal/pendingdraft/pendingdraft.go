// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package pendingdraft is the client's side of the drafts a Drafts
// folder's listing returns beside its rows (message.list and thread.list
// "drafts", docs/api.md §4.3): drafts saved a moment ago whose copy is not
// a row of the folder yet. A client shows each as a row of the list; this
// package gives the row its shape (a summary under an id no message has),
// its place among the folder's rows and what the reading pane shows of
// it. The row is the draft, not a message: no message.* method takes its
// id. It opens with draft.get, goes with draft.delete and allows nothing
// else. Pure logic, the reference for the ports.
package pendingdraft

import (
	"strings"
	"unicode"

	"github.com/schotek/malachi/backend/pkg/api"
)

// prefix starts the id of a pending draft's row. The daemon's message ids
// never contain a colon.
const prefix = "draft:"

// SnippetRunes caps the row's snippet.
const SnippetRunes = 200

// MessageID is the id of the row of draft id.
func MessageID(id api.DraftID) api.MessageID { return api.MessageID(prefix + string(id)) }

// DraftID is the draft whose row has the id; false for a message's id.
func DraftID(id api.MessageID) (api.DraftID, bool) {
	rest, ok := strings.CutPrefix(string(id), prefix)
	if !ok || rest == "" {
		return "", false
	}
	return api.DraftID(rest), true
}

// Is reports whether id is a pending draft's row.
func Is(id api.MessageID) bool {
	_, ok := DraftID(id)
	return ok
}

// Summary is the row of draft d in folder (the listed Drafts folder):
// from the user (self, the account's address), read, dated by the last
// save, the snippet from the draft's text. It has no thread: a pending
// draft is a row of its own in a list of conversations too.
func Summary(d api.Draft, folder api.FolderID, self api.Address) api.MessageSummary {
	s := api.MessageSummary{
		ID:        MessageID(d.ID),
		AccountID: d.AccountID,
		FolderID:  folder,
		To:        d.To,
		Subject:   d.Subject,
		Date:      d.UpdatedAt,
		Snippet:   Snippet(d.TextBody),
		Flags:     []api.Flag{api.FlagSeen, api.FlagDraft},
	}
	if self.Address != "" || self.Name != "" {
		s.From = []api.Address{self}
	}
	for _, a := range d.Attachments {
		if !a.Inline {
			s.HasAttachments = true
			break
		}
	}
	return s
}

// Snippet is the start of text on one line: runs of white space are one
// space, control characters are dropped, at most SnippetRunes runes.
func Snippet(text string) string {
	var b strings.Builder
	n, space := 0, false
	for _, r := range text {
		switch {
		case unicode.IsSpace(r):
			space = b.Len() > 0
			continue
		case unicode.IsControl(r):
			continue
		}
		if n >= SnippetRunes || (space && n+1 >= SnippetRunes) {
			break
		}
		if space {
			b.WriteByte(' ')
			n++
			space = false
		}
		b.WriteRune(r)
		n++
	}
	return b.String()
}

// Thread is the row of summary s (Summary) in a list of conversations: a
// conversation of one message under the row's own id, so that it is a
// plain row and nothing asks thread.get for it.
func Thread(s api.MessageSummary) api.ThreadSummary {
	return api.ThreadSummary{
		ID:             api.ThreadID(s.ID),
		AccountID:      s.AccountID,
		Subject:        s.Subject,
		Participants:   s.From,
		MessageCount:   1,
		LatestDate:     s.Date,
		Latest:         s,
		Snippet:        s.Snippet,
		Flags:          s.Flags,
		HasAttachments: s.HasAttachments,
		FolderIDs:      []api.FolderID{s.FolderID},
	}
}

// place is where a row dated as s goes in a list ordered newest first
// (dateDesc), or flagged first and then newest first (flaggedFirst): a
// pending draft is never flagged, so it goes before the first unflagged
// row that is older, at the end when there is none.
func place[T any](list []T, s api.MessageSummary, row func(T) (flagged bool, date int64)) int {
	at := s.Date.UnixNano()
	for i, r := range list {
		if flagged, date := row(r); !flagged && date < at {
			return i
		}
	}
	return len(list)
}

func flagged(flags []api.Flag) bool {
	for _, f := range flags {
		if f == api.FlagFlagged {
			return true
		}
	}
	return false
}

// MergeMessages puts the rows of the pending drafts (Summary each) into
// the first page of the folder's messages; rows keeps its order, a draft
// whose row is in the list already is skipped. The result is a new slice.
func MergeMessages(rows []api.MessageSummary, drafts []api.MessageSummary) []api.MessageSummary {
	out := append(make([]api.MessageSummary, 0, len(rows)+len(drafts)), rows...)
	seen := make(map[api.MessageID]bool, len(out))
	for _, r := range out {
		seen[r.ID] = true
	}
	for _, d := range drafts {
		if seen[d.ID] {
			continue
		}
		seen[d.ID] = true
		i := place(out, d, func(r api.MessageSummary) (bool, int64) { return flagged(r.Flags), r.Date.UnixNano() })
		out = append(out, api.MessageSummary{})
		copy(out[i+1:], out[i:])
		out[i] = d
	}
	return out
}

// MergeThreads is MergeMessages for a list of conversations: each draft
// is a conversation of its own (Thread), placed by the date of its row.
func MergeThreads(rows []api.ThreadSummary, drafts []api.MessageSummary) []api.ThreadSummary {
	out := append(make([]api.ThreadSummary, 0, len(rows)+len(drafts)), rows...)
	seen := make(map[api.ThreadID]bool, len(out))
	for _, r := range out {
		seen[r.ID] = true
	}
	for _, d := range drafts {
		t := Thread(d)
		if seen[t.ID] {
			continue
		}
		seen[t.ID] = true
		i := place(out, d, func(r api.ThreadSummary) (bool, int64) { return flagged(r.Flags), r.LatestDate.UnixNano() })
		out = append(out, api.ThreadSummary{})
		copy(out[i+1:], out[i:])
		out[i] = t
	}
	return out
}

// Message is what the reading pane shows of draft d under its row s: the
// headers of the draft and its plain text. Nothing of it is fetched (the
// daemon has no message of that id), no HTML is shown and the attachments
// are not listed (their parts cannot be asked for); the user sees the
// whole draft in the compose window.
func Message(d api.Draft, s api.MessageSummary) (api.Message, api.MessageBodyResult) {
	return api.Message{MessageSummary: s, CC: d.CC, BCC: d.BCC, Attachments: []api.Attachment{}},
		api.MessageBodyResult{Text: d.TextBody}
}
