// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/pendingdraft"
)

// The drafts a Drafts folder's listing returns beside its rows
// (message.list and thread.list "drafts": saved a moment ago, their copy
// not a row of the folder yet) are rows of the list here, shaped and
// placed by ui/internal/pendingdraft. Such a row is the draft, not a
// message: the daemon knows no message of its id. What the list and the
// pane do with a row goes through a few places, and each of them asks
// here first: the cache of loaded messages (fetchMessage) is filled from
// the draft, opening it edits the draft (openDraft), Trash discards it
// (trashIDs) and the actions allow nothing else (messageActionState,
// selectionState).

// mergePending remembers the drafts listed with the first page of folder
// k and returns rows with theirs among them.
func (m *mailModel) mergePending(k folderKey, rows []api.MessageSummary, drafts []api.Draft) []api.MessageSummary {
	sums := m.setPending(k, drafts)
	if len(sums) == 0 {
		return rows
	}
	return pendingdraft.MergeMessages(rows, sums)
}

// mergePendingThreads is mergePending for a list of conversations.
func (m *mailModel) mergePendingThreads(k folderKey, rows []api.ThreadSummary, drafts []api.Draft) []api.ThreadSummary {
	sums := m.setPending(k, drafts)
	if len(sums) == 0 {
		return rows
	}
	return pendingdraft.MergeThreads(rows, sums)
}

// setPending replaces the pending drafts with those of folder k's first
// page and returns their rows, in the order given (newest first).
func (m *mailModel) setPending(k folderKey, drafts []api.Draft) []api.MessageSummary {
	m.pending = nil
	if len(drafts) == 0 {
		return nil
	}
	acc, _ := m.account(k.Account)
	self := selfAddress(acc)
	m.pending = make(map[api.MessageID]api.Draft, len(drafts))
	sums := make([]api.MessageSummary, 0, len(drafts))
	for _, d := range drafts {
		if d.ID == "" {
			continue
		}
		if d.AccountID == "" {
			d.AccountID = k.Account
		}
		s := pendingdraft.Summary(d, k.Folder, self)
		if _, dup := m.pending[s.ID]; dup {
			continue
		}
		m.pending[s.ID] = d
		sums = append(sums, s)
	}
	return sums
}

// pendingDraft is the draft whose row id is, if the list shows it.
func (m *mailModel) pendingDraft(id api.MessageID) (api.Draft, bool) {
	if !pendingdraft.Is(id) {
		return api.Draft{}, false
	}
	d, ok := m.pending[id]
	if !ok {
		return api.Draft{}, false
	}
	if _, _, listed := m.message(id); !listed {
		return api.Draft{}, false
	}
	return d, true
}

// hasPending reports whether the list shows a pending draft's row.
func (m *mailModel) hasPending() bool {
	for id := range m.pending {
		if _, _, listed := m.message(id); listed {
			return true
		}
	}
	return false
}

// listsDraftsOf reports whether the list is the Drafts folder of account
// acc (not a search over it).
func (m *mailModel) listsDraftsOf(acc api.AccountID) bool {
	return !m.search.active && m.listFolder.Account == acc && m.listFolder.Folder != "" &&
		m.folderRole(m.listFolder) == api.RoleDrafts
}

// pendingActionState is messageActionState of a pending draft's row: it
// opens (in the compose window) and can be discarded, nothing else.
func (m *mailModel) pendingActionState() actionState {
	st := m.idleActionState()
	st.count, st.on, st.open = 1, true, true
	st.trash = st.supported.Trash
	return st
}

// severalWithPending is selectionState of several rows with a pending
// draft among them: nothing is allowed.
func (m *mailModel) severalWithPending(rows []listRow) (actionState, bool) {
	if len(rows) < 2 {
		return actionState{}, false
	}
	for _, r := range rows {
		if pendingdraft.Is(r.Message.ID) {
			st := m.idleActionState()
			st.count, st.on = len(rows), true
			return st, true
		}
	}
	return actionState{}, false
}

// fillPending puts the draft of a pending row into its cache entry lm,
// as the pane reads it: the draft's headers and plain text. False for
// any other id.
func (w *Window) fillPending(id api.MessageID, lm *loadedMessage) bool {
	d, ok := w.model.pendingDraft(id)
	if !ok {
		return false
	}
	s, _, _ := w.model.message(id)
	msg, body := pendingdraft.Message(d, s)
	body.MessageID = id
	lm.msg, lm.body, lm.err, lm.getErr = &msg, &body, nil, nil
	return true
}

// editPending opens the draft of a pending row in the compose window
// (draft.get, as a draft card's Edit). False for any other id.
func (w *Window) editPending(id api.MessageID) bool {
	if !pendingdraft.Is(id) {
		return false
	}
	if d, ok := w.model.pendingDraft(id); ok {
		w.editThreadDraft(d)
	}
	return true
}

// discardPending is Trash on ids with a pending row among them: one row
// is discarded after the question of a draft card's Discard, several do
// nothing (the action is off). False when no id is a pending row.
func (w *Window) discardPending(ids []api.MessageID) bool {
	found := false
	for _, id := range ids {
		found = found || pendingdraft.Is(id)
	}
	if !found {
		return false
	}
	if len(ids) == 1 {
		if d, ok := w.model.pendingDraft(ids[0]); ok {
			w.discardThreadDraft(d)
		}
	}
	return true
}

// pendingListed runs after a first page with its pending drafts is in
// the list: what the cache held of them is of the listing before, and the
// pane shows the selected one as it is now.
func (w *Window) pendingListed() {
	for id := range w.loaded {
		if pendingdraft.Is(id) {
			delete(w.loaded, id)
		}
	}
	if keys := w.selectedKeys(); len(keys) == 1 {
		if _, ok := w.model.pendingDraft(keys[0].Message); ok {
			w.showMessage(keys[0].Message)
		}
	}
}

// pendingDraftsChanged takes notify.draftsChanged while the list is the
// account's Drafts folder: the folder is listed again, which brings the
// drafts that have no row yet. False when the list is something else.
func (w *Window) pendingDraftsChanged(n api.DraftsChangedNotification) bool {
	if !w.model.listsDraftsOf(n.AccountID) {
		return false
	}
	w.loadMessages()
	return true
}
