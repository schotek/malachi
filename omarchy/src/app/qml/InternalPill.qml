// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The Internal badge of a service-desk comment (widget/pill.go
// SetInternalPill): the window's text colour on an orange paper, as
// internal/style paints internal-pill (alpha(@orange_3, 0.35)), made
// fainter where the text would not read on it (Look::pillPaper). The
// text is the catalog's.
Pill {
    // What the capsule lies on: the window, a card, a selected row.
    property color under: theme.background
    filled: true
    fill: look.pillPaper(theme.colors.orange || theme.colors.yellow || theme.accent, 0.35, under)
    textColor: theme.foreground
}
