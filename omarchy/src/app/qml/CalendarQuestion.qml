// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A question of the Calendar (calendarbridge.h, signal `question`: the
// GTK client's Adw.AlertDialog), in the look of the window's own question
// (Question.qml): its heading, its body, and its choices as buttons in
// their order, from the right. Enter gives the default choice (`default`,
// drawn primary), Escape and a click beside it are always "cancel". The
// answer goes back as action("answerQuestion", {id, choice}); a question
// withdrawn (questionClosed) closes with no answer. The window that shows
// it holds the keys: it calls accept() and cancel(), and answer("confirm")
// and toggleCheck() where it has keys for them. A question with `check`
// {title, checked} has a check box under the body (the dialog's extra
// child), sent back as answerQuestion's `checked`. Signed mail's
// questions (signaturebridge.h) come in the same shape with the key's
// `fingerprint`, drawn monospace under the body (signature_details.go
// confirmKey's extra child); their answer goes to `target`, the object
// that asked.
Item {
    id: root
    // {id, owner, heading, body, choices [{id, title, style}], default,
    //  check?}
    property var question: null
    readonly property bool open: question !== null
    // The check box as it stands.
    property bool checked: false
    readonly property bool hasCheck: root.question !== null && !!root.question.check
    // The keys the window gives the choice "confirm" and the check box
    // ("" none): Preferences' Ctrl+Enter and d.
    property string confirmKeys: ""
    property string checkKeys: ""
    // Who asked, and who hears the answer: the calendar unless show() was
    // told otherwise.
    property var target: calendar

    visible: open

    function px(n) { return Math.round(n * look.scale) }

    function show(q, asker) {
        root.target = asker || calendar
        root.checked = !!(q && q.check && q.check.checked)
        root.question = q
    }
    function toggleCheck() {
        if (root.hasCheck)
            root.checked = !root.checked
    }
    // The question `id` was withdrawn.
    function withdraw(id) {
        if (root.question && root.question.id === id)
            root.question = null
    }
    function answer(choice) {
        if (!root.question)
            return
        const id = root.question.id
        const args = { id: id, choice: choice }
        if (root.hasCheck)
            args.checked = root.checked
        root.question = null
        root.target.action("answerQuestion", args)
    }
    function accept() { answer(root.question && root.question.default ? root.question.default : "cancel") }
    function cancel() { answer("cancel") }

    // The choices from the right: the last of GTK's order stands at the
    // right end, as an Adw.AlertDialog draws them.
    readonly property var choices: root.question && root.question.choices ? root.question.choices : []

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: root.cancel()
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    Rectangle {
        objectName: "calendarQuestion"
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(48), root.px(480))
        height: column.implicitHeight + root.px(44)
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
            anchors.margins: root.px(22)
            spacing: root.px(12)
            Txt {
                objectName: "calendarQuestionHeading"
                text: root.question ? root.question.heading : ""
                color: look.bright
                font.bold: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Txt {
                objectName: "calendarQuestionBody"
                visible: text !== ""
                text: root.question && root.question.body ? root.question.body : ""
                color: theme.foreground
                wrapMode: Text.Wrap
                maximumLineCount: 12
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Txt {
                objectName: "calendarQuestionFingerprint"
                visible: text !== ""
                text: root.question && root.question.fingerprint ? root.question.fingerprint : ""
                color: theme.foreground
                font.family: "monospace"
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            KeyHint {
                objectName: "calendarQuestionCheck"
                visible: root.hasCheck
                action: root.checked ? "checked" : "unchecked"
                tip: root.hasCheck ? translator.plain(root.question.check.title || "") : ""
                // As an icon the check's box and what it is about.
                value: tip
                checkable: true
                checked: root.checked
                Layout.fillWidth: true
                keys: root.checkKeys
                label: (root.checked ? "[x] " : "[ ] ") + tip
                onActivated: root.toggleCheck()
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: root.px(6)
                spacing: root.px(actionStyle.icons ? 10 : 24)
                layoutDirection: Qt.RightToLeft
                Repeater {
                    // From the right: the last choice first.
                    model: root.choices.slice().reverse()
                    delegate: KeyHint {
                        required property var modelData
                        readonly property bool isDefault: root.question !== null && modelData.id === root.question.default
                        objectName: "calendarQuestion_" + modelData.id
                        button: true
                        action: modelData.id === "cancel" ? "cancel" : "calAnswer"
                        primary: isDefault
                        destructive: modelData.style === "destructive" && !isDefault
                        // Enter gives the default, Escape is Cancel.
                        keys: isDefault ? "Enter" : modelData.id === "cancel" ? "Esc"
                              : modelData.id === "confirm" ? root.confirmKeys : ""
                        label: translator.plain(modelData.title)
                        onActivated: root.answer(modelData.id)
                    }
                }
            }
        }
    }
}
