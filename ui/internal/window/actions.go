// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"context"
	"fmt"
	"slices"
	"time"

	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/contextmenu"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/jira"
	"github.com/schotek/malachi/ui/internal/settings"
	undoKind "github.com/schotek/malachi/ui/internal/undo"
	"github.com/schotek/malachi/ui/internal/widget"
)

// Per-message actions (win.* in the main window, msg.* in a message
// window): optimistic change in the model and rows, message.flag /
// message.move / message.delete in the background, revert on failure.
// Every action takes a list of messages: one from a message window or a
// plain row, all the folder members from a conversation row of the
// grouped list. Log lines carry method names and errors only, never
// subjects or addresses.

// rpcTimeout bounds user-triggered calls to the daemon.
const rpcTimeout = 5 * time.Second

// confirmTrash asks before moving n messages to Trash when the setting is
// on, then runs proceed. subject is hostile input and is shown as plain
// text.
func confirmTrash(parent gtk.Widgetter, s *settings.Store, n int, subject string, proceed func()) {
	if !s.ConfirmDelete() {
		proceed()
		return
	}
	heading := i18n.T("Move to Trash?")
	if n > 1 {
		// TRANSLATORS: %d is the number of messages of a conversation.
		heading = fmt.Sprintf(i18n.N("Move %d message to Trash?", "Move %d messages to Trash?", n), n)
	}
	widget.ConfirmDestructive(parent, heading, subject, i18n.T("Move to _Trash"), proceed)
}

// flagChange is the message.flag set / clear pair that turns f on or off.
func flagChange(f api.Flag, on bool) (set, clear []api.Flag) {
	if on {
		return []api.Flag{f}, nil
	}
	return nil, []api.Flag{f}
}

// setStar shows the flagged state on a star toggle button.
func setStar(b *gtk.ToggleButton, on bool) {
	b.SetActive(on)
	icon, tip := "non-starred-symbolic", i18n.T("Star")
	if on {
		icon, tip = "starred-symbolic", i18n.T("Unstar")
	}
	// The main window's star is a toolbar item that may show a label
	// (toolbar_host.go setFace).
	if !setFace(b, icon, tip) {
		b.SetIconName(icon)
	}
	b.SetTooltipText(tip)
}

// refreshRow pushes the model's summary of id to its list row, if listed.
// A row that the change makes stop matching the active list filter is
// updated in place rather than removed (see matchesFilter): reading a
// message under the unread filter must not pull it out from under the
// user. The filter is applied again on the next load of the list.
func (w *Window) refreshRow(id api.MessageID) {
	if w.usesDateGroups() {
		w.syncDateRows(false)
		return
	}
	s, _, ok := w.model.message(id)
	if !ok {
		return
	}
	if r := w.rowFor(id); r != nil {
		r.SetMessage(w.model.rowMessage(s))
	}
}

// refreshRows pushes the model to the rows of the given messages; in
// grouped mode the conversation rows carry aggregates, so the whole list
// is reconciled.
func (w *Window) refreshRows(ids []api.MessageID) {
	if w.model.grouped || w.usesDateGroups() {
		w.syncRows()
		return
	}
	for _, id := range ids {
		w.refreshRow(id)
	}
}

// refreshStars shows the flagged state of id on every star button that
// displays it: the pane's when id is what the pane shows, and its message
// window's. A conversation row's star shows the union; refreshMessageActions
// sets that.
func (w *Window) refreshStars(id api.MessageID, on bool) {
	if s, ok := w.selectedMessage(); ok && s.ID == id {
		setStar(w.starButton, on)
	}
	if mw, ok := w.openMessages[id]; ok {
		setStar(mw.star, on)
	}
}

// refreshSeen shows the seen state of id in the actions of its message
// window; the main window's follow from refreshMessageActions.
func (w *Window) refreshSeen(id api.MessageID, seen bool) {
	if mw, ok := w.openMessages[id]; ok {
		mw.setSeen(seen)
	}
}

// refreshMessageActions re-evaluates the per-message actions for the
// selected row (after its flags changed).
func (w *Window) refreshMessageActions() {
	w.setMessageActionsSensitive(true)
}

