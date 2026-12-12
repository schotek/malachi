// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The conversation in the reading pane (conversation_view.blp,
// conversation_host.go, conversation_view.go, conversation_chat.go): over
// it a strip with Fold All / Unfold All and the switch between the two
// layouts, under it the timeline of cards (ConversationCard) or the chat of
// bubbles (ChatBubble). Both layouts stay made, so the folds and the
// revealed quotes outlive a visit to the chat. What they show is the core's
// (the ConversationPane, `conversation`): every string is plain text, and a
// card's HTML is only ever in a locked view of the layout's pool.
Item {
    id: root

    // The status pill of the issue card: the Change Status menu.
    signal statusRequested()

    function px(n) { return Math.round(n * look.scale) }

    // Space and Shift+Space: a page of the conversation down and up.
    function scrollPage(direction) {
        const f = conversation.chat ? chatFlick : timeFlick
        if (f === chatFlick)
            conversation.chatScrolled()
        else
            root.pinned = false
        f.contentY = conversation.pageTop(f.contentY, direction < 0, f.height, f.contentHeight)
        f.returnToBounds()
    }

    // --- the reading position (conversation_view.go anchor and restore,
    // conversation_chat.go settle and measure)
    //
    // The timeline keeps its top in view until the user scrolls (pinned);
    // then the row under the viewport's top keeps its place on screen
    // while bodies arrive and heights change above it (timeLast: the row's
    // key and how far below its top the viewport's top is). The chat keeps
    // its end in view while it was there (the core's ChatScroll), else the
    // row read keeps its place (chatLast).
    property bool pinned: true
    property var timeLast: null
    property var chatLast: null
    // A position set here, not by the user.
    property bool settingValue: false

    function setTop(f, y) {
        if (Math.abs(f.contentY - y) < 0.5)
            return
        root.settingValue = true
        f.contentY = y
        root.settingValue = false
    }
    // The rows a position is kept by, in the column's order: [{key, top,
    // bottom}] in the flickable's content.
    function anchorRows(f) {
        const out = []
        if (f === timeFlick) {
            if (issueCard.visible)
                out.push({ "key": "issue", "top": timeColumn.y + issueCard.y,
                           "bottom": timeColumn.y + issueCard.y + issueCard.height })
            for (let i = 0; i < cards.count; ++i) {
                const it = cards.itemAt(i)
                if (it && it.visible && it.height > 0)
                    out.push({ "key": it.key, "top": timeColumn.y + it.y, "bottom": timeColumn.y + it.y + it.height })
            }
        } else {
            for (let i = 0; i < bubbles.count; ++i) {
                const it = bubbles.itemAt(i)
                if (it && it.visible && it.height > 0)
                    out.push({ "key": it.key, "top": chatColumn.y + it.y, "bottom": chatColumn.y + it.y + it.height })
            }
        }
        return out
    }
    // The first row reaching below the viewport's top (currentAnchor).
    function currentAnchor(f) {
        const rows = anchorRows(f)
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].bottom > f.contentY + 0.5)
                return { "key": rows[i].key, "offset": f.contentY - rows[i].top }
        }
        return null
    }
    function restore(f, a) {
        if (!a)
            return
        const rows = anchorRows(f)
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].key === a.key) {
                root.setTop(f, conversation.anchoredTop(rows[i].top, a.offset, f.contentHeight, f.height))
                return
            }
        }
    }
    // After a change of the layout: the timeline's top while pinned, else
    // the row read in its place.
    function settleTimeline() {
        if (!timeFlick.visible)
            return
        if (root.pinned)
            root.setTop(timeFlick, 0)
        else
            root.restore(timeFlick, root.timeLast)
    }
    // The chat: its end while it was there, else the row read in its place.
    function settleChat() {
        if (!chatFlick.visible)
            return
        if (conversation.chatToEnd())
            root.setTop(chatFlick, Math.max(0, chatFlick.contentHeight - chatFlick.height))
        else
            root.restore(chatFlick, root.chatLast)
    }
    function measureChat() {
        conversation.chatMeasure(chatFlick.contentY / look.scale, chatFlick.height / look.scale,
                                 chatFlick.contentHeight / look.scale)
        root.chatLast = root.currentAnchor(chatFlick)
    }

    // The width the cards and bubbles are measured for.
    onWidthChanged: conversation.setPaneWidth(width / look.scale)
    Component.onCompleted: {
        conversation.setPaneWidth(width / look.scale)
        root.tellStyle()
    }

    // The colours and the font a bubble's HTML is drawn in (the chat's CSS).
    function tellStyle() {
        conversation.setChatStyle(!theme.light, theme.foreground, theme.accent, fontProbe.font.family,
                                  fontProbe.font.pixelSize > 0 ? fontProbe.font.pixelSize : root.px(13))
        conversation.setPageStyle(!theme.light, theme.background, theme.foreground, theme.accent,
                                  settings.uniformMessageFont ? look.systemFont : "", root.px(13))
    }
    Connections {
        target: theme
        function onChanged() { root.tellStyle() }
    }
    Connections {
        target: settings
        function onUniformMessageFontChanged() { root.tellStyle() }
    }
    Txt { id: fontProbe; visible: false; font.pixelSize: root.px(13) }

    // A wheel event the web view passed (its document fits): the column
    // scrolls.
    function wheelOn(f, angle, pixel) {
        if (f === chatFlick)
            conversation.chatScrolled()
        const dy = pixel.y !== 0 ? pixel.y : angle.y / 120 * root.px(60)
        const max = Math.max(0, f.contentHeight - f.height)
        f.contentY = Math.max(0, Math.min(max, f.contentY - dy))
    }

    // The rows near the viewport: the core decides which cards have a live
    // view and which bodies are asked for.
    function framesOf(rep) {
        const out = []
        for (let i = 0; i < rep.count; ++i) {
            const it = rep.itemAt(i)
            if (it)
                out.push({ "key": it.key, "top": it.y, "bottom": it.y + it.height })
        }
        return out
    }
    function reportTimeline() {
        if (!root.visible || conversation.chat)
            return
        const top = timeFlick.contentY - timeColumn.y
        conversation.timelineViewport(framesOf(cards), top, top + timeFlick.height)
    }
    function reportChat() {
        if (!root.visible || !conversation.chat)
            return
        const top = chatFlick.contentY - chatColumn.y
        conversation.chatViewport(framesOf(bubbles), top, top + chatFlick.height)
    }
    // Reported once a frame at most.
    Timer { id: timelineTick; interval: 16; onTriggered: root.reportTimeline() }
    Timer { id: chatTick; interval: 16; onTriggered: root.reportChat() }
    onVisibleChanged: { timelineTick.restart(); chatTick.restart() }

    // A conversation opened: the timeline at its top, the chat at its end
    // (conversation_host.go applyLayout, conversation_chat.go atEnd).
    Connections {
        target: conversation
        function onOpened(chat) {
            if (chat) {
                conversation.chatScrollOpen()
                root.chatLast = null
                root.settleChat()
            } else {
                root.pinned = true
                root.timeLast = null
                root.settleTimeline()
            }
            timelineTick.restart()
            chatTick.restart()
        }
        // The conversation changed under the reader (conversation_view.go
        // update): what was laid out is reconciled by key, the bodies of
        // the rows near the viewport are asked for again (a refresh drops
        // them), and the position is kept.
        function onUpdated() {
            if (timeFlick.contentY <= 1)
                root.pinned = true
            Qt.callLater(root.settleTimeline)
            Qt.callLater(root.settleChat)
            timelineTick.restart()
            chatTick.restart()
        }
        function onLayoutChanged() {
            timelineTick.restart()
            chatTick.restart()
        }
        function onBodyLoaded() {
            timelineTick.restart()
            chatTick.restart()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- the strip over the conversation
        RowLayout {
            objectName: "conversationStrip"
            Layout.fillWidth: true
            Layout.leftMargin: root.px(22)
            Layout.rightMargin: root.px(22)
            Layout.topMargin: root.px(10)
            Layout.bottomMargin: root.px(10)
            spacing: root.px(20)
            Txt {
                visible: conversation.loading
                objectName: "conversationLoading"
                text: conversation.loadingLabel
                color: look.dim
            }
            // The conversation's subject, as MessageView heads a message.
            Txt {
                visible: !conversation.loading && text !== ""
                id: conversationSubject
                objectName: "conversationSubject"
                text: conversation.subject
                color: look.bright
                font.pixelSize: root.px(16)
                font.bold: true
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Item { Layout.fillWidth: !conversationSubject.visible }
            KeyHint {
                action: "foldAll"
                // The glyph of what it does: Expand All once every card is folded.
                icon: conversation.foldAllExpands ? "expandAll" : ""
                objectName: "foldAll"
                visible: conversation.foldAllLabel !== ""
                keys: mail.keyOf("foldAll")
                label: conversation.foldAllLabel
                onActivated: conversation.foldAll()
            }
            KeyHint {
                action: "chatLayout"
                // The glyph of what it does: back to the thread from the chat.
                icon: conversation.chat ? "threadLayout" : ""
                objectName: "chatToggle"
                keys: mail.keyOf("chatLayout")
                label: conversation.toggleLabel
                onActivated: conversation.toggleLayout()
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            // --- the timeline
            Flickable {
                id: timeFlick
                objectName: "timeline"
                anchors.fill: parent
                visible: !conversation.chat
                contentWidth: width
                contentHeight: timeColumn.height + root.px(40)
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                onContentYChanged: {
                    if (!root.settingValue) {
                        // The user scrolled (or the flickable kept the view
                        // in the document): the row under the top stays in
                        // place from now on, unless the view is at the top.
                        if (contentY > 1)
                            root.pinned = false
                        root.timeLast = root.currentAnchor(timeFlick)
                    }
                    timelineTick.restart()
                }
                onHeightChanged: {
                    root.settleTimeline()
                    timelineTick.restart()
                }
                onContentHeightChanged: {
                    root.settleTimeline()
                    timelineTick.restart()
                }

                Item {
                    id: timeColumn
                    x: Math.max(root.px(16), Math.round((timeFlick.width - width) / 2))
                    y: root.px(20)
                    width: Math.min(conversation.columnWidth * look.scale, timeFlick.width - root.px(32))
                    height: timeRows.height

                    Column {
                        id: timeRows
                        width: parent.width
                        spacing: root.px(12)

                        // The issue's card over a Jira conversation
                        // (conversation_issue.go).
                        IssueCard {
                            id: issueCard
                            objectName: "issueCard"
                            width: parent.width
                            card: conversation.issue
                            statusKey: mail.keyOf("changeStatus")
                            showSummary: true
                            onOpenRequested: mail.openIssue("conversation")
                            onStatusRequested: root.statusRequested()
                        }

                        Repeater {
                            id: cards
                            model: conversation.timeline
                            onCountChanged: timelineTick.restart()
                            delegate: ConversationCard {
                                width: timeRows.width
                                pool: timePool
                                onHeightChanged: timelineTick.restart()
                                // A card above the one read moved (another
                                // arrived) without the column's height
                                // changing.
                                onYChanged: Qt.callLater(root.settleTimeline)
                            }
                        }
                    }

                    WebPool {
                        id: timePool
                        objectName: "timelinePool"
                        column: timeColumn
                        anchors.fill: parent
                        onWheel: function (angle, pixel) { root.wheelOn(timeFlick, angle, pixel) }
                    }
                }
            }

            // --- the chat
            Flickable {
                id: chatFlick
                objectName: "chat"
                anchors.fill: parent
                visible: conversation.chat
                contentWidth: width
                contentHeight: chatColumn.height + root.px(40)
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                // A drag or a flick of the user's lets go of the end.
                onMovementStarted: conversation.chatScrolled()
                onContentHeightChanged: {
                    root.settleChat()
                    chatTick.restart()
                }
                onHeightChanged: {
                    root.settleChat()
                    chatTick.restart()
                }
                onContentYChanged: {
                    if (!root.settingValue) {
                        // Away from the end, the end is no longer pinned.
                        if (!conversation.chatAtEnd(contentY / look.scale, height / look.scale,
                                                    contentHeight / look.scale))
                            conversation.chatScrolled()
                        root.measureChat()
                    }
                    chatTick.restart()
                }

                Item {
                    id: chatColumn
                    x: Math.max(root.px(16), Math.round((chatFlick.width - width) / 2))
                    y: root.px(20)
                    width: Math.min(conversation.columnWidth * look.scale, chatFlick.width - root.px(32))
                    height: chatRows.height

                    Column {
                        id: chatRows
                        width: parent.width
                        spacing: root.px(10)
                        // The chat has its own card across the column
                        // (conversation_issue.go: one card per layout).
                        IssueCard {
                            objectName: "chatIssueCard"
                            width: parent.width
                            card: conversation.issue
                            statusKey: mail.keyOf("changeStatus")
                            showSummary: true
                            onOpenRequested: mail.openIssue("conversation")
                            onStatusRequested: root.statusRequested()
                        }
                        Repeater {
                            id: bubbles
                            model: conversation.chatRows
                            onCountChanged: chatTick.restart()
                            delegate: ChatBubble {
                                width: chatRows.width
                                pool: chatPool
                                onHeightChanged: chatTick.restart()
                                onYChanged: Qt.callLater(root.settleChat)
                            }
                        }
                    }

                    WebPool {
                        id: chatPool
                        objectName: "chatPool"
                        column: chatColumn
                        anchors.fill: parent
                        onWheel: function (angle, pixel) { root.wheelOn(chatFlick, angle, pixel) }
                    }
                }
            }
        }
    }
}
