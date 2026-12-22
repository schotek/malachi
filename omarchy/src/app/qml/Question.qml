// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The one question of a window, on the window's own surface: an action
// that asks first (Move to Trash?, Empty Trash?), a link of a message
// (Open This Link?), and in a compose window closing with unsaved text
// (Save Draft, Discard, Cancel). Enter gives the default answer of the
// GTK client's dialog: Cancel for a question that destroys, sends or opens
// something (`questionDestructive`), whose yes is then Ctrl+Enter, and
// Save Draft for the question on closing. Escape and a click beside it
// answer no: leaving a question never does what it asks about.
// `source` is the object that asks: the main window's `mail`, or a compose
// window's own.
Item {
    id: root
    property var source: mail
    visible: source.questionOpen

    function px(n) { return Math.round(n * look.scale) }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: root.source.cancelQuestion()
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    Rectangle {
        objectName: "question"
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
                objectName: "questionHeading"
                text: root.source.questionHeading
                color: look.bright
                font.bold: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Txt {
                visible: text !== ""
                objectName: "questionBody"
                text: root.source.questionBody
                color: theme.foreground
                // A notice is a sentence; any other body may be one long
                // subject or address.
                wrapMode: root.source.questionNotice === true ? Text.Wrap : Text.WrapAnywhere
                maximumLineCount: 8
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            // Where a link leads: the host by itself, whole, and under it
            // the whole address from its start. Neither is elided, so no
            // length of a text or of a path takes the host out of view.
            Txt {
                visible: text !== ""
                objectName: "questionHost"
                text: root.source.questionHost
                color: look.bright
                font.bold: true
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }
            Item {
                visible: address.text !== ""
                clip: true
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(address.implicitHeight, root.px(120))
                Txt {
                    id: address
                    objectName: "questionAddress"
                    width: parent.width
                    text: root.source.questionAddress
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.WrapAnywhere
                }
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: root.px(6)
                spacing: root.px(24)
                layoutDirection: Qt.RightToLeft
                KeyHint {
                    button: true
                    // A notice has no yes.
                    visible: label !== ""
                    action: "questionConfirm"
                    objectName: "questionConfirm"
                    keys: root.source.questionConfirmKey
                    label: root.source.questionConfirm
                    onActivated: root.source.confirmQuestion()
                }
                // A third answer (Discard, of the close question).
                KeyHint {
                    button: true
                    action: "alternative"
                    visible: label !== ""
                    objectName: "questionAlt"
                    keys: root.source.questionAltKey
                    label: root.source.questionAlt
                    onActivated: root.source.altQuestion()
                }
                KeyHint {
                    button: true
                    // Enter answers Cancel (GTK's ConfirmDestructive).
                    primary: true
                    action: "cancel"
                    objectName: "questionCancel"
                    keys: "Esc"
                    label: root.source.questionCancel
                    onActivated: root.source.cancelQuestion()
                }
            }
        }
    }
}
