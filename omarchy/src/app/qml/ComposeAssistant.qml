// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The assistant's row of a compose window (GTK compose/write.go, the
// card's assistant_row) and its rewrite (compose/rewrite.go, the popover
// of the Assistant button, here unfolded above the row: a window has no
// popovers). Everything it shows is the Go code's (`host.assistant`,
// app/composemanager.h): the field's placeholder, the preview of what the
// assistant writes, Replace, Try Again and Discard with the finished
// text, the line that says what went wrong or what is missing; the
// rewrite's presets, its own field, its answer and Replace or Insert
// Below. What the model wrote is drawn as Txt, plain text, never markup.
// The row shows only while the one-shot requests of In App can run, never
// for a comment.
ColumnLayout {
    id: root
    // The window's object (ComposeHost).
    required property var host
    readonly property var st: host.assistant
    readonly property var rw: st.rewrite || ({})
    readonly property bool rewriteOpen: rw.open === true
    readonly property bool running: st.running === true
    // The field that asked for the keyboard before it showed.
    property string wantFocus: ""

    visible: st.shown === true
    spacing: 0

    function px(n) { return Math.round(n * look.scale) }

    function focusField(field) {
        const target = field === "custom" ? custom : instruction
        root.wantFocus = target.visible ? "" : field
        if (target.visible)
            target.forceActiveFocus()
    }
    // The arrow or Enter in the field (write.go start).
    function go() {
        if (!root.running)
            root.host.assistantWrite(instruction.text)
    }

    Connections {
        target: root.host
        function onAssistantInstruction(text) { instruction.text = text }
        function onAssistantFocus(field) { root.focusField(field) }
    }
    // The rewrite opens empty (rewrite.go present); a field that asked for
    // the keyboard while it was on its way gets it now.
    onRewriteOpenChanged: {
        if (rewriteOpen)
            custom.text = ""
        if (root.wantFocus !== "")
            Qt.callLater(root.focusField, root.wantFocus)
    }

    // --- the rewrite ----------------------------------------------------------
    Rectangle {
        objectName: "rewritePanel"
        visible: root.rewriteOpen
        Layout.fillWidth: true
        Layout.topMargin: root.px(8)
        Layout.preferredHeight: rewriteColumn.implicitHeight + root.px(20)
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        ColumnLayout {
            id: rewriteColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: root.px(10)
            spacing: root.px(8)
            RowLayout {
                Layout.fillWidth: true
                spacing: root.px(12)
                Txt {
                    objectName: "rewriteTitle"
                    text: root.rw.title || ""
                    color: look.bright
                    font.bold: true
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                KeyHint {
                    objectName: "rewriteDiscard"
                    action: "assistantDiscard"
                    keys: "Esc"
                    label: root.rw.discard || ""
                    onActivated: root.host.rewriteClose()
                }
            }
            Flow {
                objectName: "rewritePresets"
                Layout.fillWidth: true
                spacing: root.px(16)
                Repeater {
                    model: root.rw.presets || []
                    delegate: KeyHint {
                        required property var modelData
                        required property int index
                        objectName: "rewritePreset" + index
                        button: true
                        action: "rewritePresets"
                        keys: root.host.presetKey(index)
                        label: modelData.label
                        enabled_: modelData.enabled
                        onActivated: if (modelData.enabled) root.host.rewritePreset(modelData.id)
                    }
                }
            }
            // The user's own instruction: Enter sends it, or with none puts
            // a finished answer in place.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: root.px(30)
                radius: theme.radius
                color: "transparent"
                border.width: 1
                border.color: custom.activeFocus ? theme.accent : look.line
                opacity: root.rw.enabled === true ? 1 : 0.6
                TextInput {
                    id: custom
                    objectName: "rewriteCustom"
                    anchors.fill: parent
                    anchors.leftMargin: root.px(8)
                    anchors.rightMargin: root.px(8)
                    verticalAlignment: TextInput.AlignVCenter
                    clip: true
                    selectByMouse: true
                    readOnly: root.rw.enabled !== true
                    color: look.bright
                    selectionColor: look.selection
                    selectedTextColor: look.bright
                    font.family: "monospace"
                    font.pixelSize: root.px(13)
                    Keys.onReturnPressed: root.host.rewriteActivate(text)
                    Keys.onEnterPressed: root.host.rewriteActivate(text)
                }
                Txt {
                    anchors.fill: custom
                    visible: custom.text === ""
                    verticalAlignment: Text.AlignVCenter
                    text: root.rw.custom || ""
                    color: look.dim
                    elide: Text.ElideRight
                }
            }
            Txt {
                objectName: "rewriteStatus"
                visible: root.rw.running === true && (root.rw.result || "") === ""
                text: root.rw.rewriting || ""
                color: look.dim
            }
            Flickable {
                id: rewriteScroll
                visible: (root.rw.result || "") !== ""
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(rewriteResult.implicitHeight, root.px(180))
                contentHeight: rewriteResult.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                Txt {
                    id: rewriteResult
                    objectName: "rewriteResult"
                    width: rewriteScroll.width
                    text: root.rw.result || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            }
            Txt {
                objectName: "rewriteError"
                visible: text !== ""
                text: root.rw.error || ""
                color: look.danger
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Flow {
                Layout.fillWidth: true
                spacing: root.px(16)
                layoutDirection: Qt.RightToLeft
                KeyHint {
                    objectName: "rewriteReplace"
                    button: true
                    primary: true
                    action: "composeReplace"
                    keys: root.host.keyOf("composeReplace")
                    label: root.rw.replace || ""
                    enabled_: root.rw.canApply === true
                    onActivated: if (root.rw.canApply === true) root.host.rewriteApply(false)
                }
                KeyHint {
                    objectName: "rewriteInsertBelow"
                    button: true
                    action: "composeInsertBelow"
                    keys: root.host.keyOf("composeInsertBelow")
                    label: root.rw.insertBelow || ""
                    enabled_: root.rw.canApply === true
                    onActivated: if (root.rw.canApply === true) root.host.rewriteApply(true)
                }
            }
        }
    }

    // --- the preview of what the assistant writes --------------------------------
    // Open from the start of a request: a line until the first text, then
    // the text as it comes, its end in view.
    Rectangle {
        objectName: "assistantPreview"
        visible: root.st.previewShown === true
        Layout.fillWidth: true
        Layout.topMargin: root.px(8)
        Layout.preferredHeight: Math.min(preview.implicitHeight, root.px(200)) + root.px(16)
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        Flickable {
            id: previewScroll
            anchors.fill: parent
            anchors.margins: root.px(8)
            contentHeight: preview.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            onContentHeightChanged: if (root.running && contentHeight > height) contentY = contentHeight - height
            Txt {
                id: preview
                objectName: "assistantPreviewText"
                width: previewScroll.width
                text: (root.st.preview || "") !== "" ? root.st.preview : (root.st.wait || "")
                color: (root.st.preview || "") !== "" ? theme.foreground : look.dim
                wrapMode: Text.Wrap
            }
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        }
    }
    // Replace, Try Again and Discard come with the finished text.
    Flow {
        objectName: "assistantResultButtons"
        visible: root.st.buttons === true
        Layout.fillWidth: true
        Layout.topMargin: root.px(8)
        spacing: root.px(16)
        layoutDirection: Qt.RightToLeft
        KeyHint {
            objectName: "assistantReplace"
            button: true
            primary: true
            action: "composeReplace"
            keys: root.host.keyOf("composeReplace")
            label: root.st.replace || ""
            onActivated: root.host.assistantReplace()
        }
        KeyHint {
            objectName: "assistantRetry"
            button: true
            action: "composeRetry"
            keys: root.host.keyOf("composeRetry")
            label: root.st.retry || ""
            onActivated: root.host.assistantRetry()
        }
        KeyHint {
            objectName: "assistantDiscard"
            button: true
            action: "assistantDiscard"
            keys: "Esc"
            label: root.st.discard || ""
            onActivated: root.host.assistantStop()
        }
    }

    // --- the row: the Assistant button, the field, the provider, the arrow ----------
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: root.px(8)
        Layout.bottomMargin: root.px(8)
        spacing: root.px(12)
        // The ready-made rewrites of what is written; with nothing written
        // it leads to the field.
        KeyHint {
            objectName: "assistantButton"
            action: "composeAssistant"
            icon: "assistant"
            keys: root.host.keyOf("composeAssistant")
            label: root.st.assistant || ""
            Layout.alignment: Qt.AlignVCenter
            onActivated: root.host.assistantQuick()
        }
        Item {
            Layout.fillWidth: true
            implicitHeight: root.px(26)
            TextInput {
                id: instruction
                objectName: "assistantInstruction"
                anchors.fill: parent
                verticalAlignment: TextInput.AlignVCenter
                clip: true
                selectByMouse: true
                // The field takes no typing while the assistant writes.
                readOnly: root.running
                color: look.bright
                selectionColor: look.selection
                selectedTextColor: look.bright
                font.family: "monospace"
                font.pixelSize: root.px(13)
                Keys.onReturnPressed: root.go()
                Keys.onEnterPressed: root.go()
            }
            Txt {
                objectName: "assistantPlaceholder"
                anchors.fill: parent
                visible: instruction.text === ""
                verticalAlignment: Text.AlignVCenter
                text: root.st.placeholder || ""
                color: look.dim
                elide: Text.ElideRight
            }
            Rule {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: instruction.activeFocus ? theme.accent : look.line
            }
            // The instruction under way, while the field says that the
            // assistant writes.
            TipArea {
                anchors.fill: parent
                tip: root.st.tip || ""
            }
        }
        Txt {
            objectName: "assistantBrand"
            text: root.st.brand || ""
            color: look.dim
            font.pixelSize: root.px(11)
            Layout.alignment: Qt.AlignVCenter
            TipArea {
                anchors.fill: parent
                tip: root.st.title || ""
            }
        }
        KeyHint {
            objectName: "assistantGo"
            action: root.running ? "assistantStop" : "assistantWrite"
            keys: root.running ? "Esc" : "Enter"
            label: root.st.go || ""
            Layout.alignment: Qt.AlignVCenter
            onActivated: root.running ? root.host.assistantStop() : root.go()
        }
    }
    // What went wrong, or the instruction missing.
    Txt {
        objectName: "assistantNote"
        visible: text !== ""
        text: root.st.note || ""
        color: look.danger
        wrapMode: Text.Wrap
        Layout.fillWidth: true
        Layout.bottomMargin: root.px(8)
    }
}
