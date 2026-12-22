// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"errors"
	"sort"
	"sync"

	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// A draft an assistant saved (draft.save with assistant: the MCP bridge)
// waits for the user: clients say so in their main window until the user
// opened it. The daemon remembers which drafts those are, in memory only
// (a restart forgets them; the drafts themselves stay): a draft leaves
// when a client opens it (draft.get, draft.open of its copy), saves it
// without the mark (the user's own edit), sends or deletes it, and it is
// never listed while it is local (a board case's suggested reply is the
// board's to show).

// assistantDrafts is the set: draft id → account id.
type assistantDrafts struct {
	mu  sync.Mutex
	ids map[string]string
}

// markAssistantDraft remembers that an assistant saved the draft.
func (b *Backend) markAssistantDraft(accountID, draftID string) {
	if accountID == "" || draftID == "" {
		return
	}
	ad := &b.ad
	ad.mu.Lock()
	defer ad.mu.Unlock()
	if ad.ids == nil {
		ad.ids = map[string]string{}
	}
	if len(ad.ids) >= maxAssistantDraftsKept {
		if _, known := ad.ids[draftID]; !known {
			return // the list shows fewer anyway; nothing is evicted for it
		}
	}
	ad.ids[draftID] = accountID
}

// maxAssistantDraftsKept bounds the set: what a runaway bridge saves does
// not grow the daemon.
const maxAssistantDraftsKept = 500

// draftOpened forgets the draft (the user has it in a window, or edited
// it) and, when it was one of the assistant's, announces the change.
func (b *Backend) draftOpened(accountID, draftID string) {
	ad := &b.ad
	ad.mu.Lock()
	_, was := ad.ids[draftID]
	delete(ad.ids, draftID)
	ad.mu.Unlock()
	if was {
		b.draftsChanged(accountID, draftsListOnly)
	}
}

// assistantDraftList is draft.list with assistant: the assistant's drafts
// the user has not opened, of one account or ("") of every account,
// newest updatedAt first, at most api.MaxAssistantDrafts. A draft that is
// gone is forgotten here; a local one is passed over.
func (b *Backend) assistantDraftList(ctx context.Context, accountID string) ([]api.Draft, error) {
	ad := &b.ad
	ad.mu.Lock()
	ids := make(map[string]string, len(ad.ids))
	for id, acc := range ad.ids {
		ids[id] = acc
	}
	ad.mu.Unlock()

	out := []api.Draft{}
	for id, acc := range ids {
		if accountID != "" && acc != accountID {
			continue
		}
		d, err := b.store.GetDraft(ctx, acc, id)
		switch {
		case errors.Is(err, store.ErrNotFound):
			ad.mu.Lock()
			delete(ad.ids, id)
			ad.mu.Unlock()
			continue
		case err != nil:
			return nil, api.NewError(api.CodeStorageError, "%v", err)
		}
		if d.Local || b.localDraftsOnly(acc) {
			continue
		}
		one := []api.Draft{toAPIDraft(d)}
		b.decorateDrafts(ctx, acc, []store.Draft{d}, one)
		out = append(out, one[0])
	}
	sort.Slice(out, func(i, j int) bool {
		if !out[i].UpdatedAt.Equal(out[j].UpdatedAt) {
			return out[i].UpdatedAt.After(out[j].UpdatedAt)
		}
		return out[i].ID > out[j].ID
	})
	if len(out) > api.MaxAssistantDrafts {
		out = out[:api.MaxAssistantDrafts]
	}
	return out, nil
}