// summaries is what the window knows of the given messages, leaving out
// the unknown ones.
func (w *Window) summaries(ids []api.MessageID) []api.MessageSummary {
	out := make([]api.MessageSummary, 0, len(ids))
	for _, id := range ids {
		if s, ok := w.summary(id); ok {
			out = append(out, s)
		}
	}
	return out
}

func idsOf(list []api.MessageSummary) []api.MessageID {
	out := make([]api.MessageID, 0, len(list))
	for _, s := range list {
		out = append(out, s.ID)
	}
	return out
}

// markRead sets the seen flag on message id.
func (w *Window) markRead(id api.MessageID) { w.setSeenIDs([]api.MessageID{id}, true) }

// markUnread clears the seen flag on message id.
func (w *Window) markUnread(id api.MessageID) { w.setSeenIDs([]api.MessageID{id}, false) }

// setSeenIDs changes the seen flag of the messages that do not have it so
// yet, optimistically (rows, unread badges of their folders, menu
// actions), and sends one message.flag; a failure puts everything back,
// success in marking read withdraws their desktop notifications. The
// messages are of one account (a selection is), possibly of several of its
// folders (a search).
func (w *Window) setSeenIDs(ids []api.MessageID, seen bool) {
	if w.splitByAccount(ids, func(g []api.MessageID) { w.setSeenIDs(g, seen) }) {
		return // the All Inboxes list: one call per account
	}
	var todo []api.MessageID
	var k folderKey
	folderOf := make(map[api.MessageID]folderKey)
	for _, id := range ids {
		s, ok := w.summary(id)
		if !ok || hasFlag(s.Flags, api.FlagSeen) == seen || w.model.inOutbox(s) {
			continue // accelerators bypass the disabled actions
		}
		todo = append(todo, id)
		k = folderKey{Account: s.AccountID, Folder: s.FolderID}
		folderOf[id] = k
	}
	if len(todo) == 0 {
		return
	}
	apply := func(on bool) {
		set, clear := flagChange(api.FlagSeen, on)
		changed := w.model.applyFlags(todo, set, clear)
		for _, id := range todo { // a window may show one no list does
			w.refreshSeen(id, on)
		}
		if len(changed) == 0 {
			return
		}
		w.refreshRows(changed)
		// Marking unread raises the unread count of each message's folder.
		perFolder := make(map[folderKey]int)
		for _, id := range changed {
			perFolder[folderOf[id]]++
		}
		for f, n := range perFolder {
			delta := n
			if on {
				delta = -delta
			}
			w.model.adjustCounts(f, delta, 0)
			w.updateFolderRow(f)
		}
		w.refreshMessageActions()
	}
	apply(seen)

	n := len(todo)
	var what string
	switch {
	case seen && n == 1:
		what = i18n.T("Marking the message as read")
	case seen:
		what = fmt.Sprintf(i18n.N("Marking %d message as read", "Marking %d messages as read", n), n)
	case n == 1:
		what = i18n.T("Marking the message as unread")
	default:
		what = fmt.Sprintf(i18n.N("Marking %d message as unread", "Marking %d messages as unread", n), n)
	}
	set, clear := flagChange(api.FlagSeen, seen)
	w.callThen(what, api.MethodMessageFlag, api.MessageFlagParams{
		AccountID: k.Account, MessageIDs: todo, Set: set, Clear: clear,
	}, func() { apply(!seen) }, func() {
		if seen {
			w.withdrawNotifications(todo)
		}
	})
}

// toggleFlagged stars or unstars message id.
func (w *Window) toggleFlagged(id api.MessageID) {
	s, ok := w.summary(id)
	if !ok {
		return
	}
	w.setFlaggedIDs([]api.MessageID{id}, !hasFlag(s.Flags, api.FlagFlagged))
}

