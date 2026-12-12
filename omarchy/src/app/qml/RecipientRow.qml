// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// One row of recipients (To, Cc, Bcc): the addresses that are closed as
// capsules, and the text still being typed after them. Every rule is the
// model's (core/composerecipients.h): what closes an address (a comma, a
// semicolon, Enter, Tab, leaving the row), what a paste becomes (by the
// key, a middle click or an input method alike), which capsule is not an
// address. A name and an address are mail data and are
// drawn as plain text.
Item {
    id: root
    // The row's RecipientModel, the session, and which row this is for the
    // session's completion (0 To, 1 Cc, 2 Bcc).
    property var tokens
    property var session
    property int field: 0
    property string label: ""
    property real labelWidth: 0
    // The window's object: the clipboard for a paste, and whether the
    // window is the active one.
    property var compose
    // The pointer is on the completion's list (the window says).
    property bool overSuggestion: false
    readonly property bool editing: input.activeFocus
    readonly property alias input: input
    // Tab and Shift+Tab leave the row.
    signal leaveForward()
    signal leaveBack()

    function px(n) { return Math.round(n * look.scale) }
    function take() { input.forceActiveFocus() }

    readonly property bool suggesting: root.session.suggestionsVisible && root.session.suggestionField === root.field

    implicitHeight: Math.max(px(38), flow.implicitHeight + px(14))

    Connections {
        target: root.tokens
        // The tokens changed under the editor: it shows what is pending.
        function onPendingReset() {
            if (input.text !== root.tokens.pending)
                input.text = root.tokens.pending
        }
    }

    Txt {
        id: name
        x: 0
        y: root.px(10)
        width: root.labelWidth
        text: root.label
        color: look.dim
        elide: Text.ElideRight
    }
    MouseArea {
        anchors.fill: parent
        onClicked: root.take()
    }
    Flow {
        id: flow
        anchors.left: name.right
        anchors.leftMargin: root.px(12)
        anchors.right: parent.right
        y: root.px(7)
        spacing: root.px(6)

        Repeater {
            model: root.tokens
            delegate: Rectangle {
                id: token
                required property int index
                required property string label
                required property bool valid
                objectName: "token" + root.field + "_" + index
                // What the capsule reads as, for the tests.
                readonly property string text: label
                width: Math.min(flow.width, tokenLine.implicitWidth + root.px(16))
                height: root.px(24)
                radius: Math.min(root.px(12), theme.radius + 2)
                color: valid ? look.raised : Qt.rgba(look.danger.r, look.danger.g, look.danger.b, 0.16)
                border.width: 1
                border.color: valid ? look.line : look.danger
                RowLayout {
                    id: tokenLine
                    anchors.fill: parent
                    anchors.leftMargin: root.px(8)
                    anchors.rightMargin: root.px(8)
                    spacing: root.px(6)
                    Txt {
                        text: token.label
                        color: token.valid ? theme.foreground : look.danger
                        elide: Text.ElideMiddle
                        Layout.fillWidth: true
                    }
                    Txt {
                        text: "×"
                        color: look.dim
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -root.px(5)
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.tokens.removeToken(token.index)
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    anchors.rightMargin: root.px(20)
                    // A double click gives the address back to the text.
                    onDoubleClicked: {
                        root.tokens.editToken(token.index)
                        root.take()
                    }
                    onClicked: root.take()
                }
            }
        }
        TextInput {
            id: input
            objectName: "recipients" + root.field
            width: Math.max(root.px(160), Math.min(flow.width, contentWidth + root.px(24)))
            height: root.px(24)
            verticalAlignment: TextInput.AlignVCenter
            color: theme.foreground
            selectionColor: look.selection
            selectedTextColor: look.bright
            font: name.font
            clip: true
            selectByMouse: true
            activeFocusOnTab: true
            inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            onTextEdited: root.tokens.edited(text)
            onActiveFocusChanged: {
                if (activeFocus)
                    return
                // Leaving the row closes what was typed; the model says
                // when it does not (the window only went to the background,
                // a suggestion is being pressed). These are the facts.
                if (root.tokens.focusLeft(root.compose.windowActive(), root.overSuggestion) && root.suggesting)
                    root.session.hideSuggestions()
            }
            Keys.onPressed: function (event) {
                if (event.matches(StandardKey.Paste)) {
                    // The row's rules split what is pasted, at the caret
                    // or over the selection.
                    const caret = root.tokens.pasteAt(root.compose.clipboardText(), input.selectionStart, input.selectionEnd)
                    input.cursorPosition = caret
                    event.accepted = true
                } else if (event.key === Qt.Key_Backspace && input.text === "" && root.tokens.count > 0) {
                    root.tokens.backspace()
                    event.accepted = true
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    if (event.modifiers & Qt.ControlModifier)
                        return // Send
                    if (!(root.suggesting && root.session.suggestionIndex >= 0
                          && root.session.acceptSuggestion(root.session.suggestionIndex)))
                        root.tokens.commit()
                    event.accepted = true
                } else if (event.key === Qt.Key_Down && root.suggesting) {
                    root.session.moveSuggestion(1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Up && root.suggesting) {
                    root.session.moveSuggestion(-1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Tab) {
                    if (root.suggesting && root.session.suggestionIndex >= 0)
                        root.session.acceptSuggestion(root.session.suggestionIndex)
                    else
                        root.tokens.commit()
                    root.leaveForward()
                    event.accepted = true
                } else if (event.key === Qt.Key_Backtab) {
                    root.tokens.commit()
                    root.leaveBack()
                    event.accepted = true
                }
            }
        }
    }
}
