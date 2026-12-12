// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	coreglib "github.com/diamondburned/gotk4/pkg/core/glib"
	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/jira"
	"github.com/schotek/malachi/ui/internal/toolbar"
)

// The sliding detail panel over Columns and Today
// (Adw.OverlaySplitView board_panel_split, board_page.blp): shows the
// selected case's detail — the ONE detail widget tree board_detail.go
// fills (board_detail_tree), reparented here while the style is not List.
// The List style keeps its own collapse/push (board_list_split's own
// Adw.Breakpoint); boardPanelShown never applies to it — List's own
// inline/collapsed detail is board_list.go's applyInlineDetail, not this
// file. Reference: macOS BoardPageViewController.swift (the panel),
// BoardDetailViewController.swift.

// The detail's bar (board_panel_header) travels with the tree and is the
// same in every style; the customizable header bar of the detail
// (toolbar_board.go) is not shown. Close, a borderless icon behind a line,
// only in the sliding panel; Done, Remind…, Archive
// and Delete, everything that acts on the case, as one joined group
// (board-case-group, internal/style) with Archive and Delete as icons;
// Reply, which acts on the conversation, at the end. In a narrow detail
// Delete, Archive and then Remind… give way (the context menu keeps them).
// Reference: macOS BoardCaseActionGroup.swift.

// boardPanel owns the split view's bar and moves board_detail_tree between
// board_detail_page (the List style) and here.
type boardPanel struct {
	p *boardPage

	split   *adw.OverlaySplitView
	content *adw.ToolbarView
	header  *adw.HeaderBar
	close   *gtk.Button
	divider *gtk.Separator
	group   *gtk.Box
	scroll  *gtk.ScrolledWindow

	done         *gtk.Button
	doneContent  *adw.ButtonContent
	remind       *gtk.MenuButton
	archive      *gtk.Button
	trash        *gtk.Button
	reply        *gtk.Button
	replyContent *adw.ButtonContent
	// optional are Remind…, Archive and Delete with the line before each,
	// in the group's order: the last ones give way first.
	optional [boardPanelOptional]boardPanelAction
	// shown is how many of optional show.
	shown int
	// lastAvailable and lastNatural are what the fit last saw.
	lastAvailable, lastNatural int
	fitting                    bool

	// inPanel: board_detail_tree currently lives in board_panel_content;
	// false while it is in board_detail_page (the List style).
	inPanel bool
}

// boardPanelOptional is how many of the group's actions may give way.
const boardPanelOptional = 3

// boardPanelAction is an action of the group that may give way.
type boardPanelAction struct {
	button gtk.Widgetter
	line   *gtk.Separator
	// width is the last natural width of the button and its line, kept
	// while they are hidden (a hidden widget measures 0).
	width int
}

// bindPanel fetches the panel's own widgets; called from ensureBoard
// after p.bind (which fetches p.detailTree, board_detail_tree).
func (p *boardPage) bindPanel(b *gtk.Builder) {
	pn := &boardPanel{p: p, shown: boardPanelOptional, lastAvailable: -1, lastNatural: -1}
	pn.split = b.GetObject("board_panel_split").Cast().(*adw.OverlaySplitView)
	pn.content = b.GetObject("board_panel_content").Cast().(*adw.ToolbarView)
	pn.header = b.GetObject("board_panel_header").Cast().(*adw.HeaderBar)
	pn.close = b.GetObject("board_panel_close").Cast().(*gtk.Button)
	pn.divider = b.GetObject("board_panel_divider").Cast().(*gtk.Separator)
	pn.scroll = b.GetObject("board_panel_case_scroll").Cast().(*gtk.ScrolledWindow)
	pn.group = b.GetObject("board_panel_case_group").Cast().(*gtk.Box)
	pn.done = b.GetObject("board_panel_done").Cast().(*gtk.Button)
	pn.doneContent = b.GetObject("board_panel_done_content").Cast().(*adw.ButtonContent)
	pn.remind = b.GetObject("board_panel_remind").Cast().(*gtk.MenuButton)
	pn.archive = b.GetObject("board_panel_archive").Cast().(*gtk.Button)
	pn.trash = b.GetObject("board_panel_trash").Cast().(*gtk.Button)
	pn.reply = b.GetObject("board_panel_reply").Cast().(*gtk.Button)
	pn.replyContent = b.GetObject("board_panel_reply_content").Cast().(*adw.ButtonContent)
	line := func(id string) *gtk.Separator { return b.GetObject(id).Cast().(*gtk.Separator) }
	pn.optional = [boardPanelOptional]boardPanelAction{
		{button: pn.remind, line: line("board_panel_remind_line")},
		{button: pn.archive, line: line("board_panel_archive_line")},
		{button: pn.trash, line: line("board_panel_trash_line")},
	}
	remindContent := b.GetObject("board_panel_remind_content").Cast().(*adw.ButtonContent)
	remindContent.SetLabel(board.Remind(i18n.Tr))
	p.panel = pn
}

