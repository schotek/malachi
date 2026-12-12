// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The quoted original of a reply or a forward, shown apart under the
// editor: the port of the pure parts of ui/internal/compose/quoted.go
// (quoteHeading, quoteHeight and the texts of the panel's row).
//
// Not ported: doublePress (the double click on the divider line that gives
// the panel its automatic height back) and the GTK widgets; a window
// driven from the keyboard has no divider to drag.
#pragma once

#include "core/apicompose.h"
#include "core/catalog.h"

namespace malachi::composequoted {

// The least height of the open panel, of the editor above it, and the
// share of the pane the panel takes on its own.
inline constexpr int QuoteMinimum = 48;
inline constexpr int EditorLeast = 100;
inline constexpr double QuoteShare = 0.4;

// The one line of the panel's row: the first line of the attribution
// without the rule of dashes around it and without its last colon;
// fallback when nothing is left.
QString quoteHeading(const QString &attribution, const QString &fallback);

// The heading of a window: quoteHeading with the translated "Quoted
// Message".
QString heading(const QString &attribution, const Catalog &tr);

// The label of the check box that decides whether the draft and the
// message hold the original.
QString includeLabel(ComposeMode mode, const Catalog &tr);

// How tall the open panel is: the user's choice, else its document up to
// QuoteShare of the pane, never under QuoteMinimum, and never so tall that
// the editor has less than EditorLeast of `room` (the height the two
// share).
int quoteHeight(int user, double content, int pane, int room);

} // namespace malachi::composequoted
