// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One item of the Assistant panel's transcript (a row of
// `assistant.transcript`, assistantbridge.h): a question, an answer, a tool
// step, a draft the assistant saved, an error with Try Again or Sign In… /
// Get Claude Code…, a note, a note proposed for the user's profile
// (Save, Edit…, Dismiss), the event an answer named (Show in Calendar), or
// the card of events the assistant proposed (GTK's
// assistant_panel_event_proposal.go: the calendar, each event with its
// lines and dates, Edit…, Add and Dismiss, then Show in Calendar).
//
// What the model or the mail wrote is plain text alone (Txt): an answer
// comes as blocks of runs that gobridge read with assistant.Markdown
// (headings, emphasis, code, lists, quotes, links), drawn with plain-text
// items and their styles, never as markup. A link's words show its
// destination in their tooltip; a click asks the bridge, which checks the
// answer has that link, and the window asks "Open This Link?" with the
// destination before anything opens.
Item {
    id: root

    // The model's row: {id, kind, label, text, streaming, done, retry,
    // retryLabel, offer, offerLabel, action, blocks, proposal, event}.
    property var row: ({})
    // A menu for the window's picker (the card's calendar).
    signal pickRequested(string purpose, string title, var items)
    readonly property string kind: root.row.kind || ""
    readonly property int itemId: root.row.id || 0
    // An error's other button: Sign In… or Get Claude Code….
    // Reconnect to ChatGPT is a sign-in too (its icon).
    readonly property bool offersSignIn: (root.row.offer || "") === "signIn" || (root.row.offer || "") === "reconnect"

    function px(n) { return Math.round(n * look.scale) }

    implicitHeight: column.implicitHeight

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: root.px(6)

        // --- the user's question (or the action it ran)
        Rectangle {
            objectName: "assistantQuestion"
            visible: root.kind === "user"
            Layout.alignment: Qt.AlignRight
            Layout.maximumWidth: column.width * 0.85
            Layout.preferredWidth: Math.min(column.width * 0.85, question.implicitWidth + root.px(20))
            implicitHeight: question.implicitHeight + root.px(14)
            radius: theme.radius
            color: look.raised
            ColumnLayout {
                id: question
                anchors.fill: parent
                anchors.margins: root.px(7)
                anchors.leftMargin: root.px(10)
                anchors.rightMargin: root.px(10)
                spacing: root.px(2)
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.kind === "user" ? root.row.label || "" : ""
                    font.bold: true
                    color: look.bright
                    wrapMode: Text.Wrap
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.kind === "user" ? root.row.text || "" : ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
            }
        }

        // --- an answer: its blocks
        Repeater {
            model: root.kind === "answer" ? root.row.blocks || [] : []
            delegate: RowLayout {
                id: block
                required property var modelData
                readonly property bool code: modelData.kind === "code"
                readonly property bool quote: modelData.kind === "quote"
                readonly property int headingSize: modelData.kind !== "heading" ? 0
                                                   : modelData.level <= 1 ? root.px(18) : modelData.level === 2 ? root.px(16) : root.px(14)
                Layout.fillWidth: true
                Layout.leftMargin: modelData.kind === "bullet" || modelData.kind === "numbered" ? root.px(14) * Math.max(0, modelData.level) : 0
                Layout.topMargin: modelData.kind === "heading" ? root.px(4) : 0
                spacing: root.px(6)
                // A list item's marker; a quote's bar.
                Txt {
                    visible: text !== ""
                    Layout.alignment: Qt.AlignTop
                    text: block.modelData.prefix || ""
                    color: look.dim
                }
                Rectangle {
                    visible: block.quote
                    Layout.preferredWidth: root.px(3)
                    Layout.fillHeight: true
                    color: look.line
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: body.implicitHeight + (block.code ? root.px(12) : 0)
                    radius: theme.radius
                    color: block.code ? look.raised : "transparent"
                    AssistantRuns {
                        id: body
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: block.code ? root.px(8) : 0
                        anchors.rightMargin: block.code ? root.px(8) : 0
                        runs: block.modelData.runs || []
                        itemId: root.itemId
                        mono: block.code
                        dim: block.quote
                        pixelSize: block.headingSize
                        bold: block.headingSize > 0
                    }
                }
            }
        }

        // --- a tool step: running, then done
        RowLayout {
            objectName: "assistantActivity"
            visible: root.kind === "activity"
            Layout.fillWidth: true
            spacing: root.px(8)
            Txt {
                visible: root.row.done !== true
                text: "◐"
                color: look.dim
                RotationAnimator on rotation {
                    running: root.kind === "activity" && root.row.done !== true && root.visible
                    from: 0
                    to: 360
                    duration: 900
                    loops: Animation.Infinite
                }
            }
            Txt {
                visible: root.row.done === true
                text: "✓"
                color: look.dim
            }
            Txt {
                Layout.fillWidth: true
                text: root.kind === "activity" ? root.row.label || "" : ""
                color: look.dim
                elide: Text.ElideRight
            }
        }

        // --- a draft the assistant saved
        RowLayout {
            objectName: "assistantDraft"
            visible: root.kind === "draft"
            Layout.fillWidth: true
            spacing: root.px(10)
            Txt {
                Layout.fillWidth: true
                text: root.kind === "draft" ? root.row.label || "" : ""
                color: theme.foreground
                wrapMode: Text.Wrap
            }
            KeyHint {
                button: true
                icon: "assistantOpenDraft"
                label: root.row.action || ""
                onActivated: assistant.action("panelDraft", { itemId: root.itemId })
            }
        }

        // --- an error, with what can be done about it
        ColumnLayout {
            objectName: "assistantError"
            visible: root.kind === "error"
            Layout.fillWidth: true
            spacing: root.px(6)
            Txt {
                Layout.fillWidth: true
                text: root.kind === "error" ? root.row.text || "" : ""
                color: look.danger
                wrapMode: Text.Wrap
            }
            RowLayout {
                spacing: root.px(actionStyle.icons ? 6 : 16)
                visible: root.row.retry === true || (root.row.offer || "") !== ""
                KeyHint {
                    objectName: "assistantErrorOffer"
                    visible: (root.row.offer || "") !== ""
                    button: true
                    action: root.offersSignIn ? "assistantSignIn" : "assistantInstall"
                    label: root.row.offerLabel || ""
                    onActivated: assistant.action("panelOffer", { itemId: root.itemId })
                }
                KeyHint {
                    objectName: "assistantErrorRetry"
                    visible: root.row.retry === true
                    button: true
                    icon: "assistantRetry"
                    label: root.row.retryLabel || ""
                    onActivated: assistant.action("panelRetry", { itemId: root.itemId })
                }
            }
        }

        // --- a note (Stopped, the usage)
        Txt {
            objectName: "assistantNote"
            visible: root.kind === "note"
            Layout.fillWidth: true
            text: root.kind === "note" ? root.row.text || "" : ""
            color: look.dim
            font.italic: true
            wrapMode: Text.Wrap
        }

        // --- a note proposed for the user's profile
        Rectangle {
            id: card
            objectName: "assistantProposal"
            readonly property var proposal: root.kind === "proposal" && root.row.proposal ? root.row.proposal : ({})
            property bool editing: false
            visible: root.kind === "proposal" && card.proposal.hidden !== true
            Layout.fillWidth: true
            implicitHeight: cardColumn.implicitHeight + root.px(20)
            radius: theme.radius
            color: "transparent"
            border.width: 1
            border.color: look.line

            function startEdit() {
                editor.text = card.proposal.text || ""
                card.editing = true
                Qt.callLater(editor.forceActiveFocus)
            }
            function save(edited) {
                assistant.action("panelProposal", { id: card.proposal.id, accept: true, edited: edited,
                                                    text: edited ? editor.text : "" })
                card.editing = false
            }
            onProposalChanged: if (card.proposal.buttons !== true) card.editing = false
            // Done with the field: the keyboard leaves it.
            onEditingChanged: if (!card.editing && editor.activeFocus) editor.focus = false

            ColumnLayout {
                id: cardColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: root.px(10)
                spacing: root.px(6)
                RowLayout {
                    Layout.fillWidth: true
                    Txt {
                        Layout.fillWidth: true
                        text: card.proposal.title || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                    }
                    Txt {
                        visible: card.proposal.busy === true
                        text: "◐"
                        color: look.dim
                    }
                }
                Txt {
                    visible: !card.editing
                    Layout.fillWidth: true
                    text: card.proposal.text || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
                // Edit…: the note in a field of one line's worth, plain
                // text; Enter saves it, Escape gives up.
                Rectangle {
                    visible: card.editing
                    Layout.fillWidth: true
                    implicitHeight: editor.contentHeight + root.px(14)
                    radius: theme.radius
                    color: "transparent"
                    border.width: 1
                    border.color: editor.activeFocus ? theme.accent : look.line
                    TextEdit {
                        id: editor
                        objectName: "assistantProposalEditor"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: root.px(7)
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        color: theme.foreground
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        font: editorFont.font
                        selectByMouse: true
                        // At most the store's limit of characters.
                        onTextChanged: {
                            const limit = card.proposal.limit || 0
                            if (limit > 0 && text.length > limit)
                                text = text.slice(0, limit)
                        }
                        Keys.onPressed: function (event) {
                            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                event.accepted = true
                                if (editor.text.trim() !== "")
                                    card.save(true)
                            } else if (event.key === Qt.Key_Escape) {
                                event.accepted = true
                                card.editing = false
                            }
                        }
                    }
                    Txt {
                        id: editorFont
                        visible: false
                        text: ""
                    }
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: card.proposal.detail || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    visible: card.proposal.buttons === true
                    spacing: root.px(actionStyle.icons ? 6 : 16)
                    KeyHint {
                        objectName: "assistantProposalSave"
                        button: true
                        primary: true
                        icon: "assistantSave"
                        keys: editor.activeFocus ? "Enter" : ""
                        label: card.proposal.save || ""
                        enabled_: card.proposal.busy !== true && (!card.editing || editor.text.trim() !== "")
                        onActivated: if (enabled_) card.save(card.editing)
                    }
                    KeyHint {
                        objectName: "assistantProposalEdit"
                        visible: !card.editing
                        button: true
                        icon: "assistantEdit"
                        label: card.proposal.edit || ""
                        enabled_: card.proposal.busy !== true
                        onActivated: if (enabled_) card.startEdit()
                    }
                    KeyHint {
                        objectName: "assistantProposalCancel"
                        visible: card.editing
                        button: true
                        icon: "assistantCancel"
                        keys: editor.activeFocus ? "Esc" : ""
                        label: card.proposal.cancel || ""
                        onActivated: card.editing = false
                    }
                    KeyHint {
                        objectName: "assistantProposalDismiss"
                        visible: !card.editing
                        button: true
                        icon: "assistantDismiss"
                        label: card.proposal.dismiss || ""
                        enabled_: card.proposal.busy !== true
                        onActivated: if (enabled_) assistant.action("panelProposal", { id: card.proposal.id, accept: false })
                    }
                }
            }
        }

        // --- the event an answer named: its day and Show in Calendar
        RowLayout {
            objectName: "assistantCalendarCard"
            visible: root.kind === "calendar"
            Layout.fillWidth: true
            spacing: root.px(10)
            Txt {
                visible: actionStyle.iconFamily !== ""
                text: actionStyle.glyph("assistantShowInCalendar")
                font.family: actionStyle.iconFamily
                color: look.dim
            }
            Txt {
                Layout.fillWidth: true
                text: root.kind === "calendar" ? root.row.label || "" : ""
                color: theme.foreground
                wrapMode: Text.Wrap
            }
            KeyHint {
                objectName: "assistantCalendarShow"
                button: true
                icon: "assistantShowInCalendar"
                label: root.kind === "calendar" ? root.row.action || "" : ""
                onActivated: assistant.action("panelCalendar", { itemId: root.itemId })
            }
        }

        // --- events the assistant proposed: the daemon's proposal
        Rectangle {
            id: events
            objectName: "assistantEventCard"
            readonly property var card: root.kind === "event" && root.row.event ? root.row.event : ({})
            readonly property bool ready: events.card.phase === "ready"
            // The events whose dates are unfolded, by index.
            property var unfolded: []
            visible: root.kind === "event"
            Layout.fillWidth: true
            implicitHeight: eventColumn.implicitHeight + root.px(20)
            radius: theme.radius
            color: "transparent"
            border.width: 1
            border.color: look.line

            function toggleDates(index) {
                const next = events.unfolded.slice()
                next[index] = !next[index]
                events.unfolded = next
            }
            function pickCalendar() {
                const items = []
                const cals = events.card.calendars || []
                for (let i = 0; i < cals.length; i++)
                    items.push({ id: cals[i].id, label: (cals[i].id === events.card.calendar ? "● " : "") + cals[i].title,
                                 detail: "", enabled: true, section: "", depth: 0 })
                root.pickRequested("assistantCalendar:" + events.card.id, events.card.calendarLabel || "", items)
            }

            ColumnLayout {
                id: eventColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: root.px(10)
                spacing: root.px(8)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Txt {
                        visible: actionStyle.iconFamily !== ""
                        text: actionStyle.glyph("assistantShowInCalendar")
                        font.family: actionStyle.iconFamily
                        color: look.dim
                    }
                    Txt {
                        objectName: "assistantEventTitle"
                        Layout.fillWidth: true
                        text: events.card.title || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                    }
                }
                Txt {
                    visible: events.ready && text !== ""
                    Layout.fillWidth: true
                    text: events.card.note || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                // The calendar the events go to: a menu while it may change.
                RowLayout {
                    visible: events.ready && (events.card.calendars || []).length > 0
                    Layout.fillWidth: true
                    spacing: root.px(6)
                    Txt {
                        text: events.card.calendarLabel || ""
                        color: theme.foreground
                        font.pixelSize: root.px(12)
                    }
                    KeyHint {
                        objectName: "assistantEventCalendar"
                        button: true
                        icon: "assistantEventCalendar"
                        label: events.card.calendarTitle || events.card.calendar || ""
                        enabled_: events.card.calendarEnabled === true
                        onActivated: if (enabled_) events.pickCalendar()
                    }
                    Item { Layout.fillWidth: true }
                }
                // The events.
                Repeater {
                    model: events.ready ? events.card.items || [] : []
                    delegate: ColumnLayout {
                        id: eventItem
                        required property var modelData
                        readonly property bool open: events.unfolded[modelData.index] === true
                        Layout.fillWidth: true
                        spacing: root.px(2)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: root.px(6)
                            Txt {
                                Layout.fillWidth: true
                                text: eventItem.modelData.title || ""
                                color: look.bright
                                font.bold: true
                                wrapMode: Text.Wrap
                            }
                            KeyHint {
                                objectName: "assistantEventEdit"
                                visible: eventItem.modelData.canEdit === true
                                Layout.alignment: Qt.AlignTop
                                button: true
                                icon: "assistantEdit"
                                label: events.card.edit || ""
                                onActivated: assistant.action("panelEventEdit", { id: events.card.id, index: eventItem.modelData.index })
                            }
                        }
                        Repeater {
                            model: [eventItem.modelData.when, eventItem.modelData.repeat, eventItem.modelData.except,
                                    eventItem.modelData.location, eventItem.modelData.alerts].filter(function (l) { return !!l })
                            delegate: Txt {
                                required property var modelData
                                Layout.fillWidth: true
                                text: modelData
                                color: theme.foreground
                                font.pixelSize: root.px(12)
                                wrapMode: Text.Wrap
                            }
                        }
                        // The dates of a repeating event, folded.
                        KeyHint {
                            objectName: "assistantEventDates"
                            visible: (eventItem.modelData.dates || "") !== ""
                            icon: eventItem.open ? "assistantDatesOpen" : "assistantDatesClosed"
                            label: eventItem.modelData.dates || ""
                            onActivated: events.toggleDates(eventItem.modelData.index)
                        }
                        Txt {
                            visible: eventItem.open && text !== ""
                            Layout.fillWidth: true
                            text: (eventItem.modelData.dateList || []).concat(eventItem.modelData.more ? [eventItem.modelData.more] : []).join("\n")
                            color: look.dim
                            font.pixelSize: root.px(12)
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: eventItem.modelData.state || ""
                            color: eventItem.modelData.failed === true ? look.danger : look.dim
                            font.pixelSize: root.px(12)
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: eventItem.modelData.warning || ""
                            color: theme.accent
                            font.pixelSize: root.px(12)
                            wrapMode: Text.Wrap
                        }
                    }
                }
                Txt {
                    objectName: "assistantEventStatus"
                    visible: events.ready && text !== ""
                    Layout.fillWidth: true
                    text: events.card.status || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                // Add, Dismiss (a spinner while events are added), then Show
                // in Calendar.
                Flow {
                    visible: events.ready && (events.card.showAdd === true || events.card.showDismiss === true
                                              || events.card.busy === true || (events.card.showInCalendar || "") !== "")
                    Layout.fillWidth: true
                    spacing: root.px(actionStyle.icons ? 6 : 16)
                    KeyHint {
                        objectName: "assistantEventAdd"
                        visible: events.card.showAdd === true
                        button: true
                        primary: true
                        icon: "assistantAddEvent"
                        label: events.card.add || ""
                        enabled_: events.card.canAdd === true
                        onActivated: if (enabled_) assistant.action("panelEventAdd", { id: events.card.id })
                    }
                    KeyHint {
                        objectName: "assistantEventDismiss"
                        visible: events.card.showDismiss === true
                        button: true
                        icon: "assistantDismiss"
                        label: events.card.dismiss || ""
                        enabled_: events.card.canDismiss === true
                        onActivated: if (enabled_) assistant.action("panelEventDismiss", { id: events.card.id })
                    }
                    Txt {
                        visible: events.card.busy === true
                        text: "◐"
                        color: look.dim
                        RotationAnimator on rotation {
                            running: events.card.busy === true && root.visible
                            from: 0
                            to: 360
                            duration: 900
                            loops: Animation.Infinite
                        }
                    }
                    KeyHint {
                        objectName: "assistantEventShow"
                        visible: (events.card.showInCalendar || "") !== ""
                        button: true
                        icon: "assistantShowInCalendar"
                        label: events.card.showInCalendar || ""
                        onActivated: assistant.action("panelEventShow", { id: events.card.id })
                    }
                }
            }
        }

        // --- tasks the assistant proposed: the daemon's proposal
        // (assistant_tasks.go; docs/plans/tasks.md U17). Nothing is in a
        // list before Add, or Save in the editor Edit… opens.
        Rectangle {
            id: taskCard
            objectName: "assistantTaskCard"
            readonly property var card: root.kind === "task" && root.row.task ? root.row.task : ({})
            readonly property bool ready: taskCard.card.phase === "ready"
            visible: root.kind === "task"
            Layout.fillWidth: true
            implicitHeight: taskColumn.implicitHeight + root.px(20)
            radius: theme.radius
            color: "transparent"
            border.width: 1
            border.color: look.line

            function pickList() {
                const items = []
                const lists = taskCard.card.lists || []
                for (let i = 0; i < lists.length; i++)
                    items.push({ id: lists[i].id, label: (lists[i].id === taskCard.card.list ? "● " : "") + lists[i].title,
                                 detail: "", enabled: true, section: "", depth: 0 })
                root.pickRequested("assistantTaskList:" + taskCard.card.id, taskCard.card.listLabel || "", items)
            }

            ColumnLayout {
                id: taskColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: root.px(10)
                spacing: root.px(8)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Txt {
                        visible: actionStyle.iconFamily !== ""
                        text: actionStyle.glyph("assistantAddTask")
                        font.family: actionStyle.iconFamily
                        color: look.dim
                    }
                    Txt {
                        objectName: "assistantTaskTitle"
                        Layout.fillWidth: true
                        text: taskCard.card.title || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                    }
                }
                Txt {
                    visible: taskCard.ready && text !== ""
                    Layout.fillWidth: true
                    text: taskCard.card.note || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                // The tasks.
                Repeater {
                    model: taskCard.ready ? taskCard.card.items || [] : []
                    delegate: ColumnLayout {
                        id: taskItem
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: root.px(2)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: root.px(6)
                            Txt {
                                objectName: "assistantTaskItem" + taskItem.modelData.index
                                Layout.fillWidth: true
                                text: taskItem.modelData.title || ""
                                color: look.bright
                                font.bold: true
                                wrapMode: Text.Wrap
                            }
                            KeyHint {
                                objectName: "assistantTaskEdit"
                                visible: taskItem.modelData.canEdit === true
                                Layout.alignment: Qt.AlignTop
                                button: true
                                icon: "assistantEdit"
                                label: taskCard.card.edit || ""
                                onActivated: assistant.action("panelTaskEdit", { id: taskCard.card.id, index: taskItem.modelData.index })
                            }
                        }
                        Repeater {
                            model: [taskItem.modelData.due, taskItem.modelData.quote, taskItem.modelData.importance]
                                .filter(function (l) { return !!l })
                            delegate: Txt {
                                required property var modelData
                                Layout.fillWidth: true
                                text: modelData
                                color: theme.foreground
                                font.pixelSize: root.px(12)
                                wrapMode: Text.Wrap
                            }
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: taskItem.modelData.state || ""
                            color: taskItem.modelData.failed === true ? look.danger : look.dim
                            font.pixelSize: root.px(12)
                            wrapMode: Text.Wrap
                        }
                    }
                }
                // The list the tasks go to: a menu while it may change.
                RowLayout {
                    visible: taskCard.ready && (taskCard.card.lists || []).length > 0
                    Layout.fillWidth: true
                    spacing: root.px(6)
                    Txt {
                        text: taskCard.card.listLabel || ""
                        color: theme.foreground
                        font.pixelSize: root.px(12)
                    }
                    KeyHint {
                        objectName: "assistantTaskList"
                        button: true
                        icon: "assistantTaskList"
                        label: taskCard.card.listTitle || taskCard.card.list || ""
                        enabled_: taskCard.card.listEnabled === true
                        onActivated: if (enabled_) taskCard.pickList()
                    }
                    Item { Layout.fillWidth: true }
                }
                Txt {
                    objectName: "assistantTaskStatus"
                    visible: taskCard.ready && text !== ""
                    Layout.fillWidth: true
                    text: taskCard.card.status || ""
                    color: look.dim
                    font.pixelSize: root.px(12)
                    wrapMode: Text.Wrap
                }
                // Add, Dismiss (a spinner while tasks are added), then Show
                // in Tasks.
                Flow {
                    visible: taskCard.ready && (taskCard.card.showAdd === true || taskCard.card.showDismiss === true
                                                || taskCard.card.busy === true || (taskCard.card.showInTasks || "") !== "")
                    Layout.fillWidth: true
                    spacing: root.px(actionStyle.icons ? 6 : 16)
                    KeyHint {
                        objectName: "assistantTaskAdd"
                        visible: taskCard.card.showAdd === true
                        button: true
                        primary: true
                        icon: "assistantAddTask"
                        label: taskCard.card.add || ""
                        enabled_: taskCard.card.canAdd === true
                        onActivated: if (enabled_) assistant.action("panelTaskAdd", { id: taskCard.card.id })
                    }
                    KeyHint {
                        objectName: "assistantTaskDismiss"
                        visible: taskCard.card.showDismiss === true
                        button: true
                        icon: "assistantDismiss"
                        label: taskCard.card.dismiss || ""
                        enabled_: taskCard.card.canDismiss === true
                        onActivated: if (enabled_) assistant.action("panelTaskDismiss", { id: taskCard.card.id })
                    }
                    Txt {
                        visible: taskCard.card.busy === true
                        text: "◐"
                        color: look.dim
                        RotationAnimator on rotation {
                            running: taskCard.card.busy === true && root.visible
                            from: 0
                            to: 360
                            duration: 900
                            loops: Animation.Infinite
                        }
                    }
                    KeyHint {
                        objectName: "assistantTaskShow"
                        visible: (taskCard.card.showInTasks || "") !== ""
                        button: true
                        icon: "assistantShowInTasks"
                        label: taskCard.card.showInTasks || ""
                        onActivated: assistant.action("panelTaskShow", { id: taskCard.card.id })
                    }
                }
            }
        }
    }
}
