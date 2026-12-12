// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The quick-reply bar under the message on show: a field of one to five
// lines and its actions as keys. What it sends and to whom is the core's
// (core/quickreplybar.h, `quickReply`); the field holds plain text, which
// is the user's own.
//
// Enter is a new line; the keys of the bar go with Ctrl and are the main
// window's Shortcuts (Main.qml), which act while this field has the
// keyboard. While a reply is on its way the field refuses edits.
Item {
    id: root

    readonly property bool editing: field.activeFocus
    // The mouse's look (Toolbar Display at Icons Only): the bar is buttons.
    readonly property bool mouseLook: actionStyle.icons
    // In a narrow pane the mode shows as its key alone, as the bubbles show
    // the short date (quick_reply_bar.go followWidth).
    readonly property bool iconOnly: quickReply.iconOnly(width / look.scale)
    // The mode is picked from a menu, which the window owns.
    signal modeRequested()

    function px(n) { return Math.round(n * look.scale) }
    function take() { field.forceActiveFocus() }

    implicitHeight: column.implicitHeight

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: root.px(6)

        // The mouse's look, as macOS draws the bar: one row of the mode's
        // button (its icon, its name and ▾: the menu of the modes; on an
        // issue the mode alone), the field, Open in a Window, Forward and
        // Send, Send the accent's. The text look: the field alone here, its
        // keys under it.
        RowLayout {
            objectName: "quickReplyRow"
            Layout.fillWidth: true
            spacing: root.px(8)
            PushButton {
                id: modeButton
                objectName: "quickReplyModeButton"
                visible: root.mouseLook
                Layout.alignment: Qt.AlignBottom
                // The menu: the modes, and Forward… after them.
                readonly property bool menu: quickReply.modes.length > 1 || quickReply.canForward
                readonly property string glyph: actionStyle.glyph(quickReply.comment ? "quickReply"
                                                                  : quickReply.replyAll ? "replyAll" : "reply")
                fontFamily: actionStyle.iconFamily
                text: root.iconOnly ? glyph + (menu ? " ▾" : "")
                                    : glyph + "  " + translator.plain(quickReply.modeLabel) + (menu ? "  ▾" : "")
                tip: translator.plain(quickReply.modeTooltip || quickReply.modeLabel)
                keys: menu ? mail.keyOf("quickMode") : ""
                enabled: menu && quickReply.canOpen
                leftPadding: root.px(12)
                rightPadding: root.px(12)
                implicitWidth: Math.ceil(contentItem.implicitWidth) + leftPadding + rightPadding
                onClicked: root.modeRequested()
            }
        Rectangle {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignBottom
            Layout.preferredHeight: Math.max(root.mouseLook ? root.px(34) : 0, Math.min(field.lineHeightPx * 5, Math.max(field.lineHeightPx, field.contentHeight)) + root.px(14))
            radius: theme.radius
            color: "transparent"
            border.width: 1
            border.color: field.activeFocus ? theme.accent : look.line

            Flickable {
                id: flick
                anchors.fill: parent
                anchors.margins: root.px(7)
                contentHeight: field.contentHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                // The line being typed stays in view.
                function follow(r) {
                    if (contentY > r.y)
                        contentY = r.y
                    else if (contentY + height < r.y + r.height)
                        contentY = r.y + r.height - height
                }
                TextEdit {
                    id: field
                    objectName: "quickReplyField"
                    readonly property real lineHeightPx: Math.ceil(metrics.height)
                    width: flick.width
                    height: Math.max(flick.height, contentHeight)
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    color: theme.foreground
                    selectionColor: look.selection
                    selectedTextColor: look.bright
                    font: placeholder.font
                    selectByMouse: true
                    // A reply on its way is not edited (the text is what
                    // was sent, and stays when the send fails).
                    readOnly: quickReply.sending
                    onTextChanged: if (text !== quickReply.text) quickReply.text = text
                    onCursorRectangleChanged: flick.follow(cursorRectangle)
                    Connections {
                        target: quickReply
                        // The bar's text is the core's: another message's
                        // text, or none after a send.
                        function onChanged() {
                            if (field.text !== quickReply.text)
                                field.text = quickReply.text
                        }
                    }
                    FontMetrics {
                        id: metrics
                        font: field.font
                    }
                }
            }
            Txt {
                id: placeholder
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: root.px(7)
                visible: field.text === "" && !field.activeFocus
                objectName: "quickReplyPlaceholder"
                text: quickReply.placeholder
                color: look.dim
                elide: Text.ElideRight
            }
            MouseArea {
                anchors.fill: parent
                visible: !field.activeFocus
                cursorShape: Qt.IBeamCursor
                onClicked: root.take()
            }
        }
            PushButton {
                objectName: "quickReplyOpenButton"
                visible: root.mouseLook
                Layout.alignment: Qt.AlignBottom
                square: true
                fontFamily: actionStyle.iconFamily
                text: actionStyle.glyph("quickWindow")
                tip: translator.plain(quickReply.openWindowLabel)
                keys: mail.keyOf("quickWindow")
                enabled: quickReply.canOpen
                onClicked: quickReply.openInWindow()
            }
            PushButton {
                objectName: "quickReplyForwardButton"
                visible: root.mouseLook && quickReply.canForward
                Layout.alignment: Qt.AlignBottom
                square: true
                fontFamily: actionStyle.iconFamily
                text: actionStyle.glyph("quickForward")
                tip: translator.plain(quickReply.forwardLabel)
                keys: mail.keyOf("quickForward")
                onClicked: quickReply.forward()
            }
            PushButton {
                objectName: "quickReplySendButton"
                visible: root.mouseLook
                Layout.alignment: Qt.AlignBottom
                square: true
                primary: true
                fontFamily: actionStyle.iconFamily
                text: actionStyle.glyph("quickSend")
                tip: translator.plain(quickReply.sendLabel)
                keys: mail.keyOf("quickSend")
                enabled: quickReply.canSend
                onClicked: quickReply.send()
            }
        }
        // The text look: the keys of the bar, one after another.
        Flow {
            objectName: "quickReplyKeys"
            visible: !root.mouseLook
            Layout.fillWidth: true
            spacing: root.px(20)
            KeyHint {
                action: "quickReply"
                tip: translator.plain(quickReply.modeLabel)
                value: label
                visible: !root.editing
                objectName: "quickReplyFocus"
                keys: mail.keyOf("quickReply")
                label: root.iconOnly ? "" : translator.plain(quickReply.modeLabel)
                onActivated: root.take()
            }
            KeyHint {
                action: "quickSend"
                visible: root.editing
                objectName: "quickReplySend"
                keys: mail.keyOf("quickSend")
                label: translator.plain(quickReply.sendLabel)
                enabled_: quickReply.canSend
                onActivated: quickReply.send()
            }
            KeyHint {
                action: "quickMode"
                // The glyph of the mode it is in.
                icon: quickReply.comment ? "quickReply" : quickReply.replyAll ? "replyAll" : "reply"
                tip: translator.plain(quickReply.modeLabel)
                value: label
                visible: root.editing && quickReply.modes.length > 1
                objectName: "quickReplyMode"
                keys: mail.keyOf("quickMode")
                label: root.iconOnly ? "" : translator.plain(quickReply.modeLabel)
                enabled_: quickReply.canOpen
                onActivated: root.modeRequested()
            }
            KeyHint {
                action: "quickWindow"
                visible: root.editing
                objectName: "quickReplyWindow"
                keys: mail.keyOf("quickWindow")
                label: translator.plain(quickReply.openWindowLabel)
                enabled_: quickReply.canOpen
                onActivated: quickReply.openInWindow()
            }
            KeyHint {
                action: "quickForward"
                visible: root.editing && quickReply.canForward
                objectName: "quickReplyForward"
                keys: mail.keyOf("quickForward")
                label: translator.plain(quickReply.forwardLabel)
                onActivated: quickReply.forward()
            }
        }
    }
}
