// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Malachi

// One message as the reading pane and the message window show it: the
// header, the bars about its pictures, its attachments and its body, and
// under the body the "•••" of its quoted history. What it shows is a
// reader's (core/readercontroller.h): the main window's, or the message
// window's own. Every string of the message is plain text, and its HTML is
// only ever in the locked view (HtmlBody).
//
// An HTML body that fits the area is only as tall as its document, so the
// "•••" stands right under its last line (message_view_fit.go,
// messagewindow::fitsBody); a taller one fills the area and scrolls.
Item {
    id: root

    required property var messageReader
    // A dark theme draws the HTML on its own background, in its colours;
    // the preference uniform-message-font puts it in the system font.
    function tellPageStyle() {
        if (root.messageReader)
            root.messageReader.setPageStyle(!theme.light, theme.background, theme.foreground, theme.accent,
                                            settings.uniformMessageFont ? look.systemFont : "", root.px(13))
    }
    onMessageReaderChanged: tellPageStyle()
    Connections {
        target: theme
        function onChanged() { root.tellPageStyle() }
    }
    Connections {
        target: settings
        function onUniformMessageFontChanged() { root.tellPageStyle() }
    }
    // What the pictures of the message's HTML are addressed under.
    property string prefix: ""
    // The Outbox's and Drafts' bars over the message (the main window's).
    property bool banners: false
    // In a message window: its keys (keytable "msg…"), and no Save As
    // (the main window's dialogs; the attachment's menu has Open alone).
    property bool inWindow: false
    function key(id) {
        return root.inWindow ? mail.keyOf("msg" + id.charAt(0).toUpperCase() + id.slice(1)) : mail.keyOf(id)
    }
    // An attached message's window (embedded_window.blp): the message
    // alone, read-only, with only "load now" on its bar of remote images
    // (no Trust Sender). Its reader gives it no signature, invitation or
    // pictures bar (ReaderController::showEmbedded).
    property bool embedded: false
    // The secondary button on an attachment, and its ▾ in the mouse look:
    // its menu (View, Open, Save As…), which the window shows
    // (attachments.go chipMenu).
    signal attachmentMenuRequested(int index)
    // A click on the tile of an attached message: its own window
    // (attachments.go buildChip, nested), not the quick look.
    signal attachedMessageRequested(int index)
    // A right click on a picture of the HTML body (its malachi-cid: URL).
    signal imageMenuRequested(string url)
    // A click on an address of the header (addresses.go chip): its menu,
    // which the window shows (Copy Address, New Message, the contacts
    // item of contacts_chips.go).
    signal addressMenuRequested(string name, string address, string full)
    signal saveAllRequested()
    // The issue card over a message of a Jira account (app/issuecards.h
    // IssueCardView: `card`), and what its key and its status pill ask.
    property var issueView: null
    readonly property var issue: root.issueView ? root.issueView.card : ({})
    readonly property bool hasIssue: root.issue.shown === true
    signal issueOpenRequested()
    signal statusRequested()
    // The name of this view's invitation card at the calendar bridge
    // (InvitationCard.qml): "reader" in the main window, "window:…" in a
    // message window; "" draws none.
    property string invitationHandle: ""
    // Where the questions and toasts of the bulk-mail strip's Unsubscribe
    // go: "main", or a message window's "window:<prefix>".
    property string bulkOwner: "main"

    function px(n) { return Math.round(n * look.scale) }

    readonly property bool isHtml: root.messageReader.bodyKind === Reader.Html
    // Once a message had HTML the view stays, so the engine starts once.
    property bool htmlSeen: false
    onIsHtmlChanged: if (isHtml) htmlSeen = true
    Component.onCompleted: {
        tellPageStyle()
        watchContacts()
        if (isHtml)
            htmlSeen = true
    }
    // The locked view cannot show this HTML (no locked profile, a document
    // that failed): the message's plain text stands in for it, as text.
    readonly property bool htmlDown: isHtml && html.item !== null && html.item.down
    readonly property bool showsHtml: isHtml && !htmlDown

    // Another message starts at its top.
    readonly property string shownId: root.messageReader.messageId
    onShownIdChanged: textFlick.contentY = 0

    // The header's addresses are looked up once for the chips' contacts
    // item (contacts_chips.go watch: the message's id is the key); asked
    // again when a row unfolds or Cc comes with the message. An attached
    // message's window has no chips' menus.
    property string watchedAddresses: ""
    function watchContacts() {
        const r = root.messageReader
        if (root.embedded || r.messageId === "")
            return
        const all = r.from.concat(r.to, r.cc).map(a => a.address)
        const line = r.messageId + "\n" + all.join("\n")
        if (line === root.watchedAddresses)
            return
        root.watchedAddresses = line
        contacts.watchAddresses(r.messageId, r.accountId, all)
    }
    Connections {
        target: root.messageReader
        function onChanged() { root.watchContacts() }
    }
    // The header's addresses as a picker's rows (@): each its full form,
    // its row's name under it, a line between the rows; the address and
    // the name ride along for the menu.
    function addressItems() {
        const r = root.messageReader
        const rows = []
        const add = (list, label) => {
            for (let i = 0; i < list.length; ++i)
                rows.push({ id: String(rows.length), label: list[i].full, detail: label, depth: 0,
                            enabled: list[i].address !== "", section: i === 0 && rows.length > 0,
                            name: list[i].name, address: list[i].address })
        }
        add(r.from, r.fromLabel)
        add(r.to, r.toLabel)
        add(r.cc, r.ccLabel)
        return rows
    }

    // The view goes (a message window closes): its browser view is let go
    // through the gate (webgate.h).
    function releaseViews() {
        if (html.item)
            html.item.release()
    }

    // Space and Shift+Space: a page of the body down and up.
    function scrollPage(direction) {
        if (root.showsHtml) {
            if (html.item)
                html.item.scrollPage(direction)
            return
        }
        const max = Math.max(0, textFlick.contentHeight - textFlick.height)
        textFlick.contentY = Math.max(0, Math.min(max, textFlick.contentY + direction * textFlick.height * 0.85))
    }

    // One row of the header: From, To or Cc with the addresses, and "more"
    // where some are folded away.
    component AddressLine: RowLayout {
        id: line
        property string label: ""
        property var addresses: []
        property string more: ""
        property int field: 0
        property bool whole: false
        property string trailing: ""
        visible: addresses.length > 0
        spacing: root.px(10)
        Txt {
            text: line.label
            color: look.dim
            Layout.preferredWidth: root.px(52)
            Layout.alignment: Qt.AlignTop
        }
        // The addresses, each a chip of its own whose click opens its menu
        // (addresses.go chip); `text` is the row as one line.
        Flow {
            id: chips
            objectName: "address" + line.field
            readonly property string text: line.addresses.map(a => line.whole ? a.full : a.displayName).join(", ")
            Layout.fillWidth: true
            Repeater {
                model: line.addresses
                delegate: Txt {
                    id: chip
                    required property var modelData
                    required property int index
                    objectName: "addressChip" + line.field + "_" + index
                    width: Math.min(implicitWidth, chips.width)
                    text: (line.whole ? modelData.full : modelData.displayName)
                          + (index < line.addresses.length - 1 ? ", " : "")
                    color: chipMouse.containsMouse ? theme.accent : theme.foreground
                    elide: Text.ElideRight
                    MouseArea {
                        id: chipMouse
                        anchors.fill: parent
                        enabled: !root.embedded && chip.modelData.address !== ""
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.addressMenuRequested(chip.modelData.name, chip.modelData.address, chip.modelData.full)
                    }
                }
            }
        }
        Txt {
            visible: line.more !== ""
            objectName: "addressMore" + line.field
            text: line.more
            color: theme.accent
            Layout.alignment: Qt.AlignTop
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.messageReader.expandAddresses(line.field)
            }
        }
        Txt {
            visible: line.trailing !== ""
            objectName: "date"
            text: line.trailing
            color: look.dim
            font.pixelSize: root.px(11)
            Layout.alignment: Qt.AlignTop
        }
    }

    // A bar about the pictures of the message: what is held back, and the
    // keys that let it in.
    component Bar: RowLayout {
        id: bar
        property string text: ""
        property bool busy: false
        default property alias hints: hintRow.data
        spacing: root.px(14)
        Txt {
            text: ""
            color: look.dim
        }
        Txt {
            text: bar.text
            color: theme.foreground
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        RowLayout {
            id: hintRow
            spacing: root.px(16)
            opacity: bar.busy ? 0.45 : 1
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.px(22)
        anchors.rightMargin: root.px(22)
        anchors.topMargin: root.px(16)
        spacing: root.px(8)

            // invitation_card.go: the invitation card of a message with a
            // calendar part, above the headers (window.blp
            // invitation_card_slot, before the issue card's). While it
            // shows, the reader gives its calendar part no tile.
            InvitationCard {
                objectName: "invitationCardView"
                handle: root.invitationHandle
                source: root.invitationHandle !== "" ? root.messageReader.invitation : ({})
                Layout.fillWidth: true
                Layout.bottomMargin: root.px(4)
                onShownChanged: root.messageReader.setInvitationCardShown(shown)
            }
            // issue_card.go: the card over the headers; the issue's
            // summary is the subject.
            IssueCard {
                objectName: "issueCard"
                card: root.issue
                statusKey: root.key("changeStatus")
                Layout.fillWidth: true
                Layout.bottomMargin: root.px(4)
                onOpenRequested: root.issueOpenRequested()
                onStatusRequested: root.statusRequested()
            }
            Txt {
                objectName: "subject"
                text: root.hasIssue && root.issue.subject !== "" ? root.issue.subject : root.messageReader.subject
                color: look.bright
                font.pixelSize: root.px(16)
                font.bold: true
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            AddressLine {
                label: root.messageReader.fromLabel
                addresses: root.messageReader.from
                more: root.messageReader.fromMoreText
                field: Reader.From
                whole: true
                trailing: root.messageReader.dateText
                Layout.fillWidth: true
            }
            // The signature badge under the date (message_view.go
            // sigBadge, signature.go renderSignature).
            SignatureBadge {
                objectName: "messageSignature"
                verdict: root.messageReader.signature
                Layout.alignment: Qt.AlignRight
                Layout.maximumWidth: parent.width
            }
            AddressLine {
                label: root.messageReader.toLabel
                addresses: root.messageReader.to
                more: root.messageReader.toMoreText
                field: Reader.To
                Layout.fillWidth: true
            }
            AddressLine {
                label: root.messageReader.ccLabel
                addresses: root.messageReader.cc
                more: root.messageReader.ccMoreText
                field: Reader.Cc
                Layout.fillWidth: true
            }

            // The strip of bulk mail (bulk.go, window.blp bulk_bar): a
            // newsletter's, a mailing list's or an automated message's,
            // with Unsubscribe or Leave List (n), which asks first. An
            // attached message has none (its reader gives no bulk).
            BulkStrip {
                objectName: "messageBulk"
                source: root.messageReader.bulk
                owner: root.bulkOwner
                action: root.inWindow ? "msgUnsubscribe" : "unsubscribe"
                keys: root.key("unsubscribe")
                Layout.fillWidth: true
            }

            // A message of the Outbox: where its delivery stands, and
            // Retry after a failure. A message of Drafts: Edit.
            Bar {
                visible: root.banners && mail.outboxBanner !== ""
                objectName: "outboxBanner"
                text: mail.outboxBanner
                Layout.fillWidth: true
                KeyHint {
                    button: true
                    action: "retry"
                    visible: mail.outboxButton !== ""
                    objectName: "outboxRetry"
                    keys: mail.keyOf("retry")
                    label: mail.outboxButton
                    onActivated: actions.retrySelected()
                }
            }
            Bar {
                visible: root.banners && mail.draftBanner
                objectName: "draftBanner"
                text: qsTr("This message is a draft")
                Layout.fillWidth: true
                KeyHint {
                    button: true
                    action: "editDraft"
                    objectName: "draftEdit"
                    keys: mail.keyOf("editDraft")
                    label: qsTr("Edit")
                    onActivated: actions.editDraft()
                }
            }
            Bar {
                visible: root.messageReader.remoteBarVisible
                objectName: "remoteBar"
                text: root.messageReader.remoteBarText
                busy: root.messageReader.remoteBarLoading
                Layout.fillWidth: true
                KeyHint { objectName: "loadPictures"; action: "loadImages"; keys: root.key("loadImages"); label: translator.plain(root.messageReader.loadImagesLabel); onActivated: root.messageReader.loadImages() }
                KeyHint { button: true; visible: !root.embedded; objectName: "trustSender"; action: "trustSender"; keys: root.key("trustSender"); label: translator.plain(root.messageReader.trustSenderLabel); onActivated: root.messageReader.trustSender() }
            }
            Bar {
                visible: root.messageReader.picturesBarVisible
                objectName: "picturesBar"
                text: root.messageReader.picturesBarText
                busy: root.messageReader.picturesBarLoading
                Layout.fillWidth: true
                KeyHint { button: true; action: "downloadPictures"; keys: root.key("downloadPictures"); label: translator.plain(root.messageReader.downloadPicturesLabel); onActivated: root.messageReader.downloadPictures() }
            }

            // The attachments: a line that sums them up, then one tile each.
            ColumnLayout {
                visible: root.messageReader.attachments.length > 0
                objectName: "attachments"
                Layout.fillWidth: true
                spacing: root.px(6)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(16)
                    Heading {
                        objectName: "attachmentSummary"
                        text: root.messageReader.attachmentSummary
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    KeyHint {
                        button: true
                        action: "saveAll"
                        visible: root.messageReader.saveAllVisible && !root.inWindow
                        enabled_: root.messageReader.saveAllEnabled
                        keys: mail.keyOf("saveAll")
                        label: translator.plain(root.messageReader.saveAllLabel)
                        onActivated: root.saveAllRequested()
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Repeater {
                        model: root.messageReader.attachments
                        delegate: Rectangle {
                            id: tile
                            required property var modelData
                            objectName: "attachment" + modelData.index
                            width: Math.min(root.px(230), root.width - root.px(44))
                            height: root.px(44)
                            radius: theme.radius
                            color: "transparent"
                            border.width: 1
                            border.color: look.line
                            opacity: modelData.enabled ? 1 : 0.5
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: root.px(10)
                                anchors.rightMargin: arrow.visible ? root.px(4) : root.px(10)
                                spacing: root.px(8)
                                Txt {
                                    text: tile.modelData.remote ? "" : ""
                                    color: look.dim
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Txt {
                                        text: tile.modelData.name
                                        color: theme.foreground
                                        elide: Text.ElideMiddle
                                        Layout.fillWidth: true
                                    }
                                    Txt {
                                        text: tile.modelData.sizeText
                                        color: look.dim
                                        font.pixelSize: root.px(10)
                                    }
                                }
                                // The menu's arrow at the tile's end (GTK's
                                // "More Actions"); the mouse look only, the
                                // text look keeps the tile as it is.
                                PushButton {
                                    id: arrow
                                    objectName: "attachmentMenu" + tile.modelData.index
                                    visible: actionStyle.icons
                                    enabled: tile.modelData.enabled
                                    square: true
                                    frameless: true
                                    implicitHeight: root.px(30)
                                    text: "▾"
                                    tip: translator.plain(qsTr("More Actions"))
                                    onClicked: root.attachmentMenuRequested(tile.modelData.index)
                                }
                            }
                            // A click shows the quick look (a program too: a
                            // preview never runs it), or an attached
                            // message's window; the secondary button the
                            // menu.
                            MouseArea {
                                z: -1
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                cursorShape: Qt.PointingHandCursor
                                onClicked: function (mouse) {
                                    if (!tile.modelData.enabled)
                                        return
                                    if (mouse.button === Qt.RightButton)
                                        root.attachmentMenuRequested(tile.modelData.index)
                                    else if (tile.modelData.attachedMessage)
                                        root.attachedMessageRequested(tile.modelData.index)
                                    else
                                        root.messageReader.previewAttachment(tile.modelData.index)
                                }
                            }
                        }
                    }
                }
            }

        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        // The body: the plain text (or the sentence that stands for a
        // body: loading, held back, failed), or the HTML in the locked
        // view, and its plain text where that view is not available.
        Item {
            id: bodyArea
            Layout.fillWidth: true
            Layout.fillHeight: true

            // The room of the body: the area less the row of the "•••"
            // under it. The address of a link under the pointer does not
            // count: it shows over the bottom of the area, so that pointing
            // at a link never moves the body (message_view_fit.go).
            readonly property int room: height - (quotedRow.visible ? quotedRow.height + root.px(8) : 0)
            readonly property int documentPx: root.showsHtml && html.item ? html.item.contentHeight : -1
            readonly property int frame: html.item ? html.item.frame : 0
            readonly property bool fitted: root.showsHtml && mail.fitsBody(documentPx + 2 * frame, room)

            Txt {
                visible: root.messageReader.spinnerVisible
                objectName: "bodyLoading"
                anchors.centerIn: parent
                text: qsTr("Loading…")
                color: look.dim
            }
            Flickable {
                id: textFlick
                visible: !root.showsHtml
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: bodyArea.room
                contentHeight: textColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                ColumnLayout {
                    id: textColumn
                    width: textFlick.width - root.px(8)
                    spacing: root.px(10)
                    TextEdit {
                        objectName: "bodyText"
                        Layout.fillWidth: true
                        // An event of an issue has its changes for a body
                        // (issue_reading.go eventBody), never fetched.
                        text: root.messageReader.bodyKind === Reader.Event ? (root.issue.eventBody || "")
                              : root.htmlDown ? root.messageReader.plainText : root.messageReader.bodyText
                        textFormat: TextEdit.PlainText
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        color: theme.foreground
                        selectionColor: theme.accent
                        selectedTextColor: theme.accentForeground
                        font.family: "monospace"
                        font.pixelSize: root.px(13)
                    }
                    Txt {
                        visible: text !== ""
                        objectName: "bodyHint"
                        text: root.messageReader.hintText
                        color: look.dim
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
            }
            Loader {
                id: html
                objectName: "htmlBody"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: bodyArea.fitted ? bodyArea.documentPx + 2 * bodyArea.frame : bodyArea.room
                active: root.htmlSeen
                visible: root.showsHtml
                source: "HtmlBody.qml"
                onLoaded: {
                    item.messageReader = Qt.binding(() => root.messageReader)
                    item.prefix = Qt.binding(() => root.prefix)
                    item.imageMenuRequested.connect(root.imageMenuRequested)
                }
            }

            // The quoted history the daemon folded away: right under the
            // body.
            RowLayout {
                id: quotedRow
                visible: root.messageReader.quotedButtonVisible
                anchors.left: parent.left
                anchors.right: parent.right
                y: (root.showsHtml ? html.height : textFlick.height) + root.px(8)
                spacing: root.px(14)
                KeyHint {
                    action: "quoted"
                    // The glyph of what it does: Hide Quoted Text while it shows.
                    icon: root.messageReader.quotedShown ? "hideQuoted" : ""
                    objectName: "quoted"
                    keys: root.key("quoted")
                    label: translator.plain(root.messageReader.quotedButtonLabel)
                    onActivated: root.messageReader.toggleQuoted()
                }
            }
            // The address a link under the pointer leads to, over the
            // bottom of the area (GTK's status label at the bottom of the
            // pane).
            Rectangle {
                visible: hovered.text !== ""
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: Math.min(parent.width, hovered.implicitWidth + root.px(16))
                height: hovered.implicitHeight + root.px(6)
                color: theme.background
                border.width: 1
                border.color: look.line
                z: 3
                Txt {
                    id: hovered
                    objectName: "hoveredLink"
                    anchors.fill: parent
                    anchors.leftMargin: root.px(8)
                    anchors.rightMargin: root.px(8)
                    verticalAlignment: Text.AlignVCenter
                    text: root.showsHtml && html.item ? html.item.hoveredLink : ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignRight
                }
            }
        }
    }
}
