// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"context"
	"errors"
	"time"

	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/capabilities"
	"github.com/schotek/malachi/ui/internal/client"
	"github.com/schotek/malachi/ui/internal/compose"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/widget"
)

// Replying and forwarding: the backend builds the template (draft.create:
// recipients, subject, the original quoted formatted with its pictures
// copied into the attachment store) and the compose window opens with it.
// Without a backend the window opens at once with the UI's own plain-text
// quote (compose.Prefill). A forward of a message whose attachments are on
// the mail server only downloads it first (message.download), since the
// backend never forwards what it does not have; so does a reply whose
// quote would show pictures kept there.

// composeTimeout bounds draft.create: the backend re-reads the original
// and copies its pictures, which can take longer than an ordinary call.
const composeTimeout = 30 * time.Second

// NewMessageAccount is the account New Message writes from
// (capabilities.NewMessageFrom): the account of the folder the window
// shows, in the unified inbox (which is of no account) that of the
// selected message; "" leaves the compose window its first identity.
func (w *Window) NewMessageAccount() api.AccountID {
	var folder, message api.AccountID
	if k := w.model.selected; !isUnifiedKey(k) {
		folder = k.Account
	}
	if s, ok := w.selectedMessage(); ok {
		message = s.AccountID
	}
	return capabilities.NewMessageFrom(w.model.accounts, folder, message)
}

// openCompose opens a reply or forward of message id from the main window
// (openComposeFrom).
func (w *Window) openCompose(kind compose.Kind, id api.MessageID) {
	w.openComposeFrom(w, kind, id)
}

// openComposeWith opens a reply or forward of message id; parent is the
// window the request came from, for the question below. The template comes
// from the backend; a second click while it is being prepared does
// nothing (one window will appear). A forward that needs the original
// downloaded first (forwardNeedsDownload) waits for message.download; when
// that fails, the user is asked whether to forward without the
// attachments (askForwardWithout), and Cancel leaves it there. A reply
// whose pictures are on the mail server only (replyNeedsDownload) waits for
// the download too, but goes on whatever its outcome. Only when the
// backend cannot answer does the window open from what the pane knows.
//
// A reply on an account that comments (an issue) is a comment
// (openComment); a forward of a message whose account writes no mail is
// written in a mail account (forwardAccount), and draft.create finds the
// message by MessageAccountID. ownHTML and opened: openWith (below).
func (w *Window) openComposeWith(parent gtk.Widgetter, kind compose.Kind, id api.MessageID, ownHTML string, opened func()) {
	s, ok := w.summary(id)
	if !ok || w.composing[id] {
		return
	}
	own, known := w.model.account(s.AccountID)
	if kind == compose.KindReply && known && own.Can(api.CapabilityComment) {
		w.openCommentFor(s.AccountID, s.ID, ownHTML, opened)
		return
	}
	// The account the draft is written in.
	from := s.AccountID
	var messageAccount api.AccountID
	if kind == compose.KindForward && known && !own.Can(api.CapabilityCompose) {
		target, ok := w.forwardAccount()
		if !ok {
			// Forward is off without such an account; this is only reached
			// around the disabled action.
			w.log.Warn("forward: no account writes mail")
			return
		}
		from, messageAccount = target.ID, s.AccountID
	}
	lm := w.loaded[id]
	src := composeSource(id, s, lm)
	self := w.compose.SelfAddress()
	if acc, ok := w.model.account(from); ok {
		self = selfAddress(acc)
	}
	attribution := compose.Attribution(kind, src)
	fallback := func() {
		p := compose.Prefill(kind, src, self)
		p.AccountID = from
		p.Attribution, p.OwnHTML = attribution, ownHTML
		w.openWith(p, opened)
	}

	params := api.DraftCreateParams{
		AccountID:        from,
		Mode:             kind.Mode(),
		MessageID:        id,
		Attribution:      attribution,
		MessageAccountID: messageAccount,
	}
	// create runs draft.create and opens the window; w.composing[id] is set.
	create := func() {
		go func() {
			ctx, cancel := context.WithTimeout(context.Background(), composeTimeout)
			defer cancel()
			var res api.DraftCreateResult
			err := w.client.Call(ctx, api.MethodDraftCreate, params, &res)
			glib.IdleAdd(func() {
				delete(w.composing, id)
				if err != nil {
					w.log.Warn("draft.create", "mode", params.Mode, "err", err)
					if text := composeFallbackText(composeWhat(kind), err); text != "" {
						w.Toast(text)
					}
					fallback()
					return
				}
				p := compose.FromDraft(kind, res.Draft, res.Blocked)
				p.AccountID = from
				p.Skipped = len(res.Skipped)
				p.Attribution, p.OwnHTML = attribution, ownHTML
				w.openWith(p, opened)
			})
		}()
	}

	w.composing[id] = true
	if kind != compose.KindForward {
		if !replyNeedsDownload(lm) {
			create()
			return
		}
		// The quote takes its pictures from what the daemon has: those on
		// the mail server only are downloaded first, without a question.
		// Should that fail the reply goes on all the same, and the compose
		// window says what the quote lacks (draft.create's skipped).
		go func() {
			_, _ = w.download(s.AccountID, id) // logs its own failure
			glib.IdleAdd(create)
		}()
		return
	}
	if !forwardNeedsDownload(lm) {
		create()
		return
	}
	go func() {
		_, err := w.download(s.AccountID, id)
		glib.IdleAdd(func() {
			if !askForwardWithout(err) {
				create()
				return
			}
			// The dialog has no answer for Cancel: the request ends here,
			// and a confirmation starts it again.
			delete(w.composing, id)
			if !gtk.BaseWidget(parent).Mapped() {
				parent = w // its message window was closed meanwhile
			}
			widget.ConfirmDestructive(parent, i18n.T("Forward Without Attachments?"),
				widget.RPCErrorText(i18n.T("Downloading the attachments"), err),
				i18n.T("_Forward Without Attachments"), func() {
					if w.composing[id] {
						return
					}
					w.composing[id] = true
					create()
				})
		})
	}()
}

