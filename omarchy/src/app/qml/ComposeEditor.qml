// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import Malachi.WebView

// The editor of a compose window in the colours of the desktop: the
// application's MailEditor (src/webview) as it is. A file of its own
// because the compose window is also made where there is no browser engine
// (a test that brings its own editor), and loads this one only otherwise.
MailEditor {
    textColor: theme.foreground
    paperColor: theme.background
    linkColor: theme.accent
    quoteLineColor: look.line
    quoteTextColor: look.dim
    dark: !theme.light
    // As large as the text of the window around it (13 at the desktop's
    // default text size), in the page's own proportional face: mail is
    // read in one, and what is written is read as mail.
    textSize: Math.round(13 * look.scale)
    // The preference uniform-message-font (Use System Font for All
    // Messages) puts what is written in the system font too, as the
    // messages it is read among.
    fontFamily: settings.uniformMessageFont ? look.systemFont : ""
}
