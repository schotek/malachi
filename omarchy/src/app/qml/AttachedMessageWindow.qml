// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// An attached message (a message/rfc822 or .eml part) shown read-only in a
// window of its own, opened from its chip (embedded_window.blp,
// embedded.go): the attached message's subject as the window's title, under
// it "Attached to “…”" with the containing message's, then the message as
// the reading pane shows it (MessageView over the window's own reader
// `host.reader`, which shows message.embedded's answer). Its bar of remote
// images offers only "load now" (p); its own attachments only name
// themselves. No actions: the message has no id of its own, so there is
// nothing to flag, move or reply to. Escape closes it.
//
// Its keys are a few of the message window's (keytable, section Message):
// p, Space and Shift+Space, Esc, and a link's question's Enter and
// Ctrl+Enter. Its size is fixed (820×620) and never remembered.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: aw
    required property var host
    readonly property var messageReader: host.reader

    width: host.openWidth
    height: host.openHeight
    minimumWidth: host.minimumWidth
    minimumHeight: host.minimumHeight
    title: messageReader.subject !== "" ? messageReader.subject : qsTr("Attached Message")
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    readonly property bool keys: !aw.host.questionOpen

    onClosing: aw.host.closed()

    // The window goes (messagewindows.cpp retire): its browser view is let
    // go through the gate before the window is.
    function releaseViews() {
        message.releaseViews()
    }

    function goBack() {
        if (aw.host.questionOpen)
            aw.host.cancelQuestion()
        else if (aw.host.toastText !== "")
            aw.host.dismissToast()
        else
            aw.close()
    }

    // --- the keys (keytable, section Message: those that act here)
    Shortcut { sequence: "P"; enabled: aw.keys && aw.messageReader.remoteBarVisible; onActivated: aw.messageReader.loadImages() }
    Shortcut { sequence: "Space"; enabled: aw.keys; onActivated: message.scrollPage(1) }
    Shortcut { sequence: "Shift+Space"; enabled: aw.keys; onActivated: message.scrollPage(-1) }
    Shortcut { sequence: "Escape"; onActivated: aw.goBack() }
    // A link's question: Enter cancels it, its yes is a key of its own.
    Shortcut { sequence: "Return"; enabled: aw.host.questionOpen; onActivated: aw.host.cancelQuestion() }
    Shortcut { sequence: "Enter"; enabled: aw.host.questionOpen; onActivated: aw.host.cancelQuestion() }
    Shortcut { sequence: "Ctrl+Return"; enabled: aw.host.questionOpen; onActivated: aw.host.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: aw.host.questionOpen; onActivated: aw.host.confirmQuestion() }

    Item {
        anchors.fill: parent

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The window title's subtitle (embedded.go show).
            Txt {
                objectName: "attachedTo"
                text: aw.host.subtitle
                color: look.dim
                elide: Text.ElideRight
                Layout.fillWidth: true
                Layout.leftMargin: aw.px(22)
                Layout.rightMargin: aw.px(22)
                Layout.topMargin: aw.px(12)
            }

            // Its pictures arrive inlined: no part server, so no prefix.
            MessageView {
                id: message
                objectName: "attachedMessage"
                messageReader: aw.messageReader
                inWindow: true
                embedded: true
                Layout.fillWidth: true
                Layout.fillHeight: true
            }

            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            Flow {
                objectName: "attachedActions"
                Layout.fillWidth: true
                Layout.leftMargin: aw.px(22)
                Layout.rightMargin: aw.px(22)
                Layout.topMargin: aw.px(10)
                Layout.bottomMargin: aw.px(10)
                spacing: aw.px(20)
                KeyHint {
                    action: "msgClose"
                    objectName: "attachedClose"
                    keys: aw.host.keyOf("msgClose")
                    label: translator.plain(qsTr("Close"))
                    onActivated: aw.close()
                }
            }
        }

        Toast {
            source: aw.host
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: aw.px(52)
        }
        Question {
            source: aw.host
            anchors.fill: parent
        }
    }
}