// forwardAccount is the mail account a message of an account that writes
// no mail (an issue) is forwarded from (capabilities.ForwardFrom): the
// account of the folder selected in the sidebar when it writes mail (an
// issue a search found from a mailbox), else the first enabled one that
// does; false when none does (Forward is off then).
func (w *Window) forwardAccount() (api.Account, bool) {
	return capabilities.ForwardFrom(w.model.accounts, w.model.selected.Account)
}

// openComment opens a comment on the issue of message s, whose account
// comments (draft.create reply there): the compose window in its comment
// mode (compose.Params.Comment). Nothing is quoted, so there is no
// attribution, and no fallback either: without a comment draft from the
// daemon there is nothing to write, only the toast.
func (w *Window) openComment(s api.MessageSummary) {
	w.openCommentFor(s.AccountID, s.ID, "", nil)
}

// openReply opens a reply to message msg of account acc, or (comment) a
// comment on its issue — the same choice openComposeFrom makes from the
// account's capability, already decided by the caller. Unlike
// openComposeFrom this needs no cached summary of msg (w.summary), so the
// board's own Reply (board_actions.go boardReply) can use it for a case
// whose message the mail model never listed: the backend's draft.create
// only needs the account and the message id. person, when not "", is the
// case's other party, cleaned already (board.CleanLine), used for the
// quote's attribution line in place of the From header a cached summary
// would have given (compose.Attribution's name-only branch).
func (w *Window) openReply(acc api.AccountID, msg api.MessageID, comment bool, person string) {
	if comment {
		w.openCommentFor(acc, msg, "", nil)
		return
	}
	if w.composing[msg] {
		return
	}
	w.composing[msg] = true
	kind := compose.KindReply
	attribution := ""
	if person != "" {
		attribution = compose.Attribution(kind, compose.Source{From: []api.Address{{Name: person}}})
	}
	params := api.DraftCreateParams{AccountID: acc, Mode: kind.Mode(), MessageID: msg, Attribution: attribution}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), composeTimeout)
		defer cancel()
		var res api.DraftCreateResult
		err := w.client.Call(ctx, api.MethodDraftCreate, params, &res)
		glib.IdleAdd(func() {
			delete(w.composing, msg)
			if err != nil {
				w.log.Warn("draft.create", "mode", params.Mode, "err", err)
				if text := composeFallbackText(composeWhat(kind), err); text != "" {
					w.Toast(text)
				}
				return
			}
			p := compose.FromDraft(kind, res.Draft, res.Blocked)
			p.AccountID = acc
			p.Skipped = len(res.Skipped)
			p.Attribution = attribution
			w.compose.Open(p)
		})
	}()
}

// openCommentFor is openComment without needing a cached summary (the
// board's own comment, through openReply); ownHTML, opened: openWith.
func (w *Window) openCommentFor(acc api.AccountID, msg api.MessageID, ownHTML string, opened func()) {
	if w.composing[msg] {
		return
	}
	w.composing[msg] = true
	params := api.DraftCreateParams{AccountID: acc, Mode: api.ComposeReply, MessageID: msg}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), composeTimeout)
		defer cancel()
		var res api.DraftCreateResult
		err := w.client.Call(ctx, api.MethodDraftCreate, params, &res)
		glib.IdleAdd(func() {
			delete(w.composing, msg)
			if err != nil {
				w.log.Warn("draft.create comment", "err", err)
				w.Toast(widget.RPCErrorText(composeWhat(compose.KindReply), err))
				return
			}
			p := compose.FromDraft(compose.KindReply, res.Draft, res.Blocked)
			p.AccountID, p.OwnHTML = acc, ownHTML
			w.openWith(p, opened)
		})
	}()
}

