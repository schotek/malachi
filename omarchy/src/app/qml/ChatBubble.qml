// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// One row of the chat (conversation_chat_row.go): a bubble of somebody
// else's message on the left, of mine on the right, a draft at the end with
// a red tint, and in the middle the events of an issue and the row of older
// messages. A bubble is plain text (the message's text with the quote cut);
// with "Render HTML in Chat" a bubble near the viewport shows the message's
// HTML in a locked view of the pool, over its own colour.
//
// A shortened bubble shows its first lines and "Show More"; one click opens
// it (a draft's opens the draft), a double click opens the message in a
// window of its own.
Item {
    id: row

    required property var pool
    required property string key
    required property string kind
    required property string messageId
    required property string side
    required property string sender
    required property string date
    required property string dateTip
    required property string text
    required property bool placeholder
    required property bool monospace
    required property bool wantsHtml
    required property string html
    required property string prefix
    required property bool web
    required property bool shortened
    required property int attachments
    required property string meta
    // Who and when, for the screen reader (chatAccessibleName).
    required property string accessible
    // Grows when the message's pictures arrived (downloaded from a card or
    // the reading pane): the HTML bubble's view loads the page anew. A
    // bubble has no bars of its own (conversation_chat_row.go setHTML).
    required property int revision

    function px(n) { return Math.round(n * look.scale) }

    readonly property bool center: side === "center"
    readonly property bool mine: side === "right"
    readonly property bool isHtml: wantsHtml && html !== ""
    // A view of the pool shows the HTML now; else the text shows, at least
    // as tall as the document was (bubbleFrozenHeight).
    readonly property bool webShown: isHtml && web.webShown
    readonly property int frozen: conversation.frozenHeight(isHtml, web.webShown,
                                                            conversation.shownHeight(web.applied, previewHeight, shortened))
    // How tall the HTML stands: clipped to the preview while shortened
    // (chatShownHeight), and whether that hides some (chatHtmlOverflows).
    readonly property int htmlHeight: conversation.shownHeight(web.documentHeight, previewHeight, shortened)
    readonly property bool htmlOverflows: conversation.htmlOverflows(web.applied, previewHeight, shortened)
    readonly property int pad: px(12)
    readonly property real maxWidth: isHtml ? row.width : Math.min(row.width, conversation.bubbleMax * look.scale)
    // The lines a shortened bubble shows (ChatPreviewLines).
    readonly property int previewLines: 3
    readonly property int previewHeight: conversation.previewHeight(bodyText.font.pixelSize * 1.35)

    implicitHeight: center ? centerLine.implicitHeight + px(6) : bubbleColumn.implicitHeight
    height: implicitHeight
    Accessible.role: center ? Accessible.StaticText : Accessible.Grouping
    Accessible.name: accessible !== "" ? accessible : text

    // --- an event of an issue, the row of older messages
    ColumnLayout {
        id: centerLine
        visible: row.center
        width: row.width
        spacing: row.px(2)
        Txt {
            objectName: "chatCenter"
            text: row.text
            color: look.dim
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            Layout.fillWidth: true
            // Not a button: the row of older messages only tells
            // (chatCenterRow.showText).
        }
        Txt {
            visible: row.meta !== ""
            text: row.meta
            color: look.dim
            font.pixelSize: row.px(11)
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
        }
    }

    // --- a bubble
    ColumnLayout {
        id: bubbleColumn
        visible: !row.center
        width: row.width
        spacing: row.px(3)

        // Who wrote it and when, over the bubble.
        RowLayout {
            Layout.alignment: row.mine ? Qt.AlignRight : Qt.AlignLeft
            Layout.maximumWidth: row.maxWidth
            spacing: row.px(8)
            Txt {
                visible: !row.mine && row.sender !== ""
                objectName: "chatSender"
                text: row.sender
                color: theme.foreground
                font.pixelSize: row.px(11)
                font.bold: true
                elide: Text.ElideRight
                Layout.fillWidth: true
                MouseArea {
                    anchors.fill: parent
                    onDoubleClicked: conversation.chatActivate(row.key)
                }
            }
            Txt {
                objectName: "chatDate"
                text: row.date
                color: row.kind === "draft" ? look.danger : look.dim
                font.pixelSize: row.px(11)
                font.bold: row.kind === "draft"
                // The row over the bubble opens the message too, also where
                // the bubble's HTML takes the clicks.
                MouseArea {
                    anchors.fill: parent
                    onDoubleClicked: conversation.chatActivate(row.key)
                }
            }
        }

        Rectangle {
            id: bubble
            objectName: "bubble"
            Layout.alignment: row.mine ? Qt.AlignRight : Qt.AlignLeft
            Layout.preferredWidth: row.isHtml ? row.maxWidth
                : Math.min(row.maxWidth, Math.max(bodyText.implicitWidth, more.visible ? more.implicitWidth : 0,
                                                  clip_.visible ? clip_.implicitWidth : 0) + 2 * row.pad)
            Layout.preferredHeight: inner.implicitHeight + 2 * row.px(8)
            radius: Math.max(theme.radius, row.px(10))
            color: row.kind === "draft" ? Qt.alpha(look.danger, 0.16)
                 : row.mine ? Qt.alpha(theme.accent, 0.16) : look.raised
            border.width: row.mine || row.kind === "draft" ? 0 : 1
            border.color: look.line

            ColumnLayout {
                id: inner
                x: row.pad
                y: row.px(8)
                width: bubble.width - 2 * row.pad
                spacing: row.px(4)

                // The text, or the HTML clipped to the preview's lines
                // while shortened; the text again once the view is let go.
                Item {
                    id: bodyArea
                    Layout.fillWidth: true
                    Layout.preferredHeight: row.webShown ? row.htmlHeight
                                                         : Math.max(bodyText.implicitHeight, row.frozen)
                    Txt {
                        id: bodyText
                        objectName: "bubbleText"
                        visible: !row.webShown
                        width: parent.width
                        text: row.text
                        color: row.placeholder ? look.dim : theme.foreground
                        font.family: row.monospace ? "monospace" : fontProbe.font.family
                        font.pixelSize: row.px(13)
                        wrapMode: Text.Wrap
                        maximumLineCount: row.shortened ? row.previewLines : 2147483647
                        elide: row.shortened ? Text.ElideRight : Text.ElideNone
                    }
                    Item {
                        visible: row.isHtml
                        clip: true
                        width: parent.width
                        height: row.htmlHeight
                        WebBox {
                            id: web
                            objectName: "bubbleWeb"
                            width: parent.width
                            height: implicitHeight
                            pool: row.pool
                            key: row.key
                            messageId: row.messageId
                            html: row.html
                            prefix: row.prefix
                            revision: row.revision
                            wantWeb: row.web
                            bubble: true
                            // The view ends where the fade starts: a click
                            // on the fade is the bubble's.
                            shownHeight: fade.visible ? Math.max(0, row.htmlHeight - fade.height) : row.htmlHeight
                        }
                        Rectangle {
                            id: fade
                            visible: row.webShown && row.htmlOverflows
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: row.px(24)
                            gradient: Gradient {
                                GradientStop { position: 0; color: Qt.alpha(bubble.color, 0) }
                                GradientStop { position: 1; color: bubble.color }
                            }
                        }
                    }
                }
                Txt {
                    id: more
                    objectName: "showMore"
                    visible: row.shortened && row.kind !== "draft"
                             && (row.webShown ? row.htmlOverflows : bodyText.truncated)
                    text: conversation.showMoreLabel
                    color: theme.accent
                    font.pixelSize: row.px(12)
                }
                Rectangle {
                    id: clip_
                    visible: row.attachments > 0
                    implicitWidth: clipLine.implicitWidth + row.px(14)
                    implicitHeight: clipLine.implicitHeight + row.px(4)
                    radius: height / 2
                    color: "transparent"
                    border.width: 1
                    border.color: look.line
                    Txt {
                        id: clipLine
                        anchors.centerIn: parent
                        // A paper clip and the number of attachments.
                        text: "📎 " + row.attachments
                        color: look.dim
                        font.pixelSize: row.px(11)
                    }
                }
            }

            // One click opens a shortened bubble (a draft), a double click
            // the message's window. Under the web view, which takes its own
            // clicks: there the date row over the bubble opens it.
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                cursorShape: row.shortened ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: conversation.chatClick(row.key)
                onDoubleClicked: conversation.chatActivate(row.key)
            }
        }
    }
    Txt { id: fontProbe; visible: false }
}