// setFlaggedIDs stars or unstars the messages that are not so yet, like
// setSeenIDs.
func (w *Window) setFlaggedIDs(ids []api.MessageID, on bool) {
	if w.splitByAccount(ids, func(g []api.MessageID) { w.setFlaggedIDs(g, on) }) {
		return
	}
	var todo []api.MessageID
	var acc api.AccountID
	for _, id := range ids {
		s, ok := w.summary(id)
		if !ok || hasFlag(s.Flags, api.FlagFlagged) == on || w.model.inOutbox(s) {
			continue // accelerators bypass the disabled actions
		}
		todo = append(todo, id)
		acc = s.AccountID
	}
	if len(todo) == 0 {
		return
	}
	apply := func(on bool) {
		set, clear := flagChange(api.FlagFlagged, on)
		changed := w.model.applyFlags(todo, set, clear)
		w.refreshRows(changed)
		for _, id := range changed {
			w.refreshStars(id, on)
		}
		w.refreshMessageActions()
	}
	apply(on)

	n := len(todo)
	var what string
	switch {
	case on && n == 1:
		what = i18n.T("Starring the message")
	case on:
		what = fmt.Sprintf(i18n.N("Starring %d message", "Starring %d messages", n), n)
	case n == 1:
		what = i18n.T("Removing the star")
	default:
		what = fmt.Sprintf(i18n.N("Removing the star from %d message", "Removing the star from %d messages", n), n)
	}
	set, clear := flagChange(api.FlagFlagged, on)
	w.call(what, api.MethodMessageFlag, api.MessageFlagParams{
		AccountID: acc, MessageIDs: todo, Set: set, Clear: clear,
	}, func() { apply(!on) })
}

// trash moves the selected message id to Trash (message.delete), after the
// optional confirmation shown over the main window.
func (w *Window) trash(id api.MessageID) { w.trashFrom(w, id) }

// trashFrom is trash with the confirmation shown over parent (a message
// window asks over itself).
func (w *Window) trashFrom(parent gtk.Widgetter, id api.MessageID) {
	s, ok := w.summary(id)
	if !ok {
		return
	}
	w.trashIDs(parent, []api.MessageID{id}, subjectText(s.Subject))
}

// trashIDs moves messages to Trash (message.delete) after the optional
// confirmation shown over parent, with subject as its body, and withdraws
// their desktop notifications once it succeeded. For a single outbox
// message it cancels the send instead (outbox.go); for several queued
// ones it cancels the sending of them all after one question
// (cancelSends). A message already in Trash is expunged.
func (w *Window) trashIDs(parent gtk.Widgetter, ids []api.MessageID, subject string) {
	if w.discardPending(ids) {
		return
	}
	if len(ids) == 1 {
		if s, ok := w.summary(ids[0]); ok && w.model.inOutbox(s) {
			w.cancelSendFrom(parent, ids[0])
			return
		}
	}
	list := w.summaries(ids)
	if len(list) == 0 {
		return
	}
	if queued := w.queued(list); len(queued) == len(list) {
		w.cancelSends(parent, queued)
		return
	} else if len(queued) > 0 {
		return // a selection is one folder's; outbox rows never mix in
	}
	// One question for the whole selection, then one move per account (the
	// All Inboxes list may hold rows of several).
	var group int // shared by the per-account moves of this action
	trashAccount := func(list []api.MessageSummary) {
		restore := w.removeRows(idsOf(list))
		for _, s := range list {
			w.closeMessageWindow(s.ID)
		}
		acc := list[0].AccountID
		// message.delete moves to the Trash role folder; a message already
		// there is expunged instead (no target count to credit).
		var target folderKey
		trash, hasTrash := w.model.folderByRole(acc, api.RoleTrash)
		if hasTrash {
			target = folderKey{Account: acc, Folder: trash.ID}
		}
		var moving, expunged []api.MessageSummary
		for _, s := range list {
			if hasTrash && s.FolderID == trash.ID {
				expunged = append(expunged, s)
			} else {
				moving = append(moving, s)
			}
		}
		undoMoves := w.trackMoves(moving, target)
		undoExpunge := w.trackMoves(expunged, folderKey{})
		undo := func() {
			undoExpunge()
			undoMoves()
		}
		n := len(list)
		what := i18n.T("Moving the message to Trash")
		if n > 1 {
			what = fmt.Sprintf(i18n.N("Moving %d message to Trash", "Moving %d messages to Trash", n), n)
		}
		w.callThen(what, api.MethodMessageDelete, api.MessageDeleteParams{
			AccountID: acc, MessageIDs: idsOf(list),
		}, func() {
			restore()
			undo()
		}, func() {
			w.withdrawNotifications(idsOf(list))
			if hasTrash {
				w.recordUndo(undoKind.Trash, trash.ID, moving, group)
			}
		})
	}
	confirmTrash(parent, w.settings, len(list), subject, func() {
		groups := accountGroups(list)
		group = w.nextUndoGroup(len(groups))
		for _, g := range groups {
			trashAccount(g.Items)
		}
	})
}