// wirePanel sets what the bar's buttons never change: their texts, their
// win.board-* actions (the same the detail's header bar uses, so their
// enabled state is the buttons' sensitivity) and Remind…'s popover, and
// wires Close to close the panel (clearing the selection, like
// board_actions.go's actions do for the rest of the detail). Escape is
// the whole page's (board_keys.go wireBoardKeys), not only the panel's.
func (p *boardPage) wirePanel() {
	pn := p.panel
	iconOnly(pn.close, toolbar.StripMnemonic(board.Close(i18n.Tr)))
	pn.close.ConnectClicked(func() { p.ctl.Select("") })
	pn.doneContent.SetLabel(board.Done(i18n.Tr))
	pn.done.SetActionName("win.board-mark-done")
	iconOnly(pn.archive, board.Archive(i18n.Tr))
	pn.archive.SetActionName("win.board-archive")
	iconOnly(pn.trash, board.Delete(i18n.Tr))
	pn.trash.SetActionName("win.board-trash")
	pn.replyContent.SetLabel(jira.ReplyLabel(false, i18n.Tr))
	pn.reply.SetActionName("win.board-reply")
	pn.remind.SetCreatePopupFunc(func(mb *gtk.MenuButton) {
		if mb.Popover() == nil {
			mb.SetPopover(p.remindPopoverFor(func() board.CaseID { return p.ctl.State().Selection }))
		}
	})
	pn.showClose(pn.inPanel)
	pn.header.AddTickCallback(func(gtk.Widgetter, gdk.FrameClocker) bool {
		pn.checkFit()
		return true
	})
}

// showClose shows Close and its line, which only the sliding panel has;
// without them the group stands at the detail's 24 px inset (the header
// bar adds 6).
func (pn *boardPanel) showClose(on bool) {
	pn.close.SetVisible(on)
	pn.divider.SetVisible(on)
	inset := 18
	if on {
		inset = 0
	}
	pn.scroll.SetMarginStart(inset)
}

// iconOnly gives a button that shows only its icon its title as tooltip
// and spoken label.
func iconOnly(b *gtk.Button, title string) {
	b.SetTooltipText(title)
	b.UpdateProperty([]gtk.AccessibleProperty{gtk.AccessiblePropertyLabel}, []coreglib.Value{*coreglib.NewValue(title)})
}

// renderActions brings the bar up to the shown case: Done with a check, or
// Move Back to Board with an arrow back, and Reply or Comment.
func (pn *boardPanel) renderActions(done, comment bool) {
	if done {
		pn.doneContent.SetLabel(board.NotDone(i18n.Tr))
		pn.doneContent.SetIconName("edit-undo-symbolic")
		pn.done.SetActionName("win.board-reopen")
	} else {
		pn.doneContent.SetLabel(board.Done(i18n.Tr))
		pn.doneContent.SetIconName("object-select-symbolic")
		pn.done.SetActionName("win.board-mark-done")
	}
	pn.replyContent.SetLabel(jira.ReplyLabel(comment, i18n.Tr))
	if comment {
		pn.replyContent.SetIconName(commentIcon)
	} else {
		pn.replyContent.SetIconName("mail-reply-sender-symbolic")
	}
}

// popupRemind opens Remind…'s popover for the key R: under its button, or
// under Done while the button gave way.
func (pn *boardPanel) popupRemind() {
	if pn.remind.Visible() {
		pn.remind.Popup()
		return
	}
	if !pn.done.Mapped() {
		return
	}
	pop := pn.p.remindPopoverFor(func() board.CaseID { return pn.p.ctl.State().Selection })
	pop.SetParent(pn.done)
	pop.ConnectClosed(func() {
		glib.IdleAdd(func() {
			if pop.Parent() != nil {
				pop.Unparent()
			}
		})
	})
	pop.Popup()
}

