// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// One item of the message list: a date section's heading, a message, a
// conversation, a member of an unfolded conversation, or the row that
// loads more. What each shows is the model's (MessageListModel); nothing
// is decided here but where it is drawn.
Item {
    id: row

    required property int index
    // The roles are read through `model`: a heading has no sender and the
    // model answers nothing for it, which a typed required property would
    // complain about.
    required property var model

    readonly property string kind: model.kind ?? ""
    readonly property bool isRow: kind === "message" || kind === "thread" || kind === "member"
    readonly property bool member: kind === "member"
    readonly property bool conversation: kind === "thread"
    readonly property bool selected: model.selected ?? false
    readonly property bool unread: model.unread ?? false
    readonly property bool issueEvent: model.issueEvent ?? false
    // An event of an issue under its conversation is one line: its actor
    // and the change (message_row.go applyIssue).
    readonly property bool eventLine: issueEvent && member
    readonly property bool atCursor: mail.cursor === index
    readonly property string outboxState: model.outboxState ?? ""

    // The secondary button on a row: the window opens the messages' menu.
    signal menuRequested()

    function px(n) { return Math.round(n * look.scale) }
    // The colour of an invitation's pill (widget/pill.go
    // invitationClasses: Invitation blue, Update orange, Cancelled red,
    // Reply grey), as InvitationCard.qml kindColor.
    function invitationColor(kind) {
        switch (kind) {
        case "update": return theme.colors.orange || theme.colors.yellow || theme.accent
        case "cancelled": return theme.colors.red || look.danger
        case "reply": return look.dim
        }
        return theme.colors.blue || theme.accent
    }

    objectName: "row" + index
    width: ListView.view ? ListView.view.width : 0
    height: kind === "dateHeader" ? px(36) : kind === "loadMore" ? px(44) : eventLine ? px(34) : issueEvent ? px(56) : px(78)

    // --- a date section's heading: a click folds the section
    RowLayout {
        visible: row.kind === "dateHeader"
        anchors.fill: parent
        anchors.leftMargin: row.px(16)
        anchors.rightMargin: row.px(16)
        anchors.topMargin: row.px(10)
        spacing: row.px(6)
        Txt {
            text: (row.model.collapsed ?? false) ? "" : ""
            color: look.dim
            font.pixelSize: row.px(10)
        }
        Heading {
            objectName: "rowHeading" + row.index
            text: row.model.headerTitle ?? ""
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
    }

    // --- the row that loads the next page
    Txt {
        visible: row.kind === "loadMore"
        objectName: "loadMore"
        anchors.centerIn: parent
        text: (row.model.loading ?? false) ? qsTr("Loading…") : qsTr("Load More")
        color: look.dim
    }

    // --- a message or a conversation
    Rectangle {
        visible: row.isRow
        anchors.fill: parent
        anchors.leftMargin: row.px(6)
        anchors.rightMargin: row.px(6)
        anchors.topMargin: 1
        anchors.bottomMargin: 1
        radius: theme.radius
        // A row of the Flagged section has a faint wash of the accent, as
        // the GTK client's (style.go, row.flagged-section at 6 %).
        // An unread row has the same wash, so that it stands out of the
        // read ones (a Flagged row has it already: its stripe tells).
        color: row.selected ? look.selection
                            : (row.model.flaggedSection ?? false) || row.unread ? Qt.alpha(theme.accent, 0.06) : "transparent"

        // Unread: a stripe of the accent the row's full height at its
        // edge, fainter than the keyboard's mark, which stands inside it.
        Rectangle {
            visible: row.unread
            objectName: "rowUnread" + row.index
            width: row.px(3)
            height: parent.height
            radius: Math.min(2, theme.radius)
            color: Qt.alpha(theme.accent, 0.55)
        }

        // Where the keyboard is.
        Rectangle {
            visible: row.atCursor
            objectName: "rowCursor" + row.index
            width: row.px(3)
            height: parent.height - row.px(12)
            anchors.verticalCenter: parent.verticalCenter
            radius: Math.min(2, theme.radius)
            color: theme.accent
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.leftMargin: row.px(12) + (row.member ? row.px(18) : 0)
            anchors.rightMargin: row.px(10)
            anchors.topMargin: row.px(7)
            anchors.bottomMargin: row.px(7)
            spacing: row.px(2)

            // Who, and when; on an event of an issue its actor and the
            // change, set smaller.
            RowLayout {
                Layout.fillWidth: true
                spacing: row.px(6)
                Txt {
                    visible: row.unread
                    text: ""
                    font.pixelSize: row.px(9)
                    color: theme.accent
                }
                Txt {
                    objectName: "rowSender" + row.index
                    text: row.model.sender ?? ""
                    // The theme's own text colour: its bright_foreground
                    // can be paler than the text on a light theme.
                    color: theme.foreground
                    // The sender heads the row: semibold, bold while
                    // unread, over the subject's regular weight and the
                    // smaller dim snippet, so that the three lines differ
                    // in a monospaced font too (which may have no medium).
                    font.weight: row.unread ? Font.Bold : Font.DemiBold
                    font.pixelSize: row.issueEvent ? row.px(11) : row.px(13)
                    elide: Text.ElideRight
                    Layout.fillWidth: !row.issueEvent
                    Layout.maximumWidth: row.issueEvent ? row.px(160) : -1
                }
                Txt {
                    visible: row.issueEvent
                    objectName: "rowEvent" + row.index
                    // A symbol, not a word, leads the change after its actor.
                    text: "→ " + (row.model.issueEventText ?? "")
                    color: look.dim
                    font.pixelSize: row.px(11)
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Txt {
                    visible: row.model.hasAttachments ?? false
                    objectName: "rowAttachment" + row.index
                    text: ""
                    color: look.dim
                }
                Txt {
                    visible: row.model.starred ?? false
                    objectName: "rowStar" + row.index
                    text: ""
                    color: theme.colors.yellow || theme.accent
                    // A click on the star takes it off this row's messages,
                    // not the selection's, and selects nothing (the row's
                    // own area lies under it).
                    MouseArea {
                        objectName: "rowStarArea" + row.index
                        anchors.fill: parent
                        anchors.margins: -row.px(4)
                        cursorShape: Qt.PointingHandCursor
                        onClicked: mail.unstarRow(row.index)
                    }
                    TipArea {
                        anchors.fill: parent
                        anchors.margins: -row.px(4)
                        tip: qsTr("Unstar")
                    }
                }
                Txt {
                    text: row.model.dateText ?? ""
                    color: look.dim
                    font.pixelSize: row.px(11)
                }
            }

            // What about: the arrow of a conversation, an issue's key, the
            // subject, and what the row says of itself in capsules.
            RowLayout {
                visible: !row.eventLine
                Layout.fillWidth: true
                spacing: row.px(6)
                Txt {
                    visible: row.conversation
                    objectName: "rowArrow" + row.index
                    text: (row.model.loading ?? false) ? "" : (row.model.expanded ?? false) ? "" : ""
                    color: look.dim
                    font.pixelSize: row.px(10)
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -row.px(8)
                        onClicked: list.toggleThread(row.model.threadKey)
                    }
                }
                Txt {
                    visible: text !== ""
                    objectName: "rowIssueKey" + row.index
                    text: row.model.issueKey ?? ""
                    color: theme.accent
                    font.pixelSize: row.px(11)
                }
                Txt {
                    objectName: "rowSubject" + row.index
                    text: row.model.subject ?? ""
                    color: row.issueEvent ? look.dim : theme.foreground
                    font.pixelSize: row.px(13)
                    font.weight: row.unread ? Font.DemiBold : Font.Normal
                    // A cancelled event's subject (calendar.StrikesSubject).
                    font.strikeout: row.model.invitationStrike ?? false
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                // The invitation's pill right after the subject, as the GTK
                // row's invitation_pill (message_row.blp): Invitation,
                // Update, Cancelled, Reply in the colour of its kind.
                Pill {
                    visible: text !== ""
                    objectName: "rowInvitation" + row.index
                    text: row.model.invitationPill ?? ""
                    tint: row.invitationColor(row.model.invitationKind ?? "")
                    filled: true
                }
                // The capsules as internal/style paints them: the text in
                // the window's colour on a faint paper, the draft's red.
                Pill {
                    visible: text !== ""
                    objectName: "rowCount" + row.index
                    text: row.model.countText ?? ""
                    filled: true
                    fill: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.1)
                    textColor: theme.foreground
                }
                Pill {
                    visible: text !== ""
                    objectName: "rowDraft" + row.index
                    text: row.model.draftPill ?? ""
                    tint: look.danger
                    filled: true
                    fill: Qt.rgba(look.danger.r, look.danger.g, look.danger.b, 0.12)
                }
                // A message (or conversation) with an open linked task
                // (docs/plans/tasks.md U19).
                Pill {
                    visible: text !== ""
                    objectName: "rowTask" + row.index
                    text: row.model.taskPill ?? ""
                    tint: theme.accent
                }
                Pill {
                    visible: text !== ""
                    text: mail.outboxRowText(row.outboxState)
                    tint: row.outboxState === "failed" ? look.danger : look.dim
                }
                StatusPill {
                    visible: text !== ""
                    objectName: "rowStatus" + row.index
                    text: row.model.issueStatus ?? ""
                    statusStyle: row.model.issueStatusStyle ?? ""
                    under: row.selected ? look.selection : theme.background
                    Layout.maximumWidth: row.px(130)
                }
                InternalPill {
                    visible: text !== ""
                    objectName: "rowInternal" + row.index
                    text: row.model.issueInternal ?? ""
                    under: row.selected ? look.selection : theme.background
                }
                Pill {
                    visible: text !== ""
                    objectName: "rowTag" + row.index
                    text: row.model.tag ?? ""
                    filled: true
                    fill: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.1)
                    textColor: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.75)
                    Layout.maximumWidth: row.px(110)
                }
            }

            // The first words, with what a search matched marked, and where
            // a search hit or a row of All Inboxes is.
            RowLayout {
                visible: !row.issueEvent
                Layout.fillWidth: true
                spacing: row.px(8)
                HighlightText {
                    objectName: "rowSnippet" + row.index
                    text: row.model.snippet ?? ""
                    ranges: row.model.highlights ?? []
                    color: look.dim
                    font.pixelSize: row.px(11)
                    Layout.fillWidth: true
                }
                Txt {
                    visible: text !== ""
                    objectName: "rowOrigin" + row.index
                    text: row.model.origin ?? ""
                    color: look.dim
                    font.pixelSize: row.px(10)
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: row.px(150)
                }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        // Under the conversation's arrow, which unfolds without selecting.
        z: -1
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: function (mouse) {
            if (mouse.button === Qt.RightButton) {
                if (!row.isRow)
                    return
                // The menu acts on the selection: a row outside it becomes it.
                if (!row.selected)
                    mail.activateRow(row.index)
                row.menuRequested()
            } else if (row.isRow && (mouse.modifiers & Qt.ControlModifier)) {
                mail.toggleRow(row.index)
            } else if (row.isRow && (mouse.modifiers & Qt.ShiftModifier)) {
                mail.extendTo(row.index)
            } else {
                mail.activateRow(row.index)
            }
        }
        // A draft opens in the compose window, a conversation's row folds
        // or unfolds, any other message opens in a window of its own.
        onDoubleClicked: function (mouse) {
            if (mouse.button !== Qt.LeftButton || !row.isRow)
                return
            mail.activateRow(row.index)
            mail.openSelection()
        }
    }
}