// trackMoves adjusts the cached folder counts (the unread badges, the
// counts under the list title) for messages leaving their folder for
// target (a zero target: leaving the store) and returns the reverse, for a
// failed move. Read messages move only the totals; mailModel.moveCounts
// says where even those stay put.
func (w *Window) trackMoves(list []api.MessageSummary, target folderKey) (undo func()) {
	if len(list) == 0 {
		return func() {}
	}
	// Per source folder: a selection of a search may come from several.
	type counts struct{ unread, total int }
	bySource := make(map[folderKey]*counts)
	var order []folderKey
	for _, s := range list {
		src := folderKey{Account: s.AccountID, Folder: s.FolderID}
		c := bySource[src]
		if c == nil {
			c = &counts{}
			bySource[src] = c
			order = append(order, src)
		}
		c.total++
		if !hasFlag(s.Flags, api.FlagSeen) {
			c.unread++
		}
	}
	shift := func(sign int) {
		for _, src := range order {
			c := bySource[src]
			w.model.moveCounts(src, target, sign*c.unread, sign*c.total)
			w.updateFolderRow(src) // refreshes every row, the target's too
		}
	}
	shift(1)
	return func() { shift(-1) }
}

// trackMove is trackMoves for one message.
func (w *Window) trackMove(s api.MessageSummary, target folderKey) (undo func()) {
	return w.trackMoves([]api.MessageSummary{s}, target)
}

// archive moves message id to the account's Archive folder.
func (w *Window) archive(id api.MessageID) { w.archiveIDs([]api.MessageID{id}) }

// archiveIDs moves messages to the account's Archive folder.
func (w *Window) archiveIDs(ids []api.MessageID) {
	w.moveIDsToRole(ids, api.RoleArchive, undoKind.Archive, func(n int) string {
		if n == 1 {
			return i18n.T("Archiving the message")
		}
		return fmt.Sprintf(i18n.N("Archiving %d message", "Archiving %d messages", n), n)
	}, i18n.T("This account has no archive folder"))
}

// junk moves message id to the account's Junk folder after a confirmation
// shown over the main window.
func (w *Window) junk(id api.MessageID) { w.junkFrom(w, id) }

// junkFrom is junk with the confirmation shown over parent (a message
// window asks over itself).
func (w *Window) junkFrom(parent gtk.Widgetter, id api.MessageID) {
	s, ok := w.summary(id)
	if !ok {
		return
	}
	w.junkIDs(parent, []api.MessageID{id}, subjectText(s.Subject))
}

// junkIDs moves messages to the account's Junk folder after a confirmation
// shown over parent. Unlike Trash the question is always asked: the move
// feeds the server's spam filter, which Undo (moving back) does not take
// back.
func (w *Window) junkIDs(parent gtk.Widgetter, ids []api.MessageID, subject string) {
	list := w.summaries(ids)
	if len(list) == 0 {
		return
	}
	// The All Inboxes list: messages of accounts without a Junk folder are
	// skipped (as macOS and Windows); the toast only when none has one.
	list = slices.DeleteFunc(list, func(s api.MessageSummary) bool {
		_, ok := w.model.folderByRole(s.AccountID, api.RoleJunk)
		return !ok
	})
	if len(list) == 0 {
		w.Toast(i18n.T("This account has no junk folder"))
		return
	}
	heading := i18n.T("Mark as junk?")
	if n := len(list); n > 1 {
		// TRANSLATORS: %d is the number of messages of a conversation.
		heading = fmt.Sprintf(i18n.N("Mark %d message as junk?", "Mark %d messages as junk?", n), n)
	}
	widget.ConfirmDestructive(parent, heading, subject, i18n.T("Mark as _Junk"), func() {
		w.moveIDsToRole(idsOf(list), api.RoleJunk, undoKind.Junk, func(n int) string {
			if n == 1 {
				return i18n.T("Marking the message as junk")
			}
			return fmt.Sprintf(i18n.N("Marking %d message as junk", "Marking %d messages as junk", n), n)
		}, i18n.T("This account has no junk folder"))
	})
}

