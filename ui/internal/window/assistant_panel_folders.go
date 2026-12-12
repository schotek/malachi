// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/ui/internal/assistant"
)

// The Assistant's panel and Mail's folders (assistant.PanelSidebar): while
// the panel is open as a pane beside Mail (window.blp assistant_split, not
// collapsed: wider than 1180sp), the folders' column is away, the list
// stands at the window's edge as wide as it was beside the folders, and
// the message and the panel share the rest, half each, until the user
// drags the panel's edge (a double click on it goes back to the half; the
// dragged width lasts as long as the window). Closing the panel, or a
// window narrow enough for the panel to only overlay the panes, brings the
// folders back.
//
// GTK has no hidden sidebar in an uncollapsed Adw.NavigationSplitView, so
// the folders go the way they go in a narrow window: outer_split is
// collapsed and shows its content, and the list's header bar has the back
// button to the folders (with the mode switch and the main menu, which
// live in their header bar).
//
// Libadwaita sizes a split view's sidebar as a share of the view between a
// minimum and a maximum, so the widths go there as shares, computed again
// whenever the window's width changes (a tick callback, as the header
// bars' fit, toolbar_fit.go).

const (
	// window.blp assistant_split, the panel's own width.
	assistantOwnFraction = 0.28
	assistantOwnMinimum  = 280
	assistantOwnMaximum  = 480
	// window.blp inner_split, the list's share of the list and the message.
	listOwnFraction = 0.38
	// The held panel is no wider than what leaves the message this much.
	heldMessageMinimum = 360
	// No maximum of the held panel but the message's minimum.
	assistantHeldMaximum = 1 << 16
	// How near the panel's edge a press drags it, on either side.
	panelGrip = 6
)

// heldColumns are the widths of the list and of the panel that holds the
// folders away, in a window w wide: the list as beside the folders and
// the panel at its own width (mailColumns), the panel half of what the
// list leaves or dragged, the width the user gave it (0: none).
func heldColumns(w, dragged int) (list, panel int) {
	_, list, _ = mailColumns(w, assistantPanelWidth(w), false, false)
	var rule assistant.PanelSidebar
	rule.Opened(true)
	return list, rule.Width(assistantPanelWidth(w), w-list, dragged, assistantOwnMinimum, heldMessageMinimum)
}

// share is the fraction of whole that libadwaita turns back into part.
func share(part, whole int) float64 {
	if whole <= 0 {
		return 0
	}
	return min((float64(part)+0.5)/float64(whole), 1)
}

// assistantHoldsFolders says whether the open panel keeps Mail's folders
// away: it is a pane of Mail's own split, which the Calendar has not
// borrowed.
func assistantHoldsFolders(shown, collapsed, borrowed bool) bool {
	return shown && !collapsed && !borrowed
}

// panelFolders is the state of one window's panel and folders.
type panelFolders struct {
	home         *adw.OverlaySplitView
	outer, inner *adw.NavigationSplitView
	borrowed     func() bool
	rule         assistant.PanelSidebar
	syncing      bool
	// dragged is the width the user dragged the held panel to, 0 for the
	// half; width the window's width the shares were last computed for.
	dragged, width int
	// dragFrom is the panel's width when a drag of its edge began.
	dragFrom int
}

// watchPanelFolders keeps Mail's folders away while p is open as a pane,
// and gives p back. The main window lives as long as the application: no
// unbinding.
func watchPanelFolders(w *Window, p *assistantPanel) *assistantPanel {
	f := holdFoldersForPanel(p.home.split, w.outerSplit, w.innerSplit, func() bool { return p.borrowed })
	if f != nil {
		f.watchWidth()
		f.watchEdge()
	}
	return p
}

// holdFoldersForPanel follows home (assistant_split) and collapses outer
// (outer_split) while the panel is a pane of home; inner (inner_split)
// holds the list, and borrowed says whether the Calendar has the panel.
func holdFoldersForPanel(home *adw.OverlaySplitView, outer, inner *adw.NavigationSplitView, borrowed func() bool) *panelFolders {
	if home == nil || outer == nil || inner == nil {
		return nil
	}
	f := &panelFolders{home: home, outer: outer, inner: inner, borrowed: borrowed}
	home.NotifyProperty("show-sidebar", f.sync)
	home.NotifyProperty("collapsed", f.sync)
	outer.NotifyProperty("collapsed", f.sync)
	f.sync()
	return f
}

