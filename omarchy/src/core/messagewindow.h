// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/message_window_size.go (with
// settings.MessageWindowSize and SetMessageWindowSize of
// ui/internal/settings/store.go) and of fitsBody,
// ui/internal/window/message_view_fit.go. Swift: the message window's
// size in macos/Sources/MalachiMail/MessageWindow and
// MessageViewController textFit/htmlFit.
//
// A message window opens at the size the user last gave one
// (message-window-width, message-window-height; 1000×780 the first time),
// at most the screen's available area, and every size the user gives one
// is remembered: only the size, never the position, and never the size of
// a maximized or full-screen window. GTK leaves out a tiled window too; Qt
// does not tell a tiled window from a normal one, so here the size a
// tiling compositor (Hyprland) gave a window is remembered like the
// user's. The window of an attached message keeps its own fixed size.
#pragma once

#include "core/settings.h"

#include <QSize>

namespace malachi {
namespace messagewindow {

// embedded_window.blp: the window of an attached message, never
// remembered.
inline constexpr int AttachedWidth = 820;
inline constexpr int AttachedHeight = 620;
// Its smallest (width-request, height-request).
inline constexpr int AttachedMinWidth = 360;
inline constexpr int AttachedMinHeight = 294;

// The size a new message window opens at: the remembered size (never below
// the window's minimum), at most available (the screen's available area;
// an empty available leaves the size as it is).
QSize openSize(const Settings &settings, const QSize &available);

// Remembers size as the size of message windows when the user gave it to a
// window that is neither maximized nor full screen (normal; the caller
// cannot tell a tiled window, see above); a
// value below the minimum is stored as the minimum, the same size is not
// written again. True when the size was taken (not that it changed).
bool remember(Settings &settings, const QSize &size, bool normal);

// fitsBody: whether an HTML document px pixels tall fits the room the HTML
// page has (px < 0: not known yet). While the view asks for its document's
// height the page is exactly that tall when it fits and less when the box
// squeezed it; while the view takes the whole area the page has all the
// room there is: the same comparison holds in both, so the two never flip
// back and forth.
bool fitsBody(int px, int room);

} // namespace messagewindow
} // namespace malachi
