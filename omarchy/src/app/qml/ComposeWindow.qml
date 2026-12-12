// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The compose window: one message being written. The window is its title,
// its look and its close; what it shows and its keys are the compose pane
// (ComposePane.qml, which the Board's suggested reply draws too), and every
// rule about the draft is the session's (core/composesession.h), which the
// window reaches through its object `compose` (app/composemanager.h
// ComposeHost).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

ApplicationWindow {
    id: cw
    // The window's object; set when the window is made.
    required property var compose
    readonly property var session: compose.session

    width: px(860)
    height: px(720)
    minimumWidth: px(480)
    minimumHeight: px(420)
    title: session.title
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    onClosing: function (close) { close.accepted = cw.compose.closing() }

    ComposePane {
        objectName: "composePane"
        anchors.fill: parent
        focus: true
        compose: cw.compose
    }
}