// moveIDsToRole moves messages to their account's folder with the given
// role (message.move). what gives the progressive action for the error
// toast for the number moved, missing is the toast when the account has
// no such folder. The rows go at once and come back on failure; the
// folder counts follow the messages to the target (trackMoves). Success
// withdraws their desktop notifications.
func (w *Window) moveIDsToRole(ids []api.MessageID, role api.FolderRole, kind undoKind.Kind, what func(n int) string, missing string) {
	list := w.movable(ids)
	if len(list) == 0 {
		return
	}
	// The All Inboxes list: one move (and one Undo entry) per account; an
	// account without the folder is skipped, the toast says so only when
	// none of them has it (as macOS and Windows).
	type move struct {
		items  []api.MessageSummary
		target api.FolderID
	}
	var moves []move
	for _, g := range accountGroups(list) {
		if target, ok := w.model.folderByRole(g.Account, role); ok {
			moves = append(moves, move{g.Items, target.ID})
		}
	}
	if len(moves) == 0 {
		w.Toast(missing)
		return
	}
	group := w.nextUndoGroup(len(moves))
	for _, m := range moves {
		w.moveListTo(m.items, m.target, kind, what, group)
	}
}

// moveIDsTo moves messages to another folder of their account (Move To
// in a message's context menu), as moveIDsToRole does.
func (w *Window) moveIDsTo(ids []api.MessageID, target api.FolderID) {
	w.moveListTo(w.movable(ids), target, undoKind.Move, func(n int) string { return contextmenu.MovingText(i18n.Tr, n) }, 0)
}

// movable are the summaries of ids a move takes: not the outbox's
// (accelerators and menus bypass the disabled actions).
func (w *Window) movable(ids []api.MessageID) []api.MessageSummary {
	var list []api.MessageSummary
	for _, s := range w.summaries(ids) {
		if !w.model.inOutbox(s) {
			list = append(list, s)
		}
	}
	return list
}

// moveListTo is the move itself: the rows go at once and come back on
// failure, the counts follow, the windows of the messages close. Once the
// daemon took it, Undo can take it back as kind (undo.go), unless the
// target is a folder the daemon does not keep (Gmail's All Mail drops the
// rows).
func (w *Window) moveListTo(list []api.MessageSummary, target api.FolderID, kind undoKind.Kind, what func(n int) string, group int) {
	// The messages already in the target stay where they are.
	list = slices.DeleteFunc(slices.Clone(list), func(s api.MessageSummary) bool { return s.FolderID == target })
	if len(list) == 0 || len(accountGroups(list)) > 1 {
		return // Move To is off for rows of several accounts (one folder is one account's)
	}
	acc := list[0].AccountID
	restore := w.removeRows(idsOf(list))
	for _, s := range list {
		w.closeMessageWindow(s.ID)
	}
	undo := w.trackMoves(list, folderKey{Account: acc, Folder: target})
	w.callThen(what(len(list)), api.MethodMessageMove, api.MessageMoveParams{
		AccountID: acc, MessageIDs: idsOf(list), TargetFolderID: target,
	}, func() {
		restore()
		undo()
	}, func() {
		w.withdrawNotifications(idsOf(list))
		if !w.folderUnsynced(folderKey{Account: acc, Folder: target}) {
			w.recordUndo(kind, target, list, group)
		}
	})
}

// scheduleMarkRead arms the mark-as-read timer for what was newly selected,
// a message or the unread members of a conversation, cancelling any pending
// one. Without ids it only cancels; one that is read already, or unknown to
// the list, is left out, and one message.flag marks the rest.
func (w *Window) scheduleMarkRead(ids ...api.MessageID) {
	if w.markReadSource != 0 {
		glib.SourceRemove(w.markReadSource)
		w.markReadSource = 0
	}
	var unread []api.MessageID
	for _, id := range ids {
		if s, _, ok := w.model.message(id); ok && !hasFlag(s.Flags, api.FlagSeen) {
			unread = append(unread, id)
		}
	}
	if len(unread) == 0 {
		return
	}
	delay := w.settings.MarkReadDelay()
	if delay <= 0 {
		w.setSeenIDs(unread, true)
		return
	}
	w.markReadSource = glib.TimeoutSecondsAdd(uint(delay), func() bool {
		w.markReadSource = 0
		w.setSeenIDs(unread, true)
		return false
	})
}