// checkFit follows the bar's width and what it would like to have on
// every frame and fits the group again when either changed (as
// toolbar_fit.go does for the customizable header bars). The group stands
// in a scrolled window (board_page.blp), so the bar's minimum does not
// hold the panel wider than its share of the page.
func (pn *boardPanel) checkFit() {
	if pn.fitting || !pn.header.Mapped() {
		return
	}
	avail := pn.header.Width()
	if avail <= 0 {
		return
	}
	nat := pn.natural()
	if avail == pn.lastAvailable && nat == pn.lastNatural {
		return
	}
	pn.lastAvailable, pn.lastNatural = avail, nat
	pn.fitting = true
	idle(func() {
		pn.fitting = false
		pn.fit()
	})
}

// boardPanelBarChrome is what the bar takes beside its widgets: its
// padding at both ends, the spacing between Close, the line and the group,
// the line's margins and the least gap before Reply.
const boardPanelBarChrome = 2*headerSpacing + 2*headerSpacing + 4 + headerSpacing

// natural is the width the bar would like with what it shows now: its
// widgets side by side. The header bar's own natural width is not that:
// it keeps its two ends equally wide around a title the bar does not have.
func (pn *boardPanel) natural() int {
	total := boardPanelBarChrome
	for _, w := range []gtk.Widgetter{pn.close, pn.divider, pn.group, pn.reply} {
		_, nat, _, _ := gtk.BaseWidget(w).Measure(gtk.OrientationHorizontal, -1)
		total += nat
	}
	return total
}

// fit shows as many of the optional actions as the bar's width holds.
func (pn *boardPanel) fit() {
	var widths [boardPanelOptional]int
	visible := 0
	for i := range pn.optional {
		a := &pn.optional[i]
		if i < pn.shown {
			_, b, _, _ := gtk.BaseWidget(a.button).Measure(gtk.OrientationHorizontal, -1)
			_, l, _, _ := a.line.Measure(gtk.OrientationHorizontal, -1)
			if b > 0 {
				a.width = b + l
			}
			visible += a.width
		}
		widths[i] = a.width
	}
	n := boardPanelFit(pn.natural()-visible, widths, pn.header.Width(), pn.shown)
	if n == pn.shown {
		return
	}
	pn.shown = n
	for i := range pn.optional {
		gtk.BaseWidget(pn.optional[i].button).SetVisible(i < n)
		pn.optional[i].line.SetVisible(i < n)
	}
}

// boardPanelFit is how many of the optional actions (widths, in the
// group's order) fit into available beside fixed, the rest of the bar;
// the last ones give way first. An action that gave way (beyond shown)
// comes back only with fitSlack more room than it needs, so a bar at the
// edge does not flip on every frame.
func boardPanelFit(fixed int, widths [boardPanelOptional]int, available, shown int) int {
	total := fixed
	n := 0
	for n < len(widths) {
		total += widths[n]
		need := total
		if n >= shown {
			need += fitSlack
		}
		if need > available {
			break
		}
		n++
	}
	return n
}

// renderPanel shows the panel exactly while boardPanelShown and moves the
// ONE detail widget tree to wherever it belongs for the current style;
// called from board.go's applyAll and onChange on every style, content or
// selection change.
func (p *boardPage) renderPanel(vm board.ViewModel) {
	pn := p.panel
	style := p.ctl.State().Style

	wantsTreeInPanel := boardDetailBelongsToPanel(style)
	if wantsTreeInPanel != pn.inPanel {
		pn.move(wantsTreeInPanel)
	}

	pn.split.SetShowSidebar(boardPanelShown(style, vm.Selection != "", vm.IsEmpty))
}

// move relocates board_detail_tree: out of its current home first (a
// GtkWidget has only one parent at a time; both AdwNavigationPage.SetChild
// and AdwToolbarView.SetContent accept nil to let go of it), then into
// the new one.
func (pn *boardPanel) move(toPanel bool) {
	tree := pn.p.detailTree
	pn.showClose(toPanel)
	if toPanel {
		pn.p.detailPage.SetChild(nil)
		pn.content.SetContent(tree)
	} else {
		pn.content.SetContent(nil)
		pn.p.detailPage.SetChild(tree)
	}
	pn.inPanel = toPanel
}

// boardPanelShown is whether the sliding panel is shown: a case selected,
// the board not empty (the empty page replaces everything) and the style
// not List (which keeps its own inline/collapsed detail instead).
func boardPanelShown(style board.Style, hasSelection, isEmpty bool) bool {
	return !isEmpty && hasSelection && style != board.StyleList
}

// boardDetailBelongsToPanel is where the ONE detail widget tree
// (board_detail_tree) should live for style: the panel for every style
// but List.
func boardDetailBelongsToPanel(style board.Style) bool {
	return style != board.StyleList
}
