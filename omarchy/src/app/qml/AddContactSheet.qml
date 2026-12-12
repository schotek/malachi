// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// Add to Contacts… of an address chip (GTK contacts_chips.go
// addToContacts, docs/plans/address-book.md W4 b): a small sheet over the
// window with the header's name prefilled and selected (the sender wrote
// it, and the line under it says so), the address, and the book to save
// in. Nothing is saved before Add (Enter); More Details… opens the whole
// form in the Contacts window; Escape closes it. Tab walks the fields,
// ← → choose the book. The state is the Contacts bridge's `adder`
// (contactsbridge.h), drawn by the window it is for (`owner`); its texts
// are ui/internal/contacts', and the name and the address are plain text.
// The window holds the keys (Enter, Escape, More Details…'s).
Item {
    id: sheet
    // "main", or "window:<prefix>" of a message window.
    property string owner: "main"
    // The key and the table's id of More Details… in this window.
    property string moreKeys: ""
    property string moreAction: ""
    readonly property var st: contacts.adder
    readonly property bool open: st.open === true && st.owner === sheet.owner
    // The sheet went: the window takes the keyboard back.
    signal closed()

    visible: open

    function px(n) { return Math.round(n * look.scale) }

    function confirm() {
        if (sheet.open && sheet.st.canAdd === true)
            contacts.action("adderSave")
    }
    function cancel() {
        if (sheet.open)
            contacts.action("adderClose")
    }
    function more() {
        if (sheet.open)
            contacts.action("adderMore")
    }

    // A new sheet makes its fields anew: the name selected when it came
    // from the header, else the cursor at its end.
    property int shownKey: -1
    onOpenChanged: sheet.settle()
    Connections {
        target: contacts
        function onAdderChanged() { sheet.settle() }
    }
    function settle() {
        if (!sheet.open) {
            if (sheet.shownKey !== -1) {
                sheet.shownKey = -1
                sheet.closed()
            }
            return
        }
        if (sheet.st.key === sheet.shownKey)
            return
        sheet.shownKey = sheet.st.key
        // Set anew even when equal: the fields may hold typed text.
        nameField.text = ""
        nameField.text = sheet.st.name || ""
        emailField.text = ""
        emailField.text = sheet.st.address || ""
        nameField.take()
        if (sheet.st.selectName === true)
            nameField.field.selectAll()
        else
            nameField.field.cursorPosition = nameField.field.text.length
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onClicked: sheet.cancel()
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    Rectangle {
        objectName: "addContactSheet"
        anchors.centerIn: parent
        width: Math.min(parent.width - sheet.px(48), sheet.px(420))
        height: column.implicitHeight + sheet.px(44)
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        MouseArea { anchors.fill: parent }
        ColumnLayout {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: sheet.px(22)
            spacing: sheet.px(10)
            Txt {
                objectName: "addContactTitle"
                text: translator.plain(sheet.st.title || "")
                color: look.bright
                font.bold: true
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            FormField {
                id: nameField
                objectName: "addContactName"
                title: sheet.st.nameLabel || ""
                Layout.fillWidth: true
                onEdited: function (text) { contacts.action("adderName", { text: text }) }
            }
            // The name is the sender's text (contacts.SenderNameWarning).
            Txt {
                objectName: "addContactWarning"
                visible: text !== ""
                text: sheet.st.warning || ""
                color: look.dim
                font.pixelSize: sheet.px(11)
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            FormField {
                id: emailField
                objectName: "addContactEmail"
                title: sheet.st.emailLabel || ""
                Layout.fillWidth: true
                onEdited: function (text) { contacts.action("adderAddress", { text: text }) }
            }
            ChoiceField {
                objectName: "addContactBook"
                visible: (sheet.st.books || []).length > 0
                title: sheet.st.bookLabel || ""
                choices: sheet.st.books || []
                index: sheet.st.book || 0
                Layout.fillWidth: true
                onChosen: function (index) { contacts.action("adderBook", { index: index }) }
            }
            Txt {
                objectName: "addContactProblem"
                visible: text !== ""
                text: sheet.st.problem || ""
                color: look.danger
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: sheet.px(6)
                spacing: sheet.px(24)
                layoutDirection: Qt.RightToLeft
                KeyHint {
                    button: true
                    primary: true
                    action: "goOn"
                    objectName: "addContactAdd"
                    keys: "Enter"
                    label: translator.plain(sheet.st.addLabel || "")
                    enabled_: sheet.st.canAdd === true
                    onActivated: sheet.confirm()
                }
                KeyHint {
                    button: true
                    action: "cancel"
                    objectName: "addContactCancel"
                    keys: "Esc"
                    label: translator.plain(qsTr("_Cancel"))
                    onActivated: sheet.cancel()
                }
                KeyHint {
                    button: true
                    action: sheet.moreAction
                    objectName: "addContactMore"
                    keys: sheet.moreKeys
                    label: translator.plain(sheet.st.moreLabel || "")
                    onActivated: sheet.more()
                }
            }
        }
    }
}
