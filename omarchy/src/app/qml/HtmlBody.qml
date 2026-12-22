// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import Malachi.WebView

// The HTML of a message, in the locked view (README.md, "The locked HTML
// view"). The only file of the window that names the browser engine: it is
// loaded with the first HTML message, so a window that never shows one
// never starts the engine.
//
// Mail is written for white paper, so it is shown on white paper whatever
// the theme, as the GTK client shows it: a dark theme's colors under a
// message that sets only its text color would make it unreadable.
Item {
    id: root

    // The reader whose document shows (the main window's, or a message
    // window's), and the address of its pictures.
    property var messageReader: null
    property string prefix: ""
    readonly property alias loaded: view.loaded
    // The document's height (-1 while unknown), and the margin around the
    // view: the body's fit (message_view_fit.go).
    readonly property alias contentHeight: view.contentHeight
    readonly property int frame: Math.min(theme.radius, 6)
    readonly property alias documentHeight: view.documentHeight
    readonly property alias available: view.available
    // The view cannot show the reader's document: there is no locked
    // profile, or this document failed in it. The reading pane then shows
    // the message's plain text instead of empty paper.
    readonly property bool down: !view.available || (failed && root.messageReader !== null && failedDocument === root.messageReader.htmlDocument)
    property bool failed: false
    property string failedDocument: ""
    // The address under the pointer, encoded: text of the message.
    readonly property alias hoveredLink: view.hoveredLink

    function scrollPage(direction) { view.scrollPage(direction) }

    // The browser view is made and let go through the application's one
    // schedule of views (webgate.h): made when the gate says so, let go
    // when the view goes (a message window closes).
    Component.onCompleted: webGate.want(root, true)
    Component.onDestruction: webGate.forget(root)
    function gateOn() {
        view.live = true
        if (!view.available || view.loaded)
            webGate.done(root)
    }
    function gateOff() { view.live = false }
    function release() {
        if (webGate.pending(root))
            webGate.forget(root)
        if (view.live)
            webGate.want(root, false)
    }

    // The page's canvas before and under the document: the theme's
    // background, as the page itself is drawn (pageDarkCSS); no white
    // flash while it loads.
    Rectangle {
        visible: !root.down
        anchors.fill: parent
        color: theme.background
        radius: theme.radius
    }
    // A right click on a picture the message shows inline (its URL).
    signal imageMenuRequested(string url)

    LockedMailView {
        id: view
        objectName: "htmlView"
        anchors.fill: parent
        anchors.margins: root.frame
        document: root.messageReader ? root.messageReader.htmlDocument : ""
        backgroundColor: theme.background
        partPrefix: root.prefix
        live: false
        onLoadedChanged: if (loaded) webGate.done(root)
        // A link is never followed: the reader decides, and asks first.
        // The address as the view encoded it, never a URL made a string
        // here (that would decode it).
        onLinkActivated: function (address) { if (root.messageReader) root.messageReader.activateLink(address) }
        onImageMenuRequested: function (url) { root.imageMenuRequested(url) }
        onUnavailable: {
            webGate.done(root)
            root.failedDocument = root.messageReader ? root.messageReader.htmlDocument : ""
            root.failed = true
        }
    }
    // Another body with the same page (pictures downloaded since): the
    // document property does not change, so the view is told to load it
    // again and ask for its pictures anew.
    Connections {
        target: root.messageReader
        function onHtmlRevisionChanged() { view.changed() }
    }
}
