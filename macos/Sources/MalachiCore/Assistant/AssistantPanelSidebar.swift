// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// ui/internal/assistant/panel_sidebar.go: the main window's Assistant
// panel and Mail's sidebar of accounts and folders.

import CoreGraphics

extension Assistant {
    /// assistant.PanelSidebar: the rule between the main window's Assistant
    /// panel and Mail's sidebar of accounts and folders. A panel that opens
    /// beside the panes hides the sidebar, the list moves to the window's
    /// leading edge at the width it had, and the message and the panel
    /// share what the list leaves, half each, until the user drags the
    /// divider between them. Closing the panel brings back a sidebar the
    /// panel hid, never one that was hidden before it opened. A sidebar the
    /// user shows or hides themself while the panel is open is theirs from
    /// then on: the panel goes back to its own width and closing it changes
    /// nothing.
    ///
    /// The rule is for a panel that is a pane of its own; a panel that only
    /// overlays the panes (a narrow window) hides nothing. A new value is a
    /// closed panel.
    public struct PanelSidebar: Equatable, Sendable {
        /// Whether the panel keeps the sidebar hidden.
        public private(set) var holds = false

        public init() {}

        /// The panel opens as a pane; `sidebarShown` says whether the
        /// sidebar shows then. True when the sidebar is to be hidden.
        public mutating func opened(sidebarShown: Bool) -> Bool {
            holds = sidebarShown
            return sidebarShown
        }

        /// The panel closes, or stops being a pane; true when the sidebar
        /// is to come back.
        public mutating func closed() -> Bool {
            let back = holds
            holds = false
            return back
        }

        /// The user shows or hides the sidebar themself.
        public mutating func toggled() {
            holds = false
        }

        /// The open panel's width. While it keeps the sidebar hidden it is
        /// half of `room`, what the list leaves the message and the panel
        /// (the window less the list and the dividers), or `dragged`, the
        /// width the user gave it by its divider (0: none); otherwise
        /// `own`, the panel's width beside all three panes. Either is held
        /// between `minimum` and what leaves the message `messageMinimum`
        /// of the room; a room too small for both gives the panel its
        /// minimum.
        public func width(own: CGFloat, room: CGFloat, dragged: CGFloat, minimum: CGFloat,
                          messageMinimum: CGFloat) -> CGFloat {
            var w = own
            if holds {
                w = dragged > 0 ? dragged : (room / 2).rounded(.down)
            }
            return min(max(w, minimum), max(minimum, room - messageMinimum))
        }
    }
}
