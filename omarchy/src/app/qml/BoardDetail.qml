// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The detail of the selected case (board_detail.go, board_page.blp's
// board_detail_box): its state, badges and issue, the title and byline,
// the "Why is this here?" link and box, the deadline with its quote and
// Add to Calendar… (or In Calendar with Show in Calendar), the assistant's
// summary and tasks, the samples' suggested reply with Discard, the
// conversation as text cards (board_conversation.go: the older folded to
// three lines, an arrow where there is more, the signature's badge) or as
// a chat (board_conversation_chat.go, its toggle beside the title, c) and
// the case's promises. Beside the List, or in the sliding panel of the
// Columns and the Today page. Everything is `board.detail`
// (app/boardbridge.h). What changes the case is a row of actions under
// the byline (board_detail.go's action bar: Done or Move Back to Board,
// Remind…, Reply or Comment, Archive, Delete, More Actions; Show in Mail
// beside the conversation's title, Unstar beside the tags), as key hints
// in the text look and buttons in the icon look, each off where
// detail.actions says so; the state's capsule opens Move To. Reply opens
// the compose window, as the GTK client's does, except on a case whose
// suggested reply is a draft: that one is edited here (BoardReplyEditor,
// part 4), in place of Suggest Reply.
Item {
    id: root
    // The page's key names (BoardPage.keyNames).
    property var keyNames: ({})
    readonly property var dt: board.detail
    readonly property var why: dt.why || ({})
    readonly property var summary: dt.summary || ({})
    readonly property var talk: dt.conversation || ({})
    readonly property var promises: dt.commitments || ({})
    readonly property var texts: dt.texts || ({})
    readonly property var can: dt.actions || ({})
    readonly property var deadline: dt.deadline || ({})
    readonly property var suggested: dt.suggested || ({})
    // The suggested reply's slot (its inline editor, board_panes.go) and
    // Suggest Reply while it shows nothing (board_suggest.go).
    readonly property var reply: dt.reply || ({})
    readonly property var suggest: dt.suggest || ({})
    // What Suggest Reply's field holds; a new case starts it empty.
    property string instruction: ""
    onCaseIdChanged: instruction = ""
    // The keyboard is in the reply's pane or in Suggest Reply's field: no
    // single key of the board acts (Main.qml), and Escape gives it back
    // (editing: not while a menu or the completion of the pane is open,
    // whose Escape is the pane's).
    readonly property bool composing: replyEditor.composing
    readonly property bool editing: replyEditor.editing || instructionField.field.activeFocus
    // A click on the mark In Tasks of a to-do or of the deadline (m
    // carries task and taskDone): the Tasks view shows that task.
    function showCaseTask(m) {
        if ((m.task || "") !== "")
            board.action("showCaseTask", { task: m.task, done: m.taskDone === true })
    }
    function suggestNow() {
        if (!!root.suggest.enabled && !root.suggest.running)
            board.action("suggestReply", { id: root.caseId, instruction: root.instruction })
    }
    readonly property var chat: talk.chat || ({})
    readonly property bool chatOn: !!chat.on
    readonly property string caseId: dt.id || ""

    function px(n) { return Math.round(n * look.scale) }
    // A signature badge's colour by its severity (signature.StyleOf).
    function badgeColor(severity) {
        switch (severity) {
        case "good": return theme.colors.green || theme.accent
        case "warning": return theme.colors.yellow || theme.colors.orange || theme.accent
        case "bad": return look.danger
        }
        return look.dim
    }
    function stateColor(state) {
        switch (state) {
        case "hot": return look.danger
        case "you": return theme.accent
        case "them": return theme.colors.orange || theme.colors.yellow || theme.accent
        }
        return theme.foreground
    }

    // Nothing selected (the List's own empty detail).
    ColumnLayout {
        objectName: "boardNoSelection"
        visible: !root.dt.shown
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(48), root.px(420))
        spacing: root.px(8)
        Txt {
            Layout.fillWidth: true
            text: root.dt.noSelection ? root.dt.noSelection.title : ""
            color: look.bright
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        Txt {
            Layout.fillWidth: true
            text: root.dt.noSelection ? root.dt.noSelection.body : ""
            color: look.dim
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
    }

    Flickable {
        id: flick
        visible: !!root.dt.shown
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: box.implicitHeight + root.px(48)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: box
            x: Math.max(root.px(24), (flick.width - width) / 2)
            y: root.px(24)
            width: Math.min(flick.width - root.px(48), root.px(760))
            spacing: root.px(16)

            // The state, the badges, the title, the byline, Why.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: root.px(6)
                Flow {
                    Layout.fillWidth: true
                    spacing: root.px(6)
                    Pill {
                        objectName: "boardDetailState"
                        text: root.dt.stateTitle || ""
                        tint: root.stateColor(root.dt.state || "")
                        filled: true
                        Accessible.name: (root.dt.stateLabel || "") + " " + (root.dt.stateTitle || "")
                        // The capsule is the state's menu (Move To).
                        MouseArea {
                            objectName: "boardDetailStateMenu"
                            anchors.fill: parent
                            enabled: !!root.can.moveTo
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: board.action("stateMenu", { id: root.caseId })
                        }
                    }
                    Txt {
                        visible: !!root.dt.issue
                        text: root.dt.issue ? root.dt.issue.key : ""
                        color: theme.accent
                        font.pixelSize: root.px(11)
                    }
                    StatusPill {
                        visible: !!root.dt.issue && (root.dt.issue.status || "") !== ""
                        text: root.dt.issue ? root.dt.issue.status : ""
                        statusStyle: root.dt.issue ? root.dt.issue.style : ""
                    }
                    Repeater {
                        model: root.dt.badges || []
                        delegate: Pill {
                            required property var modelData
                            text: modelData
                            tint: theme.accent
                            filled: true
                        }
                    }
                    // On the board because of a star: off here (board_detail.go's
                    // link beside the tags).
                    KeyHint {
                        objectName: "boardUnstar"
                        visible: !!root.can.unstar
                        action: "boardUnstar"
                        label: root.texts.unstar || ""
                        onActivated: board.action("unflag", { id: root.caseId })
                    }
                }
                Txt {
                    objectName: "boardDetailTitle"
                    Layout.fillWidth: true
                    text: root.dt.title || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: root.px(18)
                    wrapMode: Text.Wrap
                    Accessible.name: root.dt.spokenTitle || text
                }
                Txt {
                    visible: text !== "" && text !== root.dt.title
                    Layout.fillWidth: true
                    text: root.dt.subject || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.dt.byline || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.dt.remind || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                // What changes the case (board_detail.go's action bar; in the
                // icon look as the macOS client's group: Done and Remind…
                // with their names, Archive, Delete and More Actions as
                // icons, the name and key in the tooltip).
                Flow {
                    objectName: "boardDetailActions"
                    Layout.fillWidth: true
                    Layout.topMargin: root.px(4)
                    spacing: root.px(actionStyle.icons ? 6 : 16)
                    KeyHint {
                        objectName: "boardDone"
                        button: true
                        action: "boardDone"
                        icon: root.dt.isDone ? "boardReopen" : ""
                        keys: root.keyNames.done || ""
                        label: root.dt.isDone ? (root.texts.notDone || "") : (root.texts.done || "")
                        onActivated: board.action("toggleDone", { id: root.caseId })
                    }
                    KeyHint {
                        objectName: "boardRemind"
                        button: true
                        action: "boardRemind"
                        keys: root.keyNames.remind || ""
                        label: root.texts.remind || ""
                        enabled_: !!root.can.remind
                        onActivated: if (enabled_) board.action("remindMenu", { id: root.caseId })
                    }
                    // Reply, or Comment on an issue tracker's account: the
                    // compose window (board_actions.go boardReply).
                    KeyHint {
                        objectName: "boardReply"
                        button: true
                        action: "boardReply"
                        icon: root.texts.replyIsComment ? "boardComment" : ""
                        label: root.texts.reply || ""
                        enabled_: !!root.can.reply
                        onActivated: if (enabled_) board.action("reply", { id: root.caseId })
                    }
                    KeyHint {
                        objectName: "boardArchive"
                        action: "boardArchive"
                        keys: root.keyNames.archive || ""
                        label: root.texts.archive || ""
                        enabled_: !!root.can.archive
                        onActivated: if (enabled_) board.action("archive", { id: root.caseId })
                    }
                    KeyHint {
                        objectName: "boardTrash"
                        destructive: true
                        action: "boardTrash"
                        keys: root.keyNames.trash || ""
                        label: root.texts["delete"] || ""
                        enabled_: !!root.can.trash
                        onActivated: if (enabled_) board.action("trash", { id: root.caseId })
                    }
                    KeyHint {
                        objectName: "boardMenu"
                        action: "boardMenu"
                        keys: root.keyNames.menu || ""
                        label: root.texts.more || ""
                        onActivated: board.action("menu", { id: root.caseId })
                    }
                }
                KeyHint {
                    objectName: "boardWhy"
                    visible: (root.why.text || "") !== ""
                    action: "boardWhy"
                    keys: root.keyNames.why || ""
                    label: root.why.link || ""
                    checkable: true
                    checked: !!root.why.revealed
                    onActivated: board.action("toggleWhy")
                }
                Rectangle {
                    objectName: "boardWhyBox"
                    visible: !!root.why.revealed && (root.why.text || "") !== ""
                    Layout.fillWidth: true
                    implicitHeight: whyLines.implicitHeight + root.px(16)
                    radius: theme.radius
                    color: Qt.alpha(theme.foreground, 0.05)
                    ColumnLayout {
                        id: whyLines
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: root.px(10)
                        anchors.rightMargin: root.px(10)
                        spacing: root.px(4)
                        Txt {
                            Layout.fillWidth: true
                            text: root.why.text || ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: root.why.source || ""
                            color: look.dim
                            font.pixelSize: root.px(11)
                            wrapMode: Text.Wrap
                        }
                        Repeater {
                            model: root.why.notes || []
                            delegate: Txt {
                                required property var modelData
                                Layout.fillWidth: true
                                text: modelData
                                color: look.dim
                                font.pixelSize: root.px(11)
                                wrapMode: Text.Wrap
                            }
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: root.why.stale || ""
                            color: look.dim
                            font.italic: true
                            font.pixelSize: root.px(11)
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }

            // The deadline with its quote.
            ColumnLayout {
                objectName: "boardDetailDue"
                visible: (root.dt.due || "") !== ""
                Layout.fillWidth: true
                spacing: root.px(4)
                // The deadline, and at its right Add to Calendar… while
                // the deadline offers it, else In Calendar with Show in
                // Calendar (board_deadline.go deadlineDetailRow).
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Pill {
                        text: root.dt.due || ""
                        tint: theme.accent
                        filled: true
                    }
                    Item { Layout.fillWidth: true }
                    KeyHint {
                        objectName: "boardAddToCalendar"
                        visible: !!root.deadline.offered
                        action: "boardAddToCalendar"
                        label: root.deadline.add || ""
                        onActivated: board.action("addToCalendar", { id: root.caseId })
                    }
                    // To Tasks… beside Add to Calendar…, else the mark of
                    // the task made of the deadline (board_tasks.go).
                    KeyHint {
                        objectName: "boardDueToTasks"
                        visible: !!root.deadline.toTasks
                        action: "boardAddToTasks"
                        label: root.deadline.addTask || ""
                        onActivated: board.action("addTaskFromDue", { id: root.caseId })
                    }
                    // The mark is a link in either look: a click shows
                    // the task in the Tasks view (showCaseTask).
                    Txt {
                        objectName: "boardDueInTasks"
                        visible: text !== ""
                        text: root.deadline.inTasks ? "✓ " + root.deadline.inTasks : ""
                        color: dueMarkArea.containsMouse ? look.bright : theme.colors.green || theme.accent
                        font.pixelSize: root.px(12)
                        font.underline: dueMarkArea.containsMouse
                        Accessible.role: Accessible.Button
                        Accessible.name: text
                        Accessible.onPressAction: root.showCaseTask(root.deadline)
                        MouseArea {
                            id: dueMarkArea
                            objectName: "boardDueInTasksArea"
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.showCaseTask(root.deadline)
                        }
                    }
                    RowLayout {
                        objectName: "boardInCalendar"
                        visible: !!root.deadline.inCalendar
                        spacing: root.px(8)
                        Txt {
                            text: "✓ " + (root.deadline.inCalendarText || "")
                            color: theme.colors.green || theme.accent
                            font.pixelSize: root.px(12)
                        }
                        KeyHint {
                            objectName: "boardShowDeadlineEvent"
                            action: "boardShowInCalendar"
                            label: root.deadline.show || ""
                            onActivated: board.action("showDeadlineEvent", { id: root.caseId })
                        }
                    }
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.dt.dueQuote || ""
                    color: look.dim
                    font.italic: true
                    wrapMode: Text.Wrap
                }
            }

            // The assistant's summary and tasks.
            Rectangle {
                objectName: "boardDetailSummary"
                visible: (root.summary.text || "") !== "" || (root.summary.tasks || []).length > 0
                Layout.fillWidth: true
                implicitHeight: summaryLines.implicitHeight + root.px(16)
                radius: theme.radius
                color: Qt.alpha(theme.foreground, 0.05)
                ColumnLayout {
                    id: summaryLines
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: root.px(10)
                    anchors.rightMargin: root.px(10)
                    spacing: root.px(6)
                    Heading {
                        visible: text !== ""
                        text: root.summary.heading || ""
                    }
                    Txt {
                        visible: text !== ""
                        Layout.fillWidth: true
                        text: root.summary.text || ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                    }
                    Heading {
                        visible: text !== ""
                        text: root.summary.tasksHeading || ""
                    }
                    // Each to-do with Add to Tasks…, or the mark of the
                    // task made of it (board_tasks.go).
                    Repeater {
                        model: root.summary.items || []
                        delegate: RowLayout {
                            id: todo
                            required property var modelData
                            required property int index
                            objectName: "boardTodo" + index
                            Layout.fillWidth: true
                            spacing: root.px(8)
                            Txt {
                                Layout.fillWidth: true
                                text: todo.modelData.text || ""
                                color: theme.foreground
                                wrapMode: Text.Wrap
                            }
                            KeyHint {
                                objectName: "boardTodoAdd" + todo.index
                                visible: todo.modelData.offered === true
                                Layout.alignment: Qt.AlignTop
                                action: "boardAddToTasks"
                                label: root.summary.addTask || ""
                                onActivated: board.action("addTaskFromItem", { id: root.caseId, index: todo.modelData.item })
                            }
                            Txt {
                                objectName: "boardTodoInTasks" + todo.index
                                visible: text !== ""
                                Layout.alignment: Qt.AlignTop
                                text: todo.modelData.inTasks ? "✓ " + todo.modelData.inTasks : ""
                                color: todoMarkArea.containsMouse ? look.bright : theme.colors.green || theme.accent
                                font.pixelSize: root.px(12)
                                font.underline: todoMarkArea.containsMouse
                                Accessible.role: Accessible.Button
                                Accessible.name: text
                                Accessible.onPressAction: root.showCaseTask(todo.modelData)
                                MouseArea {
                                    id: todoMarkArea
                                    objectName: "boardTodoInTasksArea" + todo.index
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.showCaseTask(todo.modelData)
                                }
                            }
                        }
                    }
                }
            }

            // The samples' suggested reply (board_suggest_reply.go's static
            // block): its text, the note, Discard.
            Rectangle {
                objectName: "boardSuggested"
                visible: !!root.suggested.shown
                Layout.fillWidth: true
                implicitHeight: suggestedLines.implicitHeight + root.px(24)
                radius: theme.radius
                color: "transparent"
                border.width: 1
                border.color: look.line
                ColumnLayout {
                    id: suggestedLines
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: root.px(12)
                    anchors.rightMargin: root.px(12)
                    spacing: root.px(6)
                    Heading {
                        text: root.suggested.heading || ""
                    }
                    Txt {
                        objectName: "boardSuggestedText"
                        Layout.fillWidth: true
                        text: root.suggested.text || ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                    }
                    Txt {
                        Layout.fillWidth: true
                        text: root.suggested.note || ""
                        color: look.dim
                        font.pixelSize: root.px(12)
                        wrapMode: Text.Wrap
                    }
                    KeyHint {
                        objectName: "boardDiscardDraft"
                        button: true
                        action: "boardDiscard"
                        label: root.suggested.discard || ""
                        enabled_: !!root.can.discardDraft
                        onActivated: if (enabled_) board.action("discardDraft", { id: root.caseId })
                    }
                }
            }

            // The suggested reply's draft (board_reply_editor.go
            // renderDetailReplySlot): loading, could not be opened (Try
            // Again), or its inline editor with the note, and a warning
            // while what was typed is not saved.
            Rectangle {
                objectName: "boardReplySlot"
                visible: (root.reply.kind || "none") !== "none"
                Layout.fillWidth: true
                implicitHeight: replyLines.implicitHeight + root.px(24)
                radius: theme.radius
                color: "transparent"
                border.width: 1
                border.color: look.line
                ColumnLayout {
                    id: replyLines
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: root.px(12)
                    anchors.rightMargin: root.px(12)
                    spacing: root.px(6)
                    Heading {
                        text: root.reply.heading || ""
                    }
                    Txt {
                        objectName: "boardReplyLoading"
                        visible: root.reply.kind === "loading"
                        Layout.fillWidth: true
                        text: root.reply.loading || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                    }
                    Txt {
                        objectName: "boardReplyFailed"
                        visible: root.reply.kind === "failed"
                        Layout.fillWidth: true
                        text: root.reply.failed || ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                    }
                    KeyHint {
                        objectName: "boardReplyRetry"
                        visible: root.reply.kind === "failed" && !!root.reply.retry
                        button: true
                        action: "boardRetry"
                        label: root.reply.tryAgain || ""
                        onActivated: board.action("retryReply")
                    }
                    Txt {
                        visible: root.reply.kind === "pane"
                        Layout.fillWidth: true
                        text: root.reply.note || ""
                        color: look.dim
                        font.pixelSize: root.px(12)
                        wrapMode: Text.Wrap
                    }
                    Txt {
                        objectName: "boardReplyNotSaved"
                        visible: root.reply.kind === "pane" && !!root.reply.unsaved
                        Layout.fillWidth: true
                        text: root.reply.notSaved || ""
                        color: look.danger
                        wrapMode: Text.Wrap
                    }
                    BoardReplyEditor {
                        id: replyEditor
                        objectName: "boardReplyEditor"
                        visible: root.reply.kind === "pane"
                        Layout.fillWidth: true
                        paneId: root.reply.kind === "pane" ? (root.reply.pane || 0) : 0
                        visibleHeight: root.height
                    }
                }
            }

            // Suggest Reply (board_suggest_reply.go renderSuggestReply):
            // what to say, Suggest Reply (Enter in the field), its progress
            // and Stop while it runs, the note under it.
            ColumnLayout {
                objectName: "boardSuggest"
                visible: !!root.suggest.shown
                Layout.fillWidth: true
                spacing: root.px(6)
                RowLayout {
                    visible: !root.suggest.running
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    FormField {
                        id: instructionField
                        objectName: "boardSuggestField"
                        Layout.fillWidth: true
                        text: root.instruction
                        placeholder: root.suggest.placeholder || ""
                        editable: !!root.suggest.enabled
                        onEdited: function (text) { root.instruction = text }
                        Connections {
                            target: instructionField.field
                            function onAccepted() { root.suggestNow() }
                        }
                    }
                    KeyHint {
                        objectName: "boardSuggestButton"
                        Layout.alignment: Qt.AlignBottom
                        button: true
                        action: "boardSuggest"
                        keys: instructionField.field.activeFocus ? "Enter" : ""
                        label: root.suggest.title || ""
                        enabled_: !!root.suggest.enabled
                        onActivated: root.suggestNow()
                    }
                }
                RowLayout {
                    visible: !!root.suggest.running
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Txt {
                        objectName: "boardSuggestProgress"
                        Layout.fillWidth: true
                        text: root.suggest.progress || ""
                        color: look.dim
                        elide: Text.ElideRight
                    }
                    KeyHint {
                        objectName: "boardSuggestStop"
                        button: true
                        action: "boardStop"
                        label: root.suggest.stop || ""
                        onActivated: board.action("stopSuggestReply")
                    }
                }
                Txt {
                    objectName: "boardSuggestNote"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.suggest.note || ""
                    color: root.suggest.noteIsFailure ? look.danger : look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
            }

            // The conversation: plain-text cards, oldest first, or the chat.
            ColumnLayout {
                objectName: "boardConversation"
                Layout.fillWidth: true
                spacing: root.px(10)
                RowLayout {
                    Layout.fillWidth: true
                    visible: conversationTitle.text !== ""
                    Heading {
                        id: conversationTitle
                        text: root.talk.title || ""
                        Layout.fillWidth: true
                    }
                    // Show as Chat / Show as Thread: Mail's setting, so a
                    // switch here switches Mail too (board_conversation_chat.go).
                    KeyHint {
                        objectName: "boardChatToggle"
                        action: "chatLayout"
                        icon: root.chatOn ? "threadLayout" : ""
                        keys: root.keyNames.chat || ""
                        label: root.chat.label || ""
                        tip: root.chat.toolTip || label
                        onActivated: board.action("toggleChat")
                    }
                    // Show in Mail beside the conversation's title (the macOS
                    // client's conversation block).
                    KeyHint {
                        objectName: "boardShowInMail"
                        action: "boardShowInMail"
                        label: root.texts.showInMail || ""
                        enabled_: !!root.can.showInMail
                        onActivated: if (enabled_) board.action("showInMail", { id: root.caseId })
                    }
                }
                Txt {
                    objectName: "boardConversationNote"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.talk.note || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                }
                KeyHint {
                    objectName: "boardRetry"
                    visible: !!root.talk.retry
                    button: true
                    action: "boardRetry"
                    label: root.texts.tryAgain || ""
                    onActivated: board.action("retryMessages")
                }
                Repeater {
                    model: root.chatOn ? [] : (root.talk.cards || [])
                    delegate: Rectangle {
                        id: card
                        required property var modelData
                        required property int index
                        objectName: "boardCard" + index
                        Layout.fillWidth: true
                        implicitHeight: cardLines.implicitHeight + root.px(16)
                        radius: theme.radius
                        color: modelData.mine ? Qt.alpha(theme.accent, 0.1) : Qt.alpha(theme.foreground, 0.045)
                        readonly property bool isLong: cardText.truncated || cardText.lineCount > 3
                        ColumnLayout {
                            id: cardLines
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: root.px(10)
                            anchors.rightMargin: root.px(10)
                            spacing: root.px(4)
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: root.px(6)
                                Txt {
                                    Layout.fillWidth: true
                                    text: card.modelData.from || ""
                                    color: look.bright
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Txt {
                                    text: card.modelData.when || ""
                                    color: look.dim
                                    font.pixelSize: root.px(11)
                                }
                                Txt {
                                    objectName: "boardCardFold" + card.index
                                    visible: !!card.modelData.foldable && card.isLong
                                    text: card.modelData.folded ? "" : ""
                                    color: look.dim
                                    font.pixelSize: root.px(10)
                                    Accessible.role: Accessible.Button
                                    Accessible.name: card.modelData.folded ? (root.texts.expand || "") : (root.texts.collapse || "")
                                    MouseArea {
                                        anchors.fill: parent
                                        anchors.margins: -root.px(8)
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: board.action("fold", { index: card.index, folded: !card.modelData.folded })
                                    }
                                }
                            }
                            // The signature's verdict, folded too
                            // (board_conversation_signature.go).
                            Rectangle {
                                id: badge
                                objectName: "boardCardSignature" + card.index
                                readonly property var verdict: card.modelData.signature || ({})
                                visible: !!verdict.shown
                                Layout.maximumWidth: cardLines.width
                                implicitWidth: badgeLine.implicitWidth + root.px(14)
                                implicitHeight: badgeLine.implicitHeight + root.px(4)
                                radius: height / 2
                                color: Qt.alpha(root.badgeColor(verdict.severity || ""), 0.12)
                                Txt {
                                    id: badgeLine
                                    anchors.centerIn: parent
                                    width: Math.min(implicitWidth, badge.width - root.px(14))
                                    text: badge.verdict.text || ""
                                    color: root.badgeColor(badge.verdict.severity || "")
                                    font.pixelSize: root.px(11)
                                    elide: Text.ElideRight
                                }
                                TipArea {
                                    anchors.fill: parent
                                    tip: badge.verdict.toolTip || ""
                                }
                                // Its click: Signature Details
                                // (board_conversation_signature.go).
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: signatures.open(badge.verdict)
                                }
                            }
                            Txt {
                                id: cardText
                                objectName: "boardCardText" + card.index
                                Layout.fillWidth: true
                                text: card.modelData.text || ""
                                color: theme.foreground
                                wrapMode: Text.Wrap
                                maximumLineCount: card.modelData.folded ? 3 : 100000
                                elide: card.modelData.folded ? Text.ElideRight : Text.ElideNone
                            }
                        }
                    }
                }
                // The chat: the user's own on the right, every other on
                // the left, the text board.get carries; a shortened bubble
                // opens on a click (Mail's chat rows, ChatBubble.qml's look).
                Repeater {
                    model: root.chatOn ? (root.chat.bubbles || []) : []
                    delegate: ColumnLayout {
                        id: bubbleRow
                        required property var modelData
                        required property int index
                        objectName: "boardBubble" + index
                        readonly property bool mine: !!modelData.right
                        readonly property real maxWidth: Math.min(box.width, root.px(560))
                        Layout.fillWidth: true
                        spacing: root.px(3)
                        RowLayout {
                            Layout.alignment: bubbleRow.mine ? Qt.AlignRight : Qt.AlignLeft
                            Layout.maximumWidth: bubbleRow.maxWidth
                            spacing: root.px(8)
                            Txt {
                                visible: !bubbleRow.mine && text !== ""
                                text: bubbleRow.modelData.sender || ""
                                color: theme.foreground
                                font.pixelSize: root.px(11)
                                font.bold: true
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Txt {
                                text: bubbleRow.modelData.when || ""
                                color: look.dim
                                font.pixelSize: root.px(11)
                                TipArea {
                                    anchors.fill: parent
                                    tip: bubbleRow.modelData.date || ""
                                }
                            }
                        }
                        Rectangle {
                            id: bubble
                            Layout.alignment: bubbleRow.mine ? Qt.AlignRight : Qt.AlignLeft
                            Layout.preferredWidth: Math.min(bubbleRow.maxWidth,
                                                            Math.max(bubbleText.implicitWidth, more.visible ? more.implicitWidth : 0) + root.px(24))
                            Layout.preferredHeight: bubbleLines.implicitHeight + root.px(16)
                            radius: Math.max(theme.radius, root.px(10))
                            color: bubbleRow.mine ? Qt.alpha(theme.accent, 0.16) : look.raised
                            border.width: bubbleRow.mine ? 0 : 1
                            border.color: look.line
                            ColumnLayout {
                                id: bubbleLines
                                x: root.px(12)
                                y: root.px(8)
                                width: bubble.width - root.px(24)
                                spacing: root.px(4)
                                Txt {
                                    id: bubbleText
                                    objectName: "boardBubbleText" + bubbleRow.index
                                    Layout.fillWidth: true
                                    text: bubbleRow.modelData.text || ""
                                    color: theme.foreground
                                    wrapMode: Text.Wrap
                                    maximumLineCount: bubbleRow.modelData.shortened ? 3 : 100000
                                    elide: bubbleRow.modelData.shortened ? Text.ElideRight : Text.ElideNone
                                }
                                Txt {
                                    id: more
                                    visible: !!bubbleRow.modelData.shortened && bubbleText.truncated
                                    text: root.chat.showMore || ""
                                    color: theme.accent
                                    font.pixelSize: root.px(12)
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !!bubbleRow.modelData.shortened
                                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: board.action("expandBubble", { index: bubbleRow.modelData.index })
                            }
                        }
                    }
                }
            }

            // "From the Assistant": the case's open promises.
            ColumnLayout {
                objectName: "boardDetailPromises"
                visible: (root.promises.items || []).length > 0
                Layout.fillWidth: true
                spacing: root.px(4)
                Heading {
                    text: root.promises.heading || ""
                }
                Repeater {
                    model: root.promises.items || []
                    delegate: BoardPromise {
                        required property var modelData
                        Layout.fillWidth: true
                        item: modelData
                    }
                }
            }
        }
    }
}