// setMessageActionsSensitive enables the per-message header buttons and
// win.* actions for the selected row by the rules of messageActionState
// (action_rules.go): what the row allows, as far as its account offers it.
// An action the account does not offer at all leaves the header bar (it
// stays in the menus, disabled), and Reply is relabelled Comment on an
// account that comments on issues instead (jira.ReplyLabel). With on false
// (or nothing selected) everything is off, and what is shown follows the
// listed folder's account.
func (w *Window) setMessageActionsSensitive(on bool) {
	// Several selected rows combine their states (selection.go).
	st := w.selectionState(on)
	w.presentReply(w.replyButton, st.comment)
	for _, b := range []struct {
		button             *gtk.Button
		enabled, supported bool
	}{
		{w.replyButton, st.reply, st.supported.Reply},
		{w.replyAllButton, st.replyAll, st.supported.ReplyAll},
		{w.forwardButton, st.forward, st.supported.Forward},
	} {
		b.button.SetSensitive(b.enabled)
		b.button.SetVisible(b.supported)
	}
	w.trashButton.SetVisible(st.supported.Trash)
	w.archiveButton.SetVisible(st.supported.Archive)
	w.starButton.SetSensitive(st.on && st.star)
	setStar(w.starButton, st.flagged)
	w.trashButton.SetTooltipText(trashTooltip(st.outbox))

	enabled := map[string]bool{
		"trash":         st.trash,
		"archive":       st.archive,
		"junk":          st.junk,
		"mark-read":     st.markRead,
		"mark-unread":   st.markUnread,
		"toggle-flag":   st.on && st.toggleFlag,
		"load-images":   st.on && st.loadImages,
		"trust-sender":  st.on && st.trustSender,
		"change-status": st.changeStatus,
		"open-message":  st.on && st.open,
		"reply":         st.reply,
		"reply-all":     st.replyAll,
		"forward":       st.forward,
		"move-to":       st.move,
	}
	for name, e := range enabled {
		if a := w.actions[name]; a != nil {
			a.SetEnabled(e)
		}
	}
	w.updateMailToolbarItems(st)
	w.printRows = 0
	if st.on {
		w.printRows = st.count
	}
	w.refreshPrint()
	// eWay-CRM follows the selection explicitly (crm.go refreshCRM).
	w.refreshCRM()
	w.refreshCreateTask(st.on)
}

// presentReply labels a Reply button: "Comment" with its own icon on an
// account that comments on issues, "Reply" otherwise (jira.ReplyLabel).
func (w *Window) presentReply(b *gtk.Button, comment bool) {
	icon := "mail-reply-sender-symbolic"
	if comment {
		icon = commentIcon
	}
	label := jira.ReplyLabel(comment, i18n.Tr)
	if !setFace(b, icon, label) {
		b.SetIconName(icon)
	}
	b.SetTooltipText(label)
}

// commentIcon is the icon of Reply when it writes a comment on an issue.
const commentIcon = "chat-message-new-symbolic"

// canMoveToRole reports whether s can go to its account's role folder:
// the folder exists and s is not in it.
func (w *Window) canMoveToRole(s api.MessageSummary, role api.FolderRole) bool {
	return w.model.canMoveToRole(s, role)
}

// call runs one RPC in the background. what is the translated action in
// progressive form for the error toast (see widget.RPCErrorText); onErr
// runs on the main loop when the call failed, to revert an optimistic
// change. May be nil.
func (w *Window) call(what, method string, params any, onErr func()) {
	w.callThen(what, method, params, onErr, nil)
}

// callThen is call with a success callback, run on the main loop. Either
// callback may be nil.
func (w *Window) callThen(what, method string, params any, onErr, onOK func()) {
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), rpcTimeout)
		defer cancel()
		err := w.client.Call(ctx, method, params, nil)
		glib.IdleAdd(func() {
			if err == nil {
				if onOK != nil {
					onOK()
				}
				return
			}
			w.log.Warn(method, "err", err)
			w.Toast(widget.RPCErrorText(what, err))
			if onErr != nil {
				onErr()
			}
		})
	}()
}
