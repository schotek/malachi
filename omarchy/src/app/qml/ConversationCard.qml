// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// One row of the conversation's timeline (conversation_card.go,
// conversation_rows.go, conversation_draft.go): its piece of the timeline
// in the gutter (the sender's avatar or a dot, the line to the rows above
// and below), and beside it a message card, a draft card, an event of an
// issue or the row of older messages. What it shows is the core's row
// (`conversation.timeline`); every string is plain text, and a card's HTML
// is the document of its WebBox, in the pool's locked view.
//
// A card folds to its header and a preview of its text (the arrow, a click
// on the preview); a double click on the header opens the message in a
// window of its own (a draft in the compose window).
Item {
    id: row

    required property var pool
    required property string key
    required property string kind
    required property string messageId
    required property string sender
    required property string initials
    required property var rail
    required property bool unread
    required property bool sent
    required property bool mine
    required property string date
    required property string recipients
    required property bool recipientsOpen
    required property bool foldable
    required property bool folded
    required property string snippet
    required property string body
    required property bool placeholder
    required property string hint
    required property string html
    required property string prefix
    required property bool web
    required property string quoted
    required property string quotedTip
    required property bool quotedShown
    required property var attachments
    required property bool canReply
    required property string replyText
    required property bool canReplyAll
    required property bool canForward
    required property var badges
    required property string text
    required property string draftBadge
    required property string editLabel
    required property string discardLabel
    // {accountId, messageId, loaded, card, partId} of a member
    // (ConversationPane::cardRow): its invitation card's message.
    required property var invitation
    // {accountId, messageId, from, summary} of a member's verdict
    // (ConversationPane::cardRow, signature.go shownSignature); empty for
    // none.
    required property var signature
    // The member's strip of bulk mail (ConversationPane::cardRow,
    // reading::bulkRef); empty for personal mail.
    required property var bulk
    // The bar of the pictures kept on the mail server only
    // (ConversationPane::cardRow): {text, loading}; empty for none.
    required property var pictures
    // Grows when the member's pictures arrived: its view loads the page
    // anew (the page is the same text).
    required property int revision

    function px(n) { return Math.round(n * look.scale) }

    readonly property bool isCard: kind === "card" || kind === "draft"
    // conversation_card.go renderInvitation: the invitation card is made
    // the first time the message has one, and stays (a member let go keeps
    // it as it was).
    readonly property bool hasInvitation: kind === "card" && !!invitation && !!invitation.card
    property bool invitationSeen: false
    onHasInvitationChanged: if (hasInvitation) invitationSeen = true
    Component.onCompleted: if (hasInvitation) invitationSeen = true
    readonly property int gutter: px(28)
    readonly property int gap: px(12)

    implicitHeight: isCard ? card.height : line.implicitHeight + px(4)
    height: implicitHeight

    // --- the timeline
    Item {
        id: timeline
        width: row.gutter
        height: row.height
        readonly property bool avatar: row.rail && row.rail.avatar
        readonly property int markerTop: avatar ? 0 : row.px(6)
        readonly property int markerSize: avatar ? row.gutter : row.px(7)
        Rectangle {
            visible: row.rail && row.rail.above
            x: Math.round((parent.width - width) / 2)
            y: -row.px(12)
            width: 1
            height: row.px(12) + timeline.markerTop - row.px(3)
            color: look.line
        }
        Rectangle {
            visible: row.rail && row.rail.below
            x: Math.round((parent.width - width) / 2)
            y: timeline.markerTop + timeline.markerSize + row.px(3)
            width: 1
            height: Math.max(0, row.height - y)
            color: look.line
        }
        Rectangle {
            objectName: "railMarker"
            x: Math.round((parent.width - width) / 2)
            y: timeline.markerTop
            width: timeline.markerSize
            height: timeline.markerSize
            radius: width / 2
            color: timeline.avatar ? (row.rail.accent ? theme.accent : look.raised) : look.dim
            border.width: timeline.avatar && !row.rail.accent ? 1 : 0
            border.color: look.line
            Txt {
                visible: timeline.avatar
                anchors.centerIn: parent
                text: row.initials
                color: row.rail && row.rail.accent ? theme.accentForeground : theme.foreground
                font.pixelSize: row.px(10)
                font.bold: true
            }
        }
    }

    // --- an event of an issue, the row of older messages
    RowLayout {
        id: line
        visible: !row.isCard
        x: row.gutter + row.gap
        width: row.width - x
        spacing: row.px(10)
        Txt {
            visible: row.kind === "event" && row.sender !== ""
            text: row.sender
            color: theme.foreground
            Layout.alignment: Qt.AlignTop
        }
        Txt {
            objectName: "event"
            text: row.text
            color: look.dim
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Txt {
            visible: row.kind === "event"
            text: row.date
            color: look.dim
            font.pixelSize: row.px(11)
        }
    }

    // --- a message card, a draft card
    Rectangle {
        id: card
        objectName: "card"
        visible: row.isCard
        x: row.gutter + row.gap
        width: row.width - x
        height: content.implicitHeight + row.px(20)
        radius: theme.radius
        color: "transparent"
        border.width: 1
        border.color: row.kind === "draft" ? look.danger : row.unread ? theme.accent : look.line

        // A double click on the header opens the message (or the draft)
        // as a double click on its row does.
        MouseArea {
            id: headerArea
            x: 0
            y: 0
            width: card.width
            height: header.y + header.height + row.px(4)
            acceptedButtons: Qt.LeftButton
            onDoubleClicked: conversation.openCard(row.key)
        }

        ColumnLayout {
            id: content
            x: row.px(14)
            y: row.px(10)
            width: card.width - row.px(28)
            spacing: row.px(6)

            // The header: the fold's arrow, an unread dot, the sender, the
            // badges, the date.
            RowLayout {
                id: header
                Layout.fillWidth: true
                spacing: row.px(8)
                Txt {
                    visible: row.foldable
                    objectName: "foldArrow"
                    text: row.folded ? "▸" : "▾"
                    color: look.dim
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -row.px(4)
                        cursorShape: Qt.PointingHandCursor
                        onClicked: conversation.setFolded(row.messageId, !row.folded)
                    }
                }
                Rectangle {
                    visible: row.unread
                    width: row.px(7)
                    height: width
                    radius: width / 2
                    color: theme.accent
                }
                Txt {
                    objectName: "cardSender"
                    text: row.sender
                    color: look.bright
                    font.bold: true
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Repeater {
                    model: row.badges
                    delegate: Txt {
                        required property string modelData
                        text: modelData
                        color: row.kind === "draft" && modelData === row.draftBadge ? look.danger : look.dim
                        font.pixelSize: row.px(11)
                        font.bold: row.kind === "draft"
                    }
                }
                // The signature badge after the badges
                // (conversation_card.go c.sig), folded too.
                SignatureBadge {
                    objectName: "cardSignature"
                    verdict: row.kind === "card" ? row.signature : ({})
                    Layout.maximumWidth: row.px(260)
                }
                Txt {
                    objectName: "cardDate"
                    text: row.date
                    color: look.dim
                    font.pixelSize: row.px(11)
                }
            }

            // The invitation card: under the header row, inside what
            // folds (conversation_card.go cardSlotInvitation); its name at
            // the bridge is the member's. While it shows, its calendar part
            // gets no chip.
            Loader {
                id: invitationCard
                objectName: "cardInvitation"
                active: row.invitationSeen || row.hasInvitation
                visible: !row.folded && item !== null && item.shown
                Layout.fillWidth: true
                sourceComponent: InvitationCard {
                    handle: "conv:" + row.messageId
                    source: row.invitation
                    onShownChanged: conversation.setInvitationShown(row.messageId, shown)
                }
            }

            // The recipients, opened for the Cc.
            RowLayout {
                visible: row.kind === "card" && !row.folded && row.recipients !== ""
                Layout.fillWidth: true
                spacing: row.px(6)
                Txt {
                    objectName: "cardRecipients"
                    text: row.recipients
                    color: look.dim
                    font.pixelSize: row.px(11)
                    elide: Text.ElideRight
                    wrapMode: row.recipientsOpen ? Text.Wrap : Text.NoWrap
                    Layout.fillWidth: true
                }
                Txt {
                    text: row.recipientsOpen ? "▴" : "▾"
                    color: look.dim
                    font.pixelSize: row.px(11)
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -row.px(4)
                        cursorShape: Qt.PointingHandCursor
                        onClicked: conversation.toggleRecipients(row.messageId)
                    }
                }
            }

            // The strip of bulk mail, the first of the card's bars
            // (conversation_card.go makeBulkBar), inside what folds: its
            // Unsubscribe or Leave List asks over the main window. n acts
            // on the newest card that offers it.
            BulkStrip {
                objectName: "cardBulk"
                visible: row.kind === "card" && !row.folded && !!strip.shown
                source: row.kind === "card" ? row.bulk : ({})
                owner: "main"
                keys: mail.keyOf("unsubscribe")
                Layout.fillWidth: true
            }

            // The bar of the pictures kept on the mail server only
            // (conversation_card.go makePicturesBar, after the bulk strip):
            // Download Pictures downloads the member, and the card's view
            // shows the pictures once they are in. It waits while the
            // download runs.
            RowLayout {
                objectName: "cardPictures"
                visible: row.kind === "card" && !row.folded && !!row.pictures && row.pictures.text !== undefined
                Layout.fillWidth: true
                spacing: row.px(14)
                Txt {
                    objectName: "cardPicturesText"
                    text: (row.pictures && row.pictures.text) || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                KeyHint {
                    objectName: "cardDownloadPictures"
                    button: true
                    action: "downloadPictures"
                    enabled_: !(row.pictures && row.pictures.loading)
                    label: translator.plain(conversation.downloadPicturesLabel)
                    onActivated: conversation.downloadPictures(row.messageId)
                }
            }

            // Folded: a preview of its text, which opens it.
            Txt {
                visible: row.foldable && row.folded
                objectName: "cardPreview"
                text: row.snippet
                color: look.dim
                elide: Text.ElideRight
                maximumLineCount: 1
                Layout.fillWidth: true
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: conversation.setFolded(row.messageId, false)
                }
            }

            // The attachments (conversation_card.go renderChips, the
            // message view's tiles): a click shows the quick look, the
            // secondary button or the ▾ the attachment's menu.
            Flow {
                visible: row.kind === "card" && !row.folded && row.attachments.length > 0
                Layout.fillWidth: true
                spacing: row.px(8)
                Repeater {
                    model: row.attachments
                    delegate: Rectangle {
                        id: chip
                        required property var modelData
                        objectName: "cardAttachment" + modelData.index
                        width: Math.min(chipLine.implicitWidth + row.px(16), content.width)
                        height: row.px(26)
                        radius: theme.radius
                        color: "transparent"
                        border.width: 1
                        border.color: look.line
                        opacity: chip.modelData.enabled === true ? 1 : 0.5
                        function menu() {
                            conversation.attachmentMenuRequested(conversation.attachmentHandle(row.messageId, chip.modelData.index),
                                                                 chip.modelData.name)
                        }
                        RowLayout {
                            id: chipLine
                            anchors.fill: parent
                            anchors.leftMargin: row.px(8)
                            anchors.rightMargin: chipArrow.visible ? row.px(2) : row.px(8)
                            spacing: row.px(6)
                            Txt {
                                text: chip.modelData.name
                                color: theme.foreground
                                font.pixelSize: row.px(11)
                                elide: Text.ElideMiddle
                                Layout.fillWidth: true
                            }
                            Txt {
                                text: chip.modelData.size
                                color: look.dim
                                font.pixelSize: row.px(10)
                            }
                            // The menu's arrow (GTK's "More Actions"); the
                            // mouse look only.
                            PushButton {
                                id: chipArrow
                                objectName: "cardAttachmentMenu" + chip.modelData.index
                                visible: actionStyle.icons
                                enabled: chip.modelData.enabled === true
                                square: true
                                frameless: true
                                implicitHeight: row.px(22)
                                text: "▾"
                                tip: translator.plain(qsTr("More Actions"))
                                onClicked: chip.menu()
                            }
                        }
                        // A click shows the quick look (a program too: a
                        // preview never runs it), or an attached message's
                        // window, as the message view's.
                        MouseArea {
                            z: -1
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: function (mouse) {
                                if (chip.modelData.enabled !== true)
                                    return
                                if (mouse.button === Qt.RightButton)
                                    chip.menu()
                                else if (chip.modelData.attachedMessage === true)
                                    mail.viewAttachedMessage(conversation.attachmentHandle(row.messageId, chip.modelData.index))
                                else
                                    reader.previewHandle(conversation.attachmentHandle(row.messageId, chip.modelData.index))
                            }
                        }
                    }
                }
            }

            Txt {
                visible: !row.folded && row.hint !== ""
                text: row.hint
                color: look.dim
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            // The body: its text, or its HTML on white paper while a view
            // of the pool shows it (the text again, at least as tall as the
            // document was, once the view is let go).
            Item {
                id: bodyArea
                readonly property bool html: row.html !== "" && !row.folded
                readonly property bool webShown: html && cardWeb.webShown
                visible: !row.folded || row.kind === "draft"
                Layout.fillWidth: true
                Layout.preferredHeight: !visible ? 0
                    : webShown ? cardWeb.documentHeight
                    : Math.max(cardBody.implicitHeight, html ? cardWeb.frozenHeight : 0)
                TextEdit {
                    id: cardBody
                    objectName: "cardBody"
                    visible: !bodyArea.webShown
                    width: parent.width
                    text: row.body
                    textFormat: TextEdit.PlainText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    color: row.placeholder ? look.dim : theme.foreground
                    selectionColor: theme.accent
                    selectedTextColor: theme.accentForeground
                    font.pixelSize: row.px(13)
                }
                WebBox {
                    id: cardWeb
                    objectName: "cardWeb"
                    visible: bodyArea.html
                    width: parent.width
                    height: documentHeight
                    pool: row.pool
                    key: row.key
                    messageId: row.messageId
                    html: row.html
                    prefix: row.prefix
                    revision: row.revision
                    wantWeb: row.web
                }
            }

            // The quoted history the daemon cut, and the card's buttons.
            RowLayout {
                visible: row.kind === "draft" || (!row.folded && (row.quoted !== "" || row.canReply || row.canReplyAll || row.canForward))
                Layout.fillWidth: true
                spacing: row.px(16)
                KeyHint {
                    action: "quoted"
                    // The glyph of what it does: Hide Quoted Text while it shows.
                    icon: row.quotedShown ? "hideQuoted" : ""
                    visible: row.kind === "card" && row.quoted !== ""
                    objectName: "cardQuoted"
                    keys: row.quoted
                    label: row.quotedTip
                    onActivated: conversation.toggleQuoted(row.messageId)
                }
                Item { Layout.fillWidth: true }
                KeyHint {
                    action: "reply"
                    visible: row.kind === "card" && row.canReply
                    objectName: "cardReply"
                    label: row.replyText
                    onActivated: conversation.reply(row.messageId, "reply")
                }
                KeyHint {
                    action: "replyAll"
                    visible: row.kind === "card" && row.canReplyAll
                    label: conversation.replyAllLabel
                    onActivated: conversation.reply(row.messageId, "replyAll")
                }
                KeyHint {
                    action: "forward"
                    visible: row.kind === "card" && row.canForward
                    label: conversation.forwardLabel
                    onActivated: conversation.reply(row.messageId, "forward")
                }
                KeyHint {
                    button: true
                    action: "editDraft"
                    visible: row.kind === "draft"
                    objectName: "draftEdit"
                    label: row.editLabel
                    onActivated: conversation.editDraft(row.messageId)
                }
                KeyHint {
                    button: true
                    action: "discard"
                    visible: row.kind === "draft"
                    objectName: "draftDiscard"
                    label: row.discardLabel
                    onActivated: conversation.discardDraft(row.messageId)
                }
            }
        }
    }
}
