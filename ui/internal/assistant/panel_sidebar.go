// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package assistant

// PanelSidebar is the rule between the main window's Assistant panel and
// Mail's sidebar of accounts and folders: a panel that opens beside the
// panes hides the sidebar, the list moves to the window's leading edge at
// the width it had, and the message and the panel share what the list
// leaves, half each, until the user drags the divider between them.
// Closing the panel brings back a sidebar the panel hid, never one that
// was hidden before it opened. A sidebar the user shows or hides themself
// while the panel is open is theirs from then on: the panel goes back to
// its own width and closing it changes nothing.
//
// The rule is for a panel that is a pane of its own; a panel that only
// overlays the panes (a narrow window) hides nothing. The zero value is a
// closed panel.
type PanelSidebar struct {
	holds bool
}

// Opened is called when the panel opens as a pane; sidebarShown says
// whether the sidebar shows then. It reports whether the sidebar is to be
// hidden.
func (p *PanelSidebar) Opened(sidebarShown bool) bool {
	p.holds = sidebarShown
	return sidebarShown
}

// Closed is called when the panel closes, or stops being a pane; it
// reports whether the sidebar is to come back.
func (p *PanelSidebar) Closed() bool {
	back := p.holds
	p.holds = false
	return back
}

// Toggled is called when the user shows or hides the sidebar themself.
func (p *PanelSidebar) Toggled() { p.holds = false }

// Holds reports whether the panel keeps the sidebar hidden.
func (p PanelSidebar) Holds() bool { return p.holds }

// Width is the open panel's width. While it keeps the sidebar hidden it
// is half of room, what the list leaves the message and the panel (the
// window less the list and the dividers), or dragged, the width the user
// gave it by its divider (0: none); otherwise own, the panel's width
// beside all three panes. Either is held between minimum and what leaves
// the message messageMinimum of room; a room too small for both gives the
// panel its minimum.
func (p PanelSidebar) Width(own, room, dragged, minimum, messageMinimum int) int {
	w := own
	if p.holds {
		w = room / 2
		if dragged > 0 {
			w = dragged
		}
	}
	return min(max(w, minimum), max(minimum, room-messageMinimum))
}
