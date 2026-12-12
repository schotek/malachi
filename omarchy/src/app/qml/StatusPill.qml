// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The status of a Jira issue as a capsule, its paper coloured by the
// status's category (listjira::styleName: grey for to do or an unknown
// status, blue in progress, green done) under the window's text colour, as
// internal/style colours widget/pill.go's issue-pill: the category is the
// paper's alone. The paper is GTK's (alpha(@window_fg_color, 0.1),
// alpha(@blue_3, 0.3), alpha(@green_4, 0.3)) with the theme's blue and
// green, made fainter where the text would not read on it
// (Look::pillPaper), so the status reads in a light theme as in a dark
// one. The text is the site's, plain.
Pill {
    id: root
    // "status-todo", "status-in-progress", "status-done" or "".
    property string statusStyle: ""
    // What the capsule lies on: the window, a card, a selected row.
    property color under: theme.background

    function paperOf(style) {
        switch (style) {
        case "status-done": return look.pillPaper(theme.colors.green || theme.accent, 0.3, under)
        case "status-in-progress": return look.pillPaper(theme.colors.blue || theme.accent, 0.3, under)
        }
        return look.pillPaper(theme.foreground, 0.1, under)
    }
    filled: true
    fill: paperOf(statusStyle)
    textColor: theme.foreground
}
