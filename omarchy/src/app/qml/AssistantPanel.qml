// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Assistant's panel of In App on the right of Mail (GTK's
// assistant_panel.blp and window/assistant_panel.go): the header (Hide,
// the title over "Claude Code · Sonnet", the profile's button, New
// Conversation), the context chip, the quick actions, "Another message is
// selected", the transcript (AssistantItem.qml), the action that waits for
// words, and the question field with Send, or Stop while it runs. All of
// it is `assistant.panel` and `assistant.transcript` (assistantbridge.h),
// the GTK client's assistantpanel.Controller through gobridge; a click is
// an action back.
//
// The field takes plain text: Enter sends, Shift+Enter is a new line, and
// while it has the keyboard every letter is the field's (the window's
// single keys stand aside, Main.qml typing). Escape gives up an action
// that waits for words, else gives the keyboard back to the window.
Item {
    id: root

    signal hideRequested()
    signal keyboardReleased()
    // A menu for the window's picker: the calendar of a card of events the
    // assistant proposed.
    signal pickRequested(string purpose, string title, var items)

    readonly property var panel: assistant.panel
    readonly property bool running: root.panel.running === true
    // The field (or a proposal's Edit…) has the keyboard.
    readonly property bool editing: field.activeFocus
    readonly property bool mouseLook: actionStyle.icons
    // Send can go, or Stop can stop the run.
    readonly property bool sendEnabled: root.running ? root.panel.stopEnabled === true
                                                     : root.panel.canSend === true && (field.text.trim() !== "" || root.panel.sendsEmpty === true)
    readonly property bool waitsForWords: (root.panel.pending ? root.panel.pending.label || "" : "") !== ""

    function px(n) { return Math.round(n * look.scale) }
    function takeKeyboard() {
        if (root.visible)
            field.forceActiveFocus()
    }
    // The event detail's Ask about This Event (calendar_assistant.go
    // askAboutEvent): the question in the field, the cursor at its end for
    // the user's words, the keyboard there.
    function setQuestion(text) {
        field.text = text
        field.cursorPosition = field.length
        Qt.callLater(root.takeKeyboard)
    }
    // Send (or Draft a Reply… without words): the words leave the field
    // once taken; declined, they come back (panelRestoreRequested).
    // Send, or Stop while it runs (the button and the key).
    function sendOrStop() {
        if (!root.sendEnabled)
            return
        if (root.running)
            assistant.action("panelStop")
        else
            root.send()
    }
    function send() {
        if (root.running || root.panel.canSend !== true)
            return
        const text = field.text
        if (text.trim() === "" && root.panel.sendsEmpty !== true)
            return
        if (assistant.action("panelSubmit", { text: text })) {
            field.text = ""
            transcript.stick = true
        }
    }

    Connections {
        target: assistant
        function onPanelRestoreRequested(text) {
            if (field.text === "")
                field.text = text
        }
    }

    Rectangle {
        anchors.fill: parent
        color: theme.background
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: root.px(12)
        spacing: root.px(10)

        // --- the header
        RowLayout {
            Layout.fillWidth: true
            spacing: root.px(actionStyle.icons ? 6 : 14)
            KeyHint {
                objectName: "assistantHide"
                // A cross: Hide closes the panel (Alt+A opens it again).
                action: "assistantHide"
                keys: mail.keyOf("assistantPanel")
                label: root.panel.hide || ""
                onActivated: root.hideRequested()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Txt {
                    objectName: "assistantTitle"
                    Layout.fillWidth: true
                    text: root.panel.title || ""
                    font.bold: true
                    color: look.bright
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
                Txt {
                    objectName: "assistantSubtitle"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.panel.subtitle || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
            }
            KeyHint {
                objectName: "assistantProfile"
                visible: !!root.panel.profile && root.panel.profile.shown === true
                icon: "assistantProfile"
                tip: root.panel.profile ? root.panel.profile.tip || "" : ""
                label: actionStyle.icons ? "" : tip
                onActivated: assistant.action("panelProfile")
            }
            KeyHint {
                objectName: "assistantNew"
                icon: "assistantNew"
                tip: root.panel.newLabel || ""
                label: actionStyle.icons ? "" : tip
                enabled_: root.panel.newEnabled === true
                onActivated: if (enabled_) assistant.action("panelNew")
            }
        }

        // --- the context chip: what the questions are about
        Rectangle {
            id: chipBox
            objectName: "assistantChip"
            Layout.fillWidth: true
            implicitHeight: chipRow.implicitHeight + root.px(10)
            radius: theme.radius
            color: look.raised
            border.width: 1
            border.color: look.line
            readonly property var chip: root.panel.chip || ({})
            RowLayout {
                id: chipRow
                anchors.fill: parent
                anchors.leftMargin: root.px(10)
                anchors.rightMargin: root.px(6)
                spacing: root.px(8)
                Txt {
                    readonly property string glyphId: ({ all: "assistantAll", message: "assistantMessage", conversation: "assistantConversation", several: "assistantSeveral" })[chipBox.chip.icon || "all"] || "assistantAll"
                    visible: actionStyle.iconFamily !== ""
                    text: actionStyle.glyph(glyphId)
                    font.family: actionStyle.iconFamily
                    color: look.dim
                }
                Txt {
                    objectName: "assistantChipLabel"
                    Layout.fillWidth: true
                    text: chipBox.chip.label || ""
                    elide: Text.ElideRight
                    color: theme.foreground
                }
                KeyHint {
                    objectName: "assistantChipRemove"
                    visible: chipBox.chip.removable === true
                    icon: "assistantRemove"
                    tip: chipBox.chip.remove || ""
                    label: actionStyle.icons ? "" : tip
                    onActivated: assistant.action("panelRemove")
                }
            }
        }

        // --- the quick actions
        Flow {
            objectName: "assistantActions"
            Layout.fillWidth: true
            spacing: root.px(actionStyle.icons ? 6 : 16)
            Repeater {
                model: root.panel.actions || []
                delegate: KeyHint {
                    required property var modelData
                    objectName: "assistantQuick_" + modelData.id
                    button: true
                    action: "assistant"
                    label: modelData.label
                    enabled_: modelData.enabled === true
                    onActivated: if (enabled_) assistant.action("panelQuick", { item: modelData.id })
                }
            }
        }

        // --- another message is selected than the conversation's
        ColumnLayout {
            objectName: "assistantBar"
            visible: !!root.panel.bar && root.panel.bar.shown === true
            Layout.fillWidth: true
            spacing: root.px(6)
            Txt {
                Layout.fillWidth: true
                text: root.panel.bar ? root.panel.bar.label || "" : ""
                color: look.dim
                wrapMode: Text.Wrap
            }
            RowLayout {
                spacing: root.px(actionStyle.icons ? 6 : 16)
                KeyHint {
                    objectName: "assistantBarNew"
                    button: true
                    icon: "assistantNew"
                    label: root.panel.bar ? root.panel.bar.newLabel || "" : ""
                    onActivated: assistant.action("panelNew")
                }
                KeyHint {
                    objectName: "assistantBarAdd"
                    button: true
                    icon: "assistantAdd"
                    label: root.panel.bar ? root.panel.bar.add || "" : ""
                    onActivated: assistant.action("panelAdd")
                }
            }
        }

        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        // --- the transcript, following its end while it is there
        ListView {
            id: transcript
            objectName: "assistantTranscript"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: root.px(12)
            boundsBehavior: Flickable.StopAtBounds
            model: assistant.transcript
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            // Scrolled up by the user: the end is no longer followed.
            property bool stick: true
            onMovementEnded: stick = atYEnd
            onContentHeightChanged: if (stick) Qt.callLater(positionViewAtEnd)
            onCountChanged: if (stick) Qt.callLater(positionViewAtEnd)
            delegate: AssistantItem {
                required property var model
                row: model
                width: ListView.view.width
                onPickRequested: function (purpose, title, items) { root.pickRequested(purpose, title, items) }
            }
            footer: Item {
                width: ListView.view.width
                height: root.panel.waiting === true ? root.px(30) : 0
                Txt {
                    objectName: "assistantSpinner"
                    visible: root.panel.waiting === true
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    text: "◐"
                    color: look.dim
                    RotationAnimator on rotation {
                        running: root.panel.waiting === true && root.visible
                        from: 0
                        to: 360
                        duration: 900
                        loops: Animation.Infinite
                    }
                }
            }
        }

        // --- the action that waits for the user's words
        RowLayout {
            objectName: "assistantPending"
            visible: root.waitsForWords
            Layout.fillWidth: true
            spacing: root.px(8)
            Txt {
                Layout.fillWidth: true
                text: root.panel.pending ? root.panel.pending.label || "" : ""
                color: theme.accent
                elide: Text.ElideRight
            }
            KeyHint {
                objectName: "assistantPendingCancel"
                icon: "assistantCancel"
                keys: root.editing ? "Esc" : ""
                label: root.panel.pending ? root.panel.pending.cancel || "" : ""
                onActivated: assistant.action("panelCancelPending")
            }
        }

        // --- the question field: plain text, Enter sends. The mouse's
        // look has Send (Stop while it runs) as an icon inside it; the
        // text look keeps the key below.
        RowLayout {
            Layout.fillWidth: true
            spacing: root.px(8)
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(field.lineHeightPx * 8, Math.max(field.lineHeightPx * 2, field.contentHeight)) + root.px(14)
                radius: theme.radius
                color: "transparent"
                border.width: 1
                border.color: field.activeFocus ? theme.accent : look.line

                Flickable {
                    id: flick
                    anchors.fill: parent
                    anchors.margins: root.px(7)
                    anchors.rightMargin: root.mouseLook ? sendIcon.width + root.px(10) : root.px(7)
                    contentHeight: field.contentHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    function follow(r) {
                        if (contentY > r.y)
                            contentY = r.y
                        else if (contentY + height < r.y + r.height)
                            contentY = r.y + r.height - height
                    }
                    TextEdit {
                        id: field
                        objectName: "assistantField"
                        readonly property real lineHeightPx: Math.ceil(metrics.height)
                        width: flick.width
                        height: Math.max(flick.height, contentHeight)
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        color: theme.foreground
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        font: sizer.font
                        selectByMouse: true
                        onCursorRectangleChanged: flick.follow(cursorRectangle)
                        Keys.onPressed: function (event) {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) {
                                event.accepted = true
                                root.send()
                            } else if (event.key === Qt.Key_Escape) {
                                event.accepted = true
                                if (root.waitsForWords)
                                    assistant.action("panelCancelPending")
                                else
                                    root.keyboardReleased()
                            }
                        }
                        FontMetrics {
                            id: metrics
                            font: field.font
                        }
                    }
                }
                // The placeholder ("Ask about your mail…", "What should the
                // reply say?").
                Txt {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: root.px(7)
                    anchors.rightMargin: flick.anchors.rightMargin
                    visible: field.text === ""
                    text: root.panel.placeholder || ""
                    color: look.dim
                    elide: Text.ElideRight
                }
                Txt {
                    id: sizer
                    visible: false
                    text: ""
                }
                MouseArea {
                    anchors.fill: parent
                    visible: !field.activeFocus
                    cursorShape: Qt.IBeamCursor
                    onClicked: field.forceActiveFocus()
                }
                // Where the mail goes (the field's tooltip in GTK).
                TipArea {
                    anchors.fill: parent
                    tip: root.panel.footer || ""
                }
                // The mouse's look: Send (Stop while it runs) as an icon
                // inside the field at its lower right, with no frame of its
                // own; the text look has the key below instead.
                Rectangle {
                    id: sendIcon
                    objectName: "assistantSendButton"
                    visible: root.mouseLook
                    readonly property bool enabled_: root.sendEnabled
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: root.px(4)
                    width: root.px(30)
                    height: root.px(30)
                    radius: theme.radius
                    color: sendTip.containsMouse && enabled_ ? look.raised : "transparent"
                    Txt {
                        anchors.centerIn: parent
                        text: actionStyle.glyph(root.running ? "assistantStop" : "assistantSend")
                        font.family: actionStyle.iconFamily
                        color: sendIcon.enabled_ ? theme.accent : look.dim
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: sendIcon.enabled_ ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: root.sendOrStop()
                    }
                    // Above the click's area: it takes no buttons, only the
                    // pointer (the tip and the wash).
                    TipArea {
                        id: sendTip
                        anchors.fill: parent
                        tip: root.running ? root.panel.stop || "" : root.panel.send || ""
                    }
                }
            }
        }

        // Send, or Stop while it runs: the text look's key.
        RowLayout {
            Layout.fillWidth: true
            visible: !root.mouseLook
            Item { Layout.fillWidth: true }
            KeyHint {
                objectName: "assistantSend"
                button: true
                primary: true
                action: root.running ? "assistantStop" : "assistantSend"
                keys: root.editing && !root.running ? "Enter" : ""
                label: root.running ? root.panel.stop || "" : root.panel.send || ""
                enabled_: root.sendEnabled
                onActivated: root.sendOrStop()
            }
        }
    }
}
