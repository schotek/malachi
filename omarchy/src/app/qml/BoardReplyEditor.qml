// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The suggested reply's inline editor in the Board's detail
// (board_reply_editor.go: GTK's compose pane inline): the compose pane
// (ComposePane.qml) of the pane's host, the recipients, the subject, the
// draft's own HTML in the locked editor, the attachments, Send, Save Draft
// (Ctrl+S) and Discard. The pane is boardReplies.pane(paneId)
// (app/boardreplies.h): its session saves what is typed, sends and
// discards; the board decides when it is made, parked, saved and closed
// (board_panes.go).
//
// The pane is made only while it shows: the Board draws its detail in the
// List and in the panel, and a session has one editor at a time (the one
// made later is loaded with what the one before held). Its keys act while
// the keyboard is in it; Escape gives the keyboard back to the board
// (Main.qml goBack), and no single key of the board acts while one types
// here (Main.qml typing).
Item {
    id: root

    property int paneId: 0
    // How tall the detail shows (the editor's height is a share of it).
    property real visibleHeight: 0
    // The pane, again whenever one is made or goes.
    readonly property var pane: {
        const revision = boardReplies.revision
        return revision >= 0 && paneId > 0 ? boardReplies.pane(paneId) : null
    }
    readonly property var host: pane ? pane.host : null
    readonly property var composePane: loader.item
    // The keyboard is in the pane.
    readonly property bool composing: composePane !== null && composePane.activeFocus
    // …and Escape is the board's (no menu, no completion of the pane open).
    readonly property bool editing: composing && !composePane.ownsEscape

    function take() {
        if (root.composePane)
            root.composePane.toText()
    }
    // Reply on the case: this pane takes the keyboard once it shows.
    function takePending() {
        if (root.composePane && root.visible && boardReplies.focusPane === root.paneId && root.paneId > 0) {
            root.take()
            boardReplies.focusTaken(root.paneId)
        }
    }

    implicitHeight: loader.item ? loader.item.implicitHeight : 0
    onVisibleChanged: takePending()
    Connections {
        target: boardReplies
        function onFocusPaneChanged() { root.takePending() }
    }

    Loader {
        id: loader
        anchors.left: parent.left
        anchors.right: parent.right
        height: item ? item.implicitHeight : 0
        active: root.visible && root.host !== null
        sourceComponent: Component {
            ComposePane {
                objectName: "boardReplyPane"
                compose: root.host
                visibleHeight: root.visibleHeight
            }
        }
        onLoaded: root.takePending()
    }
    // The editor takes the keyboard only once it is there.
    Connections {
        target: loader.item
        ignoreUnknownSignals: true
        function onEditorChanged() { root.takePending() }
    }
}