func (f *panelFolders) sync() {
	// The writes below notify the properties this follows.
	if f.syncing {
		return
	}
	f.syncing = true
	defer func() { f.syncing = false }()
	if assistantHoldsFolders(f.home.ShowSidebar(), f.home.Collapsed(), f.borrowed()) {
		if !f.rule.Holds() {
			// The folders show whenever the panel can be a pane: the
			// breakpoint that collapses outer_split is a narrower one.
			f.rule.Opened(true)
			f.apply(f.home.Width())
			f.outer.SetCollapsed(true)
			f.outer.SetShowContent(true)
			return
		}
		// A breakpoint that unapplies puts back the value it found.
		if !f.outer.Collapsed() {
			f.outer.SetCollapsed(true)
			f.outer.SetShowContent(true)
		}
		return
	}
	if f.rule.Closed() {
		f.release()
		// A breakpoint that collapses the folders applies its setter
		// after assistant_split's, which brought this here.
		f.outer.SetCollapsed(false)
	}
}

// apply gives the held panel and the list their widths in a window w
// wide; nothing before the window has a width (the first tick does it).
func (f *panelFolders) apply(w int) {
	f.width = w
	if w <= 0 {
		return
	}
	list, panel := heldColumns(w, f.dragged)
	// The maximum first: the minimum may not pass it.
	f.home.SetMaxSidebarWidth(assistantHeldMaximum)
	f.home.SetMinSidebarWidth(assistantOwnMinimum)
	f.home.SetSidebarWidthFraction(share(panel, w))
	f.inner.SetSidebarWidthFraction(share(list, w-panel))
}

// release gives the panel and the list their own widths back.
func (f *panelFolders) release() {
	f.width = 0
	f.home.SetMinSidebarWidth(assistantOwnMinimum)
	f.home.SetMaxSidebarWidth(assistantOwnMaximum)
	f.home.SetSidebarWidthFraction(assistantOwnFraction)
	f.inner.SetSidebarWidthFraction(listOwnFraction)
}

// watchWidth computes the held widths again when the window's changed.
func (f *panelFolders) watchWidth() {
	f.home.AddTickCallback(func(gtk.Widgetter, gdk.FrameClocker) bool {
		if w := f.home.Width(); f.rule.Holds() && w != f.width {
			f.apply(w)
		}
		return true
	})
}

// panelWidth is the held panel's width as it was last computed.
func (f *panelFolders) panelWidth() int {
	_, panel := heldColumns(f.width, f.dragged)
	return panel
}

// onEdge says whether x, in assistant_split, is on the held panel's edge
// towards the message.
func (f *panelFolders) onEdge(x float64) bool {
	if !f.rule.Holds() || f.width <= 0 {
		return false
	}
	edge := float64(f.width - f.panelWidth())
	if f.home.Direction() == gtk.TextDirRTL {
		edge = float64(f.panelWidth())
	}
	return x >= edge-panelGrip && x <= edge+panelGrip
}

// watchEdge lets the held panel's edge be dragged: the gestures are
// assistant_split's, in the capture phase, since the panel itself moves
// under the pointer and its children take their own presses.
func (f *panelFolders) watchEdge() {
	drag := gtk.NewGestureDrag()
	drag.SetPropagationPhase(gtk.PhaseCapture)
	drag.ConnectDragBegin(func(x, _ float64) {
		if !f.onEdge(x) {
			drag.SetState(gtk.EventSequenceDenied)
			return
		}
		drag.SetState(gtk.EventSequenceClaimed)
		f.dragFrom = f.panelWidth()
	})
	drag.ConnectDragUpdate(func(dx, _ float64) {
		if f.dragFrom == 0 || !f.rule.Holds() {
			return
		}
		if f.home.Direction() != gtk.TextDirRTL {
			dx = -dx
		}
		// Within the bounds, so that a drag back starts moving at once.
		_, f.dragged = heldColumns(f.width, max(f.dragFrom+int(dx), 1))
		f.apply(f.home.Width())
	})
	drag.ConnectDragEnd(func(_, _ float64) { f.dragFrom = 0 })
	f.home.AddController(drag)

	click := gtk.NewGestureClick()
	click.SetPropagationPhase(gtk.PhaseCapture)
	click.ConnectPressed(func(n int, x, _ float64) {
		if n == 2 && f.onEdge(x) {
			f.dragged, f.dragFrom = 0, 0
			f.apply(f.home.Width())
		}
	})
	f.home.AddController(click)
	// One group, once both are the split's: the drag's claim does not
	// cancel the click.
	click.Group(drag)

	motion := gtk.NewEventControllerMotion()
	motion.SetPropagationPhase(gtk.PhaseCapture)
	motion.ConnectMotion(func(x, _ float64) {
		if f.onEdge(x) || f.dragFrom != 0 {
			f.home.SetCursorFromName("col-resize")
		} else {
			f.home.SetCursor(nil)
		}
	})
	motion.ConnectLeave(func() { f.home.SetCursor(nil) })
	f.home.AddController(motion)
}
