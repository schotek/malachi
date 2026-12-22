// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"context"

	"github.com/diamondburned/gotk4/pkg/core/glib"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/pendingdraft"
)

// The hint at the end of the status bar that drafts an assistant wrote
// wait for the user (window.blp status_drafts; the texts and what a
// click does are ui/internal/pendingdraft's). The list is the daemon's
// (draft.list with assistant): asked for when the accounts are known and
// after every notify.draftsChanged, in every mode.

// bindWaitingDrafts looks up the hint in window.blp's builder b
// (bindStatusBar).
func (w *Window) bindWaitingDrafts(b *gtk.Builder) {
	w.waitingButton = b.GetObject("status_drafts").Cast().(*gtk.Button)
	w.waitingLabel = b.GetObject("status_drafts_label").Cast().(*gtk.Label)
	w.waitingButton.ConnectClicked(w.openWaitingDrafts)
}

// refreshWaitingDrafts asks the daemon which drafts wait and shows the
// hint for them. A daemon from before the list refuses the call: no
// hint.
func (w *Window) refreshWaitingDrafts() {
	if w.waitingButton == nil {
		return // a part of the window without its status bar (the widget tests)
	}
	w.waitingGen++
	gen := w.waitingGen
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), rpcTimeout)
		defer cancel()
		var res api.DraftListResult
		err := w.client.Call(ctx, api.MethodDraftList, api.DraftListParams{Assistant: true}, &res)
		glib.IdleAdd(func() {
			if gen != w.waitingGen {
				return
			}
			if err != nil {
				w.log.Debug("draft.list assistant", "err", err)
				res.Drafts = nil
			}
			w.showWaitingDrafts(res.Drafts)
		})
	}()
}

// showWaitingDrafts shows the hint for drafts, or hides it for none.
func (w *Window) showWaitingDrafts(drafts []api.Draft) {
	w.waitingDrafts = drafts
	if w.waitingButton == nil {
		return
	}
	text := pendingdraft.WaitingText(drafts, i18n.Tr)
	w.waitingLabel.SetUseMarkup(false)
	w.waitingLabel.SetLabel(text)
	w.waitingButton.SetTooltipText(pendingdraft.WaitingTooltip(drafts, i18n.Tr))
	w.waitingButton.SetVisible(text != "")
}

// openWaitingDrafts is a click on the hint: the one draft opens in the
// compose window (draft.get, which takes it off the daemon's list);
// several show the Drafts folder of the newest one's account, bringing
// Mail back from another mode as the popover's link to the outbox does.
func (w *Window) openWaitingDrafts() {
	d, acc, single, ok := pendingdraft.WaitingOpens(w.waitingDrafts)
	if !ok {
		return
	}
	if single {
		w.editThreadDraft(d)
		return
	}
	f, found := w.model.folderByRole(acc, api.RoleDrafts)
	if !found {
		return
	}
	w.setMode(board.ModeFor(board.RequestShowOutbox, w.mode))
	w.model.selectedFav = false
	w.selectFolder(folderKey{Account: acc, Folder: f.ID})
	w.outerSplit.SetShowContent(true)
}
