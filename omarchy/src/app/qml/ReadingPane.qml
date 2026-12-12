// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Malachi

// The reading pane: the selected message with its header, the bars about
// its pictures, its attachments and its body, and under it the actions as
// keys. What it shows is the reader's (core/readercontroller.h); every
// string of the message is plain text, and its HTML is only ever in the
// locked view (HtmlBody).
Item {
    id: root

    // The secondary button on an attachment (and its ▾): its menu.
    signal attachmentMenuRequested(int index)
    signal saveAllRequested()
    signal moveRequested()
    signal menuRequested()
    // The ✦ Assistant menu (assistantbridge.h).
    signal assistantRequested()
    // The Assistant's panel shown or folded (GTK's assistant_panel_button):
    // its toggle stands here while the panel may show and is folded.
    signal assistantPanelRequested()
    property bool assistantPanelOpen: false
    // The mode of the quick reply is picked from the window's menu.
    signal quickModeRequested()
    // The status pill of an issue card: the Change Status menu.
    signal statusRequested()
    // An address of the message's header: its menu (MessageView).
    signal addressMenuRequested(string name, string address, string full)
    // The message's addresses as a picker's rows (MessageView.addressItems).
    function addressItems() { return message.addressItems() }

    // The quick-reply bar's field has the keyboard.
    readonly property bool quickEditing: quick.editing
    readonly property bool quickShown: quick.visible
    function focusQuickReply() {
        if (quick.visible)
            quick.take()
    }

    function px(n) { return Math.round(n * look.scale) }

    // A conversation row shows the conversation (ConversationView), any
    // other row its message (MessageView).
    readonly property bool conversationShown: mail.readerPage === "message" && conversation.shown

    // Space and Shift+Space: a page of the body (of the conversation) down
    // and up.
    function scrollPage(direction) {
        if (mail.readerPage !== "message")
            return
        if (root.conversationShown)
            conv.scrollPage(direction)
        else
            message.scrollPage(direction)
    }

    // --- nothing selected
    ColumnLayout {
        visible: mail.readerPage === "none"
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(48), root.px(360))
        spacing: root.px(8)
        Txt {
            objectName: "empty"
            text: qsTr("No Message Selected")
            color: look.bright
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Txt {
            text: qsTr("Select a message to read it here.")
            color: look.dim
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }

    // --- several selected: their number
    Txt {
        visible: mail.readerPage === "several"
        objectName: "severalCount"
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(48), implicitWidth)
        text: list.selectedText
        color: look.bright
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- one message
        MessageView {
            id: message
            objectName: "messageView"
            visible: mail.readerPage === "message" && !root.conversationShown
            messageReader: reader
            prefix: mail.partPrefix
            banners: true
            issueView: issueCard
            invitationHandle: "reader"
            Layout.fillWidth: true
            Layout.fillHeight: true
            onAttachmentMenuRequested: function (index) { root.attachmentMenuRequested(index) }
            onAttachedMessageRequested: function (index) { mail.viewAttachedMessage(mail.attachmentHandle(index)) }
            onImageMenuRequested: function (url) { mail.showImageMenu(url) }
            onSaveAllRequested: root.saveAllRequested()
            onIssueOpenRequested: mail.openIssue("message")
            onStatusRequested: root.statusRequested()
            onAddressMenuRequested: function (name, address, full) { root.addressMenuRequested(name, address, full) }
        }
        // --- a conversation
        ConversationView {
            id: conv
            objectName: "conversationView"
            visible: root.conversationShown
            Layout.fillWidth: true
            Layout.fillHeight: true
            onStatusRequested: root.statusRequested()
        }
        Item {
            visible: mail.readerPage !== "message"
            Layout.fillWidth: true
            Layout.fillHeight: true
        }

        // --- the quick reply to the message on show
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1; visible: quick.visible }
        QuickReply {
            id: quick
            objectName: "quickReply"
            // On an issue it writes a comment (quick_reply.go).
            visible: mail.readerPage === "message" && quickReply.visible
            Layout.fillWidth: true
            Layout.leftMargin: root.px(22)
            Layout.rightMargin: root.px(22)
            Layout.topMargin: root.px(10)
            // The mouse's look: one row of buttons, as far from the rule
            // below as from the one above; the text look: its keys under
            // the field, close to the rule.
            Layout.bottomMargin: actionStyle.icons ? root.px(10) : root.px(4)
            onModeRequested: root.quickModeRequested()
        }

        // --- the actions of the selection, as keys; the Assistant's at
        // the right end of the bar, apart from the message's own
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1; visible: keyBar.visible }
        RowLayout {
            id: keyBar
            // The counts, not the children's `visible`: a child of a
            // hidden bar reads hidden, and the bar would never show.
            visible: keyRows.count > 0 || assistant.state.shown === true || assistant.panel.shown === true
            Layout.fillWidth: true
            Layout.leftMargin: root.px(22)
            Layout.rightMargin: root.px(22)
            Layout.topMargin: root.px(10)
            Layout.bottomMargin: root.px(10)
            spacing: root.px(20)
            Flow {
                id: keyRow
                objectName: "actions"
                visible: keyRows.count > 0
                Layout.fillWidth: true
                // Its width is what the bar leaves, never what it holds:
                // what it holds follows from the width (shown).
                Layout.preferredWidth: 0
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignTop
                spacing: root.px(20)
                property var rows: mail.actionKeys()
                // The mouse's look keeps one row: the actions that do not
                // fit stay in the ⋯ menu (every one of them is there too),
                // and ⋯ ends the row. The text look wraps its keys.
                readonly property int shown: {
                    if (!actionStyle.icons)
                        return keyRows.count
                    const room = width - moreHint.implicitWidth
                    let used = 0
                    for (let i = 0; i < keyRows.count; i++) {
                        const item = keyRows.itemAt(i)
                        if (!item)
                            return i
                        used += item.implicitWidth + spacing
                        if (used > room)
                            return i
                    }
                    return keyRows.count
                }
                Connections {
                    target: mail
                    function onActionKeysChanged() { keyRow.rows = mail.actionKeys() }
                }
                Repeater {
                    id: keyRows
                    model: keyRow.rows
                    delegate: KeyHint {
                        action: modelData.id
                        // The glyph of a state where it has one (a star that is off).
                        icon: modelData.icon || ""
                        required property var modelData
                        required property int index
                        objectName: "action" + index
                        visible: index < keyRow.shown
                        keys: modelData.keys
                        label: modelData.label
                        onActivated: modelData.id === "moveTo" ? root.moveRequested() : mail.runMessageItem(modelData.id)
                    }
                }
                KeyHint {
                    id: moreHint
                    action: "menu"
                    objectName: "actionMore"
                    keys: mail.keyOf("menu")
                    label: qsTr("More Actions")
                    onActivated: root.menuRequested()
                }
            }
            // Without the message's actions (none selected) the Assistant
            // still keeps to the right end.
            Item {
                visible: keyRows.count === 0
                Layout.fillWidth: true
            }
            Row {
                id: assistantKeys
                objectName: "assistantActions"
                visible: assistant.state.shown === true || assistant.panel.shown === true
                Layout.alignment: Qt.AlignTop | Qt.AlignRight
                spacing: root.px(20)
                // The ✦ menu (window/assistant.go): while the Assistant shows.
                KeyHint {
                    id: assistantHint
                    action: "assistant"
                    objectName: "actionAssistant"
                    // Its name beside the sparkles in the mouse's look too: the one
                    // action of the bar that is new to most, so it says what it is.
                    value: actionStyle.icons ? assistant.state.title || "" : ""
                    visible: assistant.state.shown === true
                    keys: mail.keyOf("assistant")
                    label: assistant.state.title || ""
                    onActivated: root.assistantRequested()
                }
                // Show Assistant: the panel of In App, while it is folded,
                // and only where ✦ does not open it anyway (a click on ✦
                // opens it while In App is chosen; Alt+A still does).
                KeyHint {
                    id: panelToggle
                    action: "assistantPanel"
                    objectName: "actionAssistantPanel"
                    visible: assistant.panel.shown === true && !root.assistantPanelOpen
                             && !(assistant.state.shown === true && assistant.state.opensPanel === true)
                    keys: mail.keyOf("assistantPanel")
                    label: assistant.panel.show || ""
                    onActivated: root.assistantPanelRequested()
                }
            }
        }
    }
}
