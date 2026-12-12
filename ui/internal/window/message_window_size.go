// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4-adwaita/pkg/adw"

	"github.com/schotek/malachi/ui/internal/settings"
)

// rememberMessageWindowSize opens a message window at the size the user last
// gave one (message-window-width, message-window-height) and records every
// size the user gives this one. GTK 4 keeps default-width and
// default-height at the unmaximized size while the user resizes, so a
// maximized or full-screen window is never what is remembered. The keys are
// only written, never bound back: another open message window keeps its own
// size. The handlers go with the window.
func rememberMessageWindowSize(win *adw.Window, s *settings.Store) {
	win.SetDefaultSize(s.MessageWindowSize())
	save := func() { s.SetMessageWindowSize(win.DefaultSize()) }
	win.NotifyProperty("default-width", save)
	win.NotifyProperty("default-height", save)
}