// forwardNeedsDownload reports whether a forward of the message lm holds
// should download it first: an attachment is on the mail server only (an
// inline picture too: under neverStoreAttachments the large ones the HTML
// shows stay there, and the forward would lose them), or the body has not
// been downloaded yet (draft.create would forward nothing of it). Without the full message in the cache nothing is known,
// so it downloads as well: message.download answers at once when nothing
// is missing.
func forwardNeedsDownload(lm *loadedMessage) bool {
	if lm == nil || lm.msg == nil {
		return true
	}
	if lm.body != nil && lm.body.BodyState == api.BodyPending {
		return true
	}
	for _, a := range lm.msg.Attachments {
		if a.Remote {
			return true
		}
	}
	return false
}

// replyNeedsDownload reports whether a reply (or reply all) to the message
// lm holds should download it first: the body on display counts pictures
// the quote would show that are on the mail server only (remotePictures;
// under neverStoreAttachments the large ones stay there). The count is the
// daemon's: a part on the server with a Content-ID is no reason by itself
// (Outlook and Apple Mail give ordinary attachments one, and a quote never
// copies those), nor is a picture the daemon holds in memory from an
// earlier download. Without a body in the cache nothing is known and the
// reply goes on at once: draft.create lists what it could not take.
func replyNeedsDownload(lm *loadedMessage) bool {
	return lm != nil && remotePictures(lm.body) > 0
}

// askForwardWithout reports whether a failed download before a forward is
// a question for the user (forward without the attachments, or not at
// all). The forward goes on at once with what the daemon has where asking
// would change nothing: without a daemon to ask (draft.create fails the
// same way and the window opens from what the pane knows), for a daemon
// that cannot download (methodNotFound, notImplemented), as before
// attachments on demand, and for a message over the daemon's cap, which
// can never be downloaded (attachmentTooBig; draft.create lists what it
// could not take).
func askForwardWithout(err error) bool {
	var e *api.Error
	switch {
	case err == nil, errors.Is(err, client.ErrDisconnected), methodUnsupported(err):
		return false
	case errors.As(err, &e) && e.Code == api.CodeAttachmentTooBig:
		return false
	}
	return true
}

// composeSource is what the pane knows about the message: the summary,
// bettered by the full headers and the text when they were loaded.
func composeSource(id api.MessageID, s api.MessageSummary, lm *loadedMessage) compose.Source {
	src := compose.Source{ID: id, From: s.From, To: s.To, Subject: s.Subject, Date: s.Date}
	if lm == nil {
		return src
	}
	if m := lm.msg; m != nil {
		src.From, src.ReplyTo, src.To, src.CC = m.From, m.ReplyTo, m.To, m.CC
		src.Subject, src.Date = m.Subject, m.Date
	}
	if lm.body != nil && lm.body.BodyState == api.BodyFetched {
		src.Text = lm.body.Text
	}
	return src
}

// composeWhat names the action for an error toast.
func composeWhat(kind compose.Kind) string {
	if kind == compose.KindForward {
		return i18n.T("Preparing the forwarded message")
	}
	return i18n.T("Preparing the reply")
}

// composeFallbackText is the toast shown when draft.create failed and the
// window opens with the plain quote instead: nothing when there is no
// backend to ask or it does not offer the call yet (the fallback is the
// normal course then), the usual sentence otherwise.
func composeFallbackText(what string, err error) string {
	var e *api.Error
	if errors.Is(err, client.ErrDisconnected) || (errors.As(err, &e) && e.Code == api.CodeNotImplemented) {
		return ""
	}
	return widget.RPCErrorText(what, err)
}

// openComposeFrom opens a reply or forward of message id from parent
// (openComposeWith) with an empty editor.
func (w *Window) openComposeFrom(parent gtk.Widgetter, kind compose.Kind, id api.MessageID) {
	w.openComposeWith(parent, kind, id, "", nil)
}

// openWith opens the compose window with p and then calls opened (nil for
// none): ownHTML of openComposeWith is the user's own text written before
// the window (the chat's quick-reply bar, compose.Params.OwnHTML), and
// opened tells the bar that a window holds it now, so the bar may let it
// go. It is called only here, when a window really opens: never when
// openComposeWith returns early (no summary, one being prepared already),
// nor after a comment's failed draft.create, which opens nothing.
func (w *Window) openWith(p compose.Params, opened func()) {
	w.compose.Open(p)
	if opened != nil {
		opened()
	}
}
