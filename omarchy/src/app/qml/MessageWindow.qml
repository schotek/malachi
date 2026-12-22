// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// A message in a window of its own (message_window.blp): the subject as
// the window's title, the message as the reading pane shows it
// (MessageView, with the window's own reader `host.reader`), and under it
// the actions of the message as keys (app/keytable.h, section Message),
// with the ✦ Assistant menu while the Assistant shows (`assistant`).
// Escape closes it. Every string of the message is plain text, and its HTML
// is only ever in the locked view.
//
// It opens at the size the user last gave a message window, and every size
// the user gives it is remembered (once it rested a moment, and when it
// closes) unless the window is maximized or full screen
// (core/messagewindow.h).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: mw
    required property var host
    readonly property var messageReader: host.reader

    width: host.openWidth
    height: host.openHeight
    minimumWidth: host.minimumWidth
    minimumHeight: host.minimumHeight
    title: messageReader.subject !== "" ? messageReader.subject : translator.plain(qsTr("Message"))
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    readonly property bool overlay: mw.host.questionOpen || bulkQuestion.open || help.open || picker.open || addContact.open
    readonly property bool keys: !overlay

    // The size is the user's only while the window is neither maximized
    // nor full screen.
    onClosing: {
        sizeRest.stop()
        mw.host.closed(mw.width, mw.height, mw.visibility === Window.Windowed)
    }
    // Every size the user gives the window, once it rested (GTK writes the
    // window's default size on every change): a window still open at Quit
    // keeps it.
    Timer {
        id: sizeRest
        interval: 400
        onTriggered: mw.host.resized(mw.width, mw.height, mw.visibility === Window.Windowed)
    }
    onWidthChanged: if (visible) sizeRest.restart()
    onHeightChanged: if (visible) sizeRest.restart()

    // The window goes (messagewindows.cpp retire): its browser view is let
    // go through the gate before the window is.
    function releaseViews() {
        sizeRest.stop()
        message.releaseViews()
    }

    // Change Status (message_window.go change-status): the menu of the
    // message's issue on this window, its rows once the site answered.
    function openTransitions() {
        if (mw.host.issues && mw.host.openTransitions())
            picker.show("transition", mw.host.issues.menuTitle, mw.host.issues.menuItems, mw.host.issues.menuGeneration)
    }
    Connections {
        target: mw.host.issues
        function onMenuChanged() {
            if (picker.open && picker.purpose === "transition" && picker.subject === mw.host.issues.menuGeneration)
                picker.replace(mw.host.issues.menuItems)
        }
    }
    Connections {
        target: picker
        function onOpenChanged() {
            if (!picker.open && picker.purpose === "transition" && mw.host.issues)
                mw.host.issues.closeMenu()
        }
    }
    // The menu of an attachment: View for an attached message, Open in the
    // default application (Save As is the main window's).
    property string attachmentMenuHandle: ""
    function openAttachmentMenu(index) {
        const row = mw.messageReader.attachments[index]
        mw.openAttachmentMenuOf(mw.messageReader.attachmentHandle(index), row ? row.name : "")
    }
    // A picture the message shows inline: the menu of its part.
    function openImageMenu(url) {
        const handle = mw.messageReader.imageHandle(url)
        mw.openAttachmentMenuOf(handle, handle === "" ? "" : mw.messageReader.handleFileName(handle))
    }
    function openAttachmentMenuOf(handle, title) {
        const items = mw.messageReader.attachmentMenu(handle, false)
        if (handle === "" || items.length === 0)
            return
        mw.attachmentMenuHandle = handle
        let rows = items
        // "Ask the Assistant…" while the Assistant shows (bindAskItem).
        if (assistant.state.shown === true) {
            assistant.action("refresh")
            rows = items.concat([{ id: "ask", label: assistant.state.askFile, enabled: mw.host.canAskAssistant(handle),
                                   depth: 0, section: true }])
        }
        picker.show("attachment", title, rows)
    }
    // The ✦ Assistant menu on this window's message (assistantbridge.h).
    function openAssistantMenu() {
        if (assistant.state.shown !== true)
            return
        const menu = mw.host.assistantMenu()
        if (menu.items && menu.items.length > 0)
            picker.show("assistant", menu.title, menu.items)
    }
    // An address of the header (addresses.go chip): its menu, Copy
    // Address, New Message and the contacts item (contacts_chips.go: Show
    // Contact, or Add to Contacts… over this window).
    readonly property string owner: "window:" + mw.host.prefix
    property var addressMenuFor: ({})
    function openAddressMenu(name, address, full) {
        if (address === "")
            return
        mw.addressMenuFor = { name: name, address: address }
        picker.show("address", full !== "" ? full : address, mail.addressMenu(mw.messageReader.messageId, address))
    }
    // @: the header's addresses, one picked first.
    property var addressRows: []
    function openAddresses() {
        mw.addressRows = message.addressItems()
        picker.show("addresses", qsTr("Addresses of the message"), mw.addressRows)
    }
    Connections {
        target: contacts
        function onChipsChanged() {
            if (picker.open && picker.purpose === "address")
                picker.replace(mail.addressMenu(mw.messageReader.messageId, mw.addressMenuFor.address || ""))
        }
        function onChipToast(owner, text) {
            if (owner === mw.owner)
                mw.host.showToast(text)
        }
    }
    // Bulk mail's questions over this window (bulkbridge.h): Unsubscribe's
    // confirmation of the strip's button or n, and the dialog after an
    // unverified request. Enter is their default (GTK's suggested
    // answer), Escape Cancel.
    Connections {
        target: bulkmail
        function onQuestion(question) {
            if (question.owner === mw.owner)
                bulkQuestion.show(question, bulkmail)
        }
    }
    function run(id) {
        if (id === "msgChangeStatus")
            mw.openTransitions()
        else
            mw.host.run(id)
    }

    // Enter: the sheet's Add, a question's default (Cancel; bulk mail's
    // suggested answer), a picker's row.
    function goOn() {
        if (addContact.open)
            addContact.confirm()
        else if (bulkQuestion.open)
            bulkQuestion.accept()
        else if (mw.host.questionOpen)
            mw.host.cancelQuestion()
        else if (picker.open)
            picker.accept()
    }
    function goBack() {
        if (addContact.open)
            addContact.cancel()
        else if (help.open)
            help.open = false
        else if (picker.open)
            picker.close()
        else if (bulkQuestion.open)
            bulkQuestion.cancel()
        else if (mw.host.questionOpen)
            mw.host.cancelQuestion()
        else if (mw.host.toastText !== "")
            mw.host.dismissToast()
        else
            mw.close()
    }

    // --- the keys (keytable, section Message)
    Shortcut { sequence: "R"; enabled: mw.keys; onActivated: mw.host.run("msgReply") }
    Shortcut { sequence: "Shift+R"; enabled: mw.keys; onActivated: mw.host.run("msgReplyAll") }
    Shortcut { sequence: "F"; enabled: mw.keys; onActivated: mw.host.run("msgForward") }
    Shortcut { sequence: "A"; enabled: mw.keys; onActivated: mw.host.run("msgArchive") }
    Shortcut { sequence: "D"; enabled: mw.keys; onActivated: mw.host.run("msgTrash") }
    Shortcut { sequence: "#"; enabled: mw.keys; onActivated: mw.host.run("msgTrash") }
    Shortcut { sequence: "Delete"; enabled: mw.keys; onActivated: mw.host.run("msgTrash") }
    Shortcut { sequence: "S"; enabled: mw.keys; onActivated: mw.host.run("msgStar") }
    Shortcut { sequence: "U"; enabled: mw.keys; onActivated: mw.host.run("msgUnread") }
    Shortcut { sequence: "Shift+T"; enabled: mw.keys; onActivated: mw.openTransitions() }
    Shortcut { sequence: "Shift+A"; enabled: mw.keys && assistant.state.shown === true; onActivated: mw.openAssistantMenu() }
    // Print… of the message (message_window.go msg.print).
    Shortcut { sequence: "Ctrl+P"; enabled: mw.keys; onActivated: mw.host.run("msgPrint") }
    // The menu on the window.
    Shortcut { sequence: "J"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "Down"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "K"; enabled: picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "Up"; enabled: picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "P"; enabled: mw.keys && mw.messageReader.remoteBarVisible; onActivated: mw.messageReader.loadImages() }
    Shortcut { sequence: "Shift+P"; enabled: mw.keys && mw.messageReader.remoteBarVisible; onActivated: mw.messageReader.trustSender() }
    Shortcut { sequence: "Shift+D"; enabled: mw.keys && mw.messageReader.picturesBarVisible; onActivated: mw.messageReader.downloadPictures() }
    Shortcut { sequence: "."; enabled: mw.keys && mw.messageReader.quotedButtonVisible; onActivated: mw.messageReader.toggleQuoted() }
    Shortcut { sequence: "N"; enabled: mw.keys; onActivated: bulkmail.unsubscribe(mw.messageReader.bulk, mw.owner) }
    Shortcut { sequence: "Space"; enabled: mw.keys; onActivated: message.scrollPage(1) }
    Shortcut { sequence: "Shift+Space"; enabled: mw.keys; onActivated: message.scrollPage(-1) }
    Shortcut { sequence: "?"; enabled: !mw.host.questionOpen && !bulkQuestion.open && !picker.open; onActivated: help.open = !help.open }
    Shortcut { sequence: "F1"; enabled: !mw.host.questionOpen && !bulkQuestion.open && !picker.open; onActivated: help.open = !help.open }
    Shortcut { sequence: "Escape"; onActivated: mw.goBack() }
    // A question: Enter cancels it, its yes is a key of its own.
    Shortcut { sequence: "Return"; enabled: mw.host.questionOpen || bulkQuestion.open || picker.open || addContact.open; onActivated: mw.goOn() }
    Shortcut { sequence: "Enter"; enabled: mw.host.questionOpen || bulkQuestion.open || picker.open || addContact.open; onActivated: mw.goOn() }
    // The header's addresses and their menus; More Details… while Add to
    // Contacts… is open.
    Shortcut { sequence: "@"; enabled: mw.keys; onActivated: mw.openAddresses() }
    Shortcut { sequence: "Ctrl+D"; enabled: addContact.open; onActivated: addContact.more() }
    Shortcut { sequence: "Ctrl+Return"; enabled: mw.host.questionOpen; onActivated: mw.host.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: mw.host.questionOpen; onActivated: mw.host.confirmQuestion() }

    Item {
        anchors.fill: parent

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            MessageView {
                id: message
                objectName: "windowMessage"
                messageReader: mw.messageReader
                prefix: mw.host.prefix
                inWindow: true
                issueView: mw.host.issueCard
                // One card per window: its message names it.
                invitationHandle: "window:" + mw.host.prefix
                bulkOwner: mw.owner
                Layout.fillWidth: true
                Layout.fillHeight: true
                onIssueOpenRequested: mw.host.openIssue()
                onStatusRequested: mw.openTransitions()
                onAttachmentMenuRequested: function (index) { mw.openAttachmentMenu(index) }
                onAttachedMessageRequested: function (index) { mw.host.viewAttachedMessage(mw.messageReader.attachmentHandle(index)) }
                onImageMenuRequested: function (url) { mw.openImageMenu(url) }
                onAddressMenuRequested: function (name, address, full) { mw.openAddressMenu(name, address, full) }
            }

            // --- the actions of the message, as keys
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1; visible: keyRow.visible }
            Flow {
                id: keyRow
                objectName: "windowActions"
                visible: actionRows.count > 0
                Layout.fillWidth: true
                Layout.leftMargin: mw.px(22)
                Layout.rightMargin: mw.px(22)
                Layout.topMargin: mw.px(10)
                Layout.bottomMargin: mw.px(10)
                spacing: mw.px(20)
                Repeater {
                    id: actionRows
                    model: mw.host.actionKeys
                    delegate: KeyHint {
                        action: modelData.id
                        // The glyph of a state where it has one (a star that is off).
                        icon: modelData.icon || ""
                        required property var modelData
                        required property int index
                        objectName: "windowAction" + index
                        keys: modelData.keys
                        label: modelData.label
                        onActivated: mw.run(modelData.id)
                    }
                }
                // No ✦ button here (the owner's choice): Shift+A still
                // opens the Assistant's menu of this message.
                KeyHint {
                    action: "msgClose"
                    keys: mw.host.keyOf("msgClose")
                    label: translator.plain(qsTr("Close"))
                    onActivated: mw.close()
                }
            }
        }

        Toast {
            source: mw.host
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: mw.px(52)
        }
        Picker {
            id: picker
            anchors.fill: parent
            onPicked: function (purpose, id, subject) {
                if (purpose === "transition" && mw.host.issues)
                    mw.host.issues.pick(id)
                else if (purpose === "attachment" && id === "view")
                    mw.host.viewAttachedMessage(mw.attachmentMenuHandle)
                else if (purpose === "attachment" && id === "open")
                    mw.messageReader.openHandle(mw.attachmentMenuHandle)
                else if (purpose === "attachment" && id === "ask")
                    mw.host.askAssistantAttachment(mw.attachmentMenuHandle)
                else if (purpose === "assistant")
                    mw.host.runAssistant(id)
                else if (purpose === "addresses") {
                    const row = mw.addressRows[parseInt(id)]
                    if (row)
                        mw.openAddressMenu(row.name, row.address, row.label)
                } else if (purpose === "address") {
                    const say = mail.runAddressItem(id, mw.messageReader.accountId, mw.messageReader.messageId,
                                                    mw.addressMenuFor.name || "", mw.addressMenuFor.address || "", mw.owner)
                    if (say !== "")
                        mw.host.showToast(say)
                }
            }
        }
        // Add to Contacts… of an address over this window.
        AddContactSheet {
            id: addContact
            anchors.fill: parent
            owner: mw.owner
            moreKeys: mw.host.keyOf("msgAddressMore")
            moreAction: "msgAddressMore"
            onClosed: mw.contentItem.forceActiveFocus()
        }
        Question {
            source: mw.host
            anchors.fill: parent
        }
        CalendarQuestion {
            id: bulkQuestion
            anchors.fill: parent
            target: bulkmail
        }
        HelpSheet {
            id: help
            anchors.fill: parent
            sections: help.open ? mw.host.helpSections() : []
        }
    }
}
