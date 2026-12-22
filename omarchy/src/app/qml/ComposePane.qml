// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The compose pane: one message being written, as the compose window
// (ComposeWindow.qml) and the Board's suggested reply (BoardReplyEditor.qml)
// draw it, the GTK client's compose.Pane in its two layouts. The pane
// holds the layout and the keys; every rule about the draft is the
// session's (core/composesession.h), which the pane reaches through its
// object `compose` (app/composemanager.h ComposeHost).
//
// The shape follows the compose window of the GTK and macOS clients (rows
// of the header with a rule between them, the editor, the quoted message
// under it, the attachments, the actions at the bottom) in the idiom of
// Omarchy: one surface, no toolbar and no buttons, the actions are keys.
// A letter alone is text here, so every key goes with Ctrl; the table of
// them is app/keytable.h (sections Compose and Formatting), which F1 shows.
//
// The mouse's look (actionStyle.icons) draws the bottom as the macOS
// client's card (ComposePane.swift makeActionCard): the attachments, and
// one row of Formatting, Attach and Insert Image as icons, then who it is
// from and Send. Save Draft and Discard go into the ⋯ menu at the top
// right, beside the ? of the shortcuts. The keys are the same in both.
//
// The Board's pane (compose.inlinePane: pane.go's LayoutInline) has no
// line of the title, no From (the draft's account), no quoted original
// and no assistant's row; its editor is as tall as its text within the
// board's bounds (board/editor_height.go), and its foot has the status
// line and Discard (pane_layout.go buildInlineFooter). Its keys act only
// while the keyboard is in it (wireInlineShortcuts); Escape there is the
// main window's, which gives the keyboard back to the board, unless a menu
// or the completion of the pane is open. Its questions are the main
// window's.
//
// Every text of a draft, of a contact or of a file is drawn as plain text.
// The HTML of the message being written and of the quoted one is only ever
// in the editor's locked view (src/webview MailEditor).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: cw
    // The pane's object (a ComposeHost).
    required property var compose
    readonly property var session: compose.session
    // The Board's pane: in the main window, without a window of its own.
    readonly property bool inlinePane: compose.inlinePane === true
    // The Board's pane: how tall the detail it is in shows (the editor's
    // height is a share of it, at most).
    property real visibleHeight: 0

    function px(size) { return Math.round(size * look.scale) }

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // The mouse's look: icons and buttons where the text look has keys.
    readonly property bool mouseLook: actionStyle.icons
    // Who the message is from, and whether a click may change it.
    readonly property string fromLabel: {
        const items = session.fromItems
        const at = session.fromIndex
        return at >= 0 && at < items.length ? items[at].label : ""
    }
    readonly property bool fromChoosable: session.fromEnabled && session.fromItems.length > 1
    // How far the rows of the foot stand in: from the window's edge in the
    // text look, from the card's in the mouse's; the Board's pane stands
    // in its slot already.
    readonly property int footerInset: mouseLook ? px(8) : edge
    // How far the rows stand in from the side.
    readonly property int edge: inlinePane ? 0 : px(20)
    // The editor's and the quoted panel's MailEditor; null in a test that
    // brings its own.
    readonly property var editor: editorLoader.item
    readonly property var quoted: quotedLoader.item
    // The row of formatting keys is on show.
    property bool formatting: false
    // Something lies over the pane and has the keys.
    readonly property bool overlay: compose.questionOpen || picker.open || help.open || linkPrompt.open
    // The keys of the pane act: always in the window; in the Board's pane
    // while the keyboard is in it.
    readonly property bool keysOn: !inlinePane || cw.activeFocus
    // Escape is the pane's own: something of it is open.
    readonly property bool ownsEscape: overlay || session.suggestionsVisible
    readonly property int labelWidth: Math.ceil(Math.max(toRow.labelNeed, subjectLabel.implicitWidth, px(64)))
    // The Board's editor: as tall as its text, never shorter than a few
    // lines, never taller than 480 nor 60 % of what the detail shows
    // (board.NewEditorHeight).
    readonly property real editorHeight: {
        const least = px(160)
        const cap = visibleHeight > 0 ? Math.max(least, Math.min(px(480), visibleHeight * 0.6)) : px(480)
        const content = cw.editor && cw.editor.documentHeight > 0 ? cw.editor.documentHeight : 0
        return Math.round(Math.min(Math.max(content, least), cap))
    }
    // The assistant's row and its rewrite (ComposeAssistant.qml): shown
    // while the one-shot requests of In App can run.
    readonly property var assist: compose.assistant
    readonly property bool assistShown: assist.shown === true
    readonly property var rewrite: assist.rewrite || ({})

    implicitHeight: column.implicitHeight

    Component.onCompleted: {
        if (!compose.ownEditor) {
            // Both in the window's own realm (its profile, its pictures).
            // The Board's editor is as tall as its text (sized); it has no
            // quoted original.
            editorLoader.setSource("ComposeEditor.qml", { realm: compose.realm, wholeDraft: compose.wholeDraft,
                                                          sized: cw.inlinePane })
            if (!cw.inlinePane) {
                // Read only and as tall as its message, up to a part of the window.
                quotedLoader.setSource("ComposeEditor.qml", { realm: compose.realm, readOnly: true, sized: true })
            }
            compose.setEditors(editorLoader.item ? editorLoader.item.session : null,
                               quotedLoader.item ? quotedLoader.item.session : null)
        }
        // The Board's pane takes the keyboard when the board says.
        if (cw.inlinePane)
            return
        // A reply starts in the text (the session asks the editor); a new
        // message starts with who it is for.
        if (!session.comment && session.to.count === 0)
            toRow.take()
        else
            cw.toText()
    }

    Connections {
        target: cw.compose
        // A question takes the keyboard from a field and from the editor.
        function onQuestionChanged() {
            if (cw.compose.questionOpen)
                sink.forceActiveFocus()
            else
                cw.toText()
        }
    }
    Connections {
        target: cw.session
        // A picture was imported for the body: the editor places it.
        function onImageInserted(contentId) {
            if (cw.editor)
                cw.editor.session.insertImage(contentId)
        }
    }

    // --- what the keys do ---------------------------------------------------

    function toText() {
        if (!cw.editor || !cw.editor.available) {
            sink.forceActiveFocus()
            return
        }
        // The caret is where it was left; in a text nobody was in yet it
        // is at the start, where the editor puts it before it is ready.
        cw.editor.session.focus()
    }
    function goBack() {
        if (help.open)
            help.open = false
        else if (compose.questionOpen)
            compose.cancelQuestion()
        else if (picker.open)
            picker.close()
        else if (linkPrompt.open)
            linkPrompt.close()
        else if (session.suggestionsVisible)
            session.hideSuggestions()
        else if (!cw.assistantBack() && !cw.inlinePane)
            compose.close()
    }
    // Esc of the assistant's row: the rewrite closes, a request stops, a
    // finished answer goes; true when it did one of them.
    function assistantBack() {
        if (!cw.assistShown)
            return false
        if (cw.rewrite.open === true) {
            compose.rewriteClose()
            cw.toText()
            return true
        }
        if (cw.assist.running === true || cw.assist.buttons === true) {
            compose.assistantStop()
            return true
        }
        return false
    }
    // Replace: the rewrite's answer while it is open, else the row's.
    function assistantReplace() {
        if (cw.rewrite.open === true) {
            if (cw.rewrite.canApply === true)
                compose.rewriteApply(false)
        } else if (cw.assist.buttons === true) {
            compose.assistantReplace()
        }
    }
    function rewritePreset(index) {
        const presets = cw.rewrite.presets || []
        if (cw.rewrite.open === true && index < presets.length && presets[index].enabled)
            compose.rewritePreset(presets[index].id)
    }
    function goOn() {
        // Enter gives the question its default answer, as GTK: Save Draft
        // on closing, Cancel for discarding (its yes is Ctrl+Enter).
        if (compose.questionOpen && compose.questionDestructive)
            compose.cancelQuestion()
        else if (compose.questionOpen)
            compose.confirmQuestion()
        else if (picker.open)
            picker.accept()
    }
    function pickFrom() {
        if (session.fromEnabled && session.fromItems.length > 1) {
            sink.forceActiveFocus()
            picker.show("from", qsTr("From"), compose.fromItems())
        }
    }
    function pickAttachment() {
        const items = compose.attachmentItems()
        if (items.length === 0)
            return
        sink.forceActiveFocus()
        picker.show("remove", qsTr("Remove"), items)
    }
    // The ⋯ of the mouse's look: what the text look has as hints in its
    // bottom row and the card has no room for. Each row says its key.
    function showDraftMenu() {
        sink.forceActiveFocus()
        picker.show("draft", qsTr("Draft Menu"), [
            { id: "save", label: translator.plain(qsTr("_Save Draft")), detail: compose.keyOf("save"),
              enabled: session.canSaveDraft, depth: 0, section: false },
            { id: "discard", label: qsTr("Discard"), detail: compose.keyOf("discard"),
              enabled: true, depth: 0, section: false },
        ])
    }
    function picked(purpose, id) {
        if (purpose === "draft") {
            // Back to the text first: Discard asks, and its question takes
            // the keyboard from there.
            cw.toText()
            if (id === "save")
                session.saveNow()
            else if (id === "discard")
                session.discard()
            return
        }
        if (purpose === "from")
            session.fromIndex = parseInt(id)
        else if (purpose === "remove")
            session.removeAttachment(parseInt(id))
        cw.toText()
    }
    function attach() {
        if (!session.canAttach)
            return
        dialogs.active = true
        dialogs.item.attach()
    }
    function picture() {
        if (!session.canAttach)
            return
        dialogs.active = true
        dialogs.item.picture()
    }
    function showCcBcc() {
        session.showCcBcc()
        ccRow.take()
    }
    // comment.go visibilityToggle: the next of the issue's visibilities.
    function nextVisibility() {
        const v = session.visibilities
        if (v.length < 2)
            return
        let at = 0
        for (let i = 0; i < v.length; ++i) {
            if (v[i].visibility === session.visibility)
                at = i
        }
        session.visibility = v[(at + 1) % v.length].visibility
    }
    function format(id) {
        if (!cw.editor || !cw.editor.available || !cw.compose.applies(id))
            return
        const e = cw.editor.session
        switch (id) {
        case "bold": e.toggleBold(); break
        case "italic": e.toggleItalic(); break
        case "underline": e.toggleUnderline(); break
        case "bullets": e.toggleBulletList(); break
        case "numbers": e.toggleNumberedList(); break
        case "blockquote": e.toggleQuote(); break
        case "clear": e.clearFormatting(); break
        case "link": linkPrompt.show(); break
        }
    }

    // --- the keys ------------------------------------------------------------
    // One Shortcut per key, of the table's sections Compose and Formatting
    // (app/keytable.h); tst_keytable holds the two together.

    Shortcut { sequence: "Ctrl+Return"; enabled: cw.keysOn && !cw.overlay && cw.session.canSend; onActivated: cw.session.send() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: cw.keysOn && !cw.overlay && cw.session.canSend; onActivated: cw.session.send() }
    Shortcut { sequence: "Ctrl+S"; enabled: cw.keysOn && !cw.overlay && cw.session.canSaveDraft; onActivated: cw.session.saveNow() }
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: cw.keysOn && !cw.overlay && cw.session.canAttach; onActivated: cw.attach() }
    Shortcut { sequence: "Ctrl+Shift+P"; enabled: cw.keysOn && !cw.overlay && cw.session.canAttach; onActivated: cw.picture() }
    Shortcut { sequence: "Ctrl+Shift+R"; enabled: cw.keysOn && !cw.overlay && cw.session.canAttach; onActivated: cw.pickAttachment() }
    Shortcut { sequence: "Ctrl+Shift+N"; enabled: cw.keysOn && !cw.overlay && cw.session.visibilities.length > 1; onActivated: cw.nextVisibility() }
    Shortcut { sequence: "Ctrl+Shift+C"; enabled: cw.keysOn && !cw.overlay && !cw.session.comment; onActivated: cw.showCcBcc() }
    Shortcut { sequence: "Ctrl+Shift+F"; enabled: cw.keysOn && !cw.overlay && !cw.session.comment && !cw.inlinePane; onActivated: cw.pickFrom() }
    Shortcut { sequence: "Ctrl+Shift+T"; enabled: cw.keysOn && !cw.overlay && !cw.session.comment; onActivated: toRow.take() }
    Shortcut { sequence: "Ctrl+Shift+E"; enabled: cw.keysOn && !cw.overlay; onActivated: cw.toText() }
    Shortcut {
        sequence: "Ctrl+Shift+I"
        enabled: cw.keysOn && !cw.overlay && cw.session.hasQuote
        onActivated: cw.session.includeQuote = !cw.session.includeQuote
    }
    Shortcut {
        sequence: "Ctrl+Shift+Q"
        enabled: cw.keysOn && !cw.overlay && cw.session.hasQuote
        onActivated: cw.session.quoteCollapsed = !cw.session.quoteCollapsed
    }
    Shortcut { sequence: "Ctrl+Shift+D"; enabled: cw.keysOn && !cw.overlay; onActivated: cw.session.discard() }
    // The assistant's row and its rewrite (keytable composeAssistant …
    // rewritePresets).
    Shortcut { sequence: "Ctrl+Shift+W"; enabled: cw.keysOn && !cw.overlay && cw.assistShown; onActivated: cw.compose.assistantQuick() }
    Shortcut { sequence: "Ctrl+Shift+L"; enabled: cw.keysOn && !cw.overlay && cw.assistShown; onActivated: assistantRow.focusField("instruction") }
    Shortcut {
        sequence: "Ctrl+Shift+Return"
        enabled: cw.keysOn && !cw.overlay && cw.assistShown && (cw.rewrite.canApply === true || cw.assist.buttons === true)
        onActivated: cw.assistantReplace()
    }
    Shortcut {
        sequence: "Ctrl+Shift+Enter"
        enabled: cw.keysOn && !cw.overlay && cw.assistShown && (cw.rewrite.canApply === true || cw.assist.buttons === true)
        onActivated: cw.assistantReplace()
    }
    Shortcut { sequence: "Ctrl+Shift+B"; enabled: cw.keysOn && !cw.overlay && cw.rewrite.canApply === true; onActivated: cw.compose.rewriteApply(true) }
    Shortcut { sequence: "Ctrl+Shift+G"; enabled: cw.keysOn && !cw.overlay && cw.assist.buttons === true; onActivated: cw.compose.assistantRetry() }
    Shortcut { sequence: "Alt+1"; enabled: cw.keysOn && !cw.overlay && cw.rewrite.open === true; onActivated: cw.rewritePreset(0) }
    Shortcut { sequence: "Alt+2"; enabled: cw.keysOn && !cw.overlay && cw.rewrite.open === true; onActivated: cw.rewritePreset(1) }
    Shortcut { sequence: "Alt+3"; enabled: cw.keysOn && !cw.overlay && cw.rewrite.open === true; onActivated: cw.rewritePreset(2) }
    Shortcut { sequence: "Alt+4"; enabled: cw.keysOn && !cw.overlay && cw.rewrite.open === true; onActivated: cw.rewritePreset(3) }
    // The yes of the question of discarding (Enter cancels it).
    Shortcut { sequence: "Ctrl+Return"; enabled: cw.keysOn && cw.compose.questionDestructive; onActivated: cw.compose.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: cw.keysOn && cw.compose.questionDestructive; onActivated: cw.compose.confirmQuestion() }
    // The third answer of the question on closing.
    Shortcut { sequence: "Ctrl+D"; enabled: cw.keysOn && cw.compose.questionAlt !== ""; onActivated: cw.compose.altQuestion() }
    Shortcut { sequence: "F1"; enabled: cw.keysOn && !cw.compose.questionOpen && !picker.open; onActivated: help.open = !help.open }
    Shortcut { sequence: "Ctrl+/"; enabled: cw.keysOn && !cw.compose.questionOpen && !picker.open; onActivated: help.open = !help.open }
    // In the Board's pane Escape is its own only while something of it is
    // open; otherwise the main window's, which gives the keyboard back to
    // the board (Main.qml goBack).
    Shortcut { sequence: "Escape"; enabled: cw.keysOn && (!cw.inlinePane || cw.ownsEscape); onActivated: cw.goBack() }
    // A menu or a question on the window.
    Shortcut { sequence: "Down"; enabled: cw.keysOn && picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "Up"; enabled: cw.keysOn && picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "J"; enabled: cw.keysOn && picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "K"; enabled: cw.keysOn && picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "Return"; enabled: cw.keysOn && (cw.compose.questionOpen || picker.open); onActivated: cw.goOn() }
    Shortcut { sequence: "Enter"; enabled: cw.keysOn && (cw.compose.questionOpen || picker.open); onActivated: cw.goOn() }

    // Formatting acts on the text, while the text has the keyboard.
    readonly property bool inText: cw.keysOn && !cw.overlay && cw.editor !== null && cw.editor.editing
    Shortcut { sequence: "Ctrl+Shift+M"; enabled: cw.keysOn && !cw.overlay; onActivated: cw.formatting = !cw.formatting }
    Shortcut { sequence: "Ctrl+B"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("bold") }
    Shortcut { sequence: "Ctrl+I"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("italic") }
    Shortcut { sequence: "Ctrl+U"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("underline") }
    Shortcut { sequence: "Ctrl+Shift+8"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("bullets") }
    Shortcut { sequence: "Ctrl+Shift+7"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("numbers") }
    Shortcut { sequence: "Ctrl+Shift+9"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("blockquote") }
    Shortcut { sequence: "Ctrl+K"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("link") }
    Shortcut { sequence: "Ctrl+\\"; enabled: cw.keysOn && cw.inText; onActivated: cw.format("clear") }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: cw.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Where the keyboard rests while a menu or a question has the keys.
        Item {
            id: sink
            objectName: "composeSink"
        }

        ColumnLayout {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            // The window's pane fills it; the Board's is as tall as it is.
            height: cw.inlinePane ? implicitHeight : parent.height
            spacing: 0

            // The top line: what is being written, and the draft's state.
            // The Board's pane has its heading over it, and its status in
            // the foot (pane_layout.go buildInlineFooter).
            RowLayout {
                visible: !cw.inlinePane
                Layout.fillWidth: true
                Layout.preferredHeight: cw.px(44)
                Layout.leftMargin: cw.px(20)
                // The icons of the mouse's look stand in the corner.
                Layout.rightMargin: cw.mouseLook ? cw.px(8) : cw.px(20)
                spacing: cw.px(20)
                Txt {
                    objectName: "composeTitle"
                    text: cw.session.title
                    color: look.bright
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "composeStatus"
                    text: cw.session.status
                    color: look.dim
                    font.pixelSize: cw.px(11)
                    elide: Text.ElideRight
                    Layout.maximumWidth: column.width / 2
                }
                // The mouse's look: the menu of the draft and the sheet of
                // its keys, as icons without a frame in the corner.
                Row {
                    visible: cw.mouseLook
                    spacing: cw.px(2)
                    Layout.alignment: Qt.AlignVCenter
                    PushButton {
                        objectName: "composeMenuButton"
                        square: true
                        frameless: true
                        fontFamily: actionStyle.iconFamily
                        text: actionStyle.glyph("menu")
                        tip: qsTr("Draft Menu")
                        onClicked: cw.showDraftMenu()
                    }
                    PushButton {
                        objectName: "composeHelpButton"
                        square: true
                        frameless: true
                        fontFamily: actionStyle.iconFamily
                        text: actionStyle.glyph("composeHelp")
                        // Omarchy catalog (omarchy/po)
                        tip: qsTr("Shortcuts")
                        keys: cw.compose.keyOf("composeHelp")
                        onClicked: help.open = true
                    }
                }
            }
            Rule { visible: !cw.inlinePane; Layout.fillWidth: true; Layout.preferredHeight: 1 }

            // The header: rows with a rule between them.
            ColumnLayout {
                id: header
                Layout.fillWidth: true
                Layout.leftMargin: cw.edge
                Layout.rightMargin: cw.edge
                spacing: 0

                // A comment on an issue has no recipients.
                Txt {
                    visible: cw.session.comment
                    objectName: "commentSummary"
                    text: cw.session.commentSummary
                    color: look.dim
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    Layout.topMargin: cw.px(10)
                    Layout.bottomMargin: cw.px(10)
                }
                // comment.go visibilityToggle: a reply to the customer or an
                // internal note, on a service-desk issue only.
                Rule { visible: visibilityRow.visible; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                RowLayout {
                    id: visibilityRow
                    objectName: "visibilityRow"
                    visible: cw.session.comment && cw.session.visibilities.length > 1
                    Layout.fillWidth: true
                    Layout.topMargin: cw.px(8)
                    Layout.bottomMargin: cw.px(8)
                    spacing: cw.px(10)
                    Repeater {
                        model: visibilityRow.visible ? cw.session.visibilities : []
                        delegate: Pill {
                            required property var modelData
                            required property int index
                            objectName: "visibility" + index
                            readonly property bool chosen: modelData.visibility === cw.session.visibility
                            text: modelData.label
                            tint: chosen ? theme.accent : look.dim
                            filled: chosen
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: cw.session.visibility = parent.modelData.visibility
                            }
                        }
                    }
                    KeyHint {
                        action: "visibility"
                        // The two it switches between, in the language of
                        // the window ("Reply to Customer / Internal Note":
                        // names side by side, not a sentence).
                        tip: cw.session.visibilities.map(v => v.label).join(" / ")
                        keys: cw.compose.keyOf("visibility")
                        label: ""
                        onActivated: cw.nextVisibility()
                    }
                    Item { Layout.fillWidth: true }
                }
                RowLayout {
                    visible: !cw.session.comment
                    Layout.fillWidth: true
                    spacing: cw.px(16)
                    RecipientRow {
                        id: toRow
                        readonly property real labelNeed: Math.max(toMeasure.implicitWidth, ccMeasure.implicitWidth, bccMeasure.implicitWidth)
                        objectName: "toRow"
                        Layout.fillWidth: true
                        tokens: cw.session.to
                        session: cw.session
                        compose: cw.compose
                        overSuggestion: suggestionsHover.hovered
                        field: 0
                        label: qsTr("To")
                        labelWidth: cw.labelWidth
                        onLeaveForward: cw.session.ccVisible ? ccRow.take() : cw.session.bccVisible ? bccRow.take() : subject.forceActiveFocus()
                        onLeaveBack: cw.toText()
                    }
                    KeyHint {
                        action: "ccBcc"
                        visible: !cw.session.ccVisible || !cw.session.bccVisible
                        objectName: "ccBccHint"
                        keys: cw.compose.keyOf("ccBcc")
                        label: qsTr("Cc/Bcc")
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: cw.px(10)
                        onActivated: cw.showCcBcc()
                    }
                }
                Rule { visible: cw.session.ccVisible && !cw.session.comment; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                RecipientRow {
                    id: ccRow
                    objectName: "ccRow"
                    visible: cw.session.ccVisible && !cw.session.comment
                    Layout.fillWidth: true
                    tokens: cw.session.cc
                    session: cw.session
                    compose: cw.compose
                    overSuggestion: suggestionsHover.hovered
                    field: 1
                    label: qsTr("Cc")
                    labelWidth: cw.labelWidth
                    onLeaveForward: cw.session.bccVisible ? bccRow.take() : subject.forceActiveFocus()
                    onLeaveBack: toRow.take()
                }
                Rule { visible: cw.session.bccVisible && !cw.session.comment; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                RecipientRow {
                    id: bccRow
                    objectName: "bccRow"
                    visible: cw.session.bccVisible && !cw.session.comment
                    Layout.fillWidth: true
                    tokens: cw.session.bcc
                    session: cw.session
                    compose: cw.compose
                    overSuggestion: suggestionsHover.hovered
                    field: 2
                    label: qsTr("Bcc")
                    labelWidth: cw.labelWidth
                    onLeaveForward: subject.forceActiveFocus()
                    onLeaveBack: cw.session.ccVisible ? ccRow.take() : toRow.take()
                }
                Rule { visible: !cw.session.comment; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                Item {
                    visible: !cw.session.comment
                    Layout.fillWidth: true
                    Layout.preferredHeight: cw.px(38)
                    Txt {
                        id: subjectLabel
                        anchors.verticalCenter: parent.verticalCenter
                        width: cw.labelWidth
                        text: qsTr("Subject")
                        color: look.dim
                    }
                    TextInput {
                        id: subject
                        objectName: "subjectField"
                        anchors.left: subjectLabel.right
                        anchors.leftMargin: cw.px(12)
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        height: cw.px(24)
                        verticalAlignment: TextInput.AlignVCenter
                        color: look.bright
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        font: subjectLabel.font
                        clip: true
                        selectByMouse: true
                        activeFocusOnTab: true
                        text: cw.session.subject
                        onTextEdited: cw.session.subject = text
                        Keys.onPressed: function (event) {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ControlModifier)
                                    || event.key === Qt.Key_Tab) {
                                cw.toText()
                                event.accepted = true
                            } else if (event.key === Qt.Key_Backtab) {
                                if (cw.session.bccVisible)
                                    bccRow.take()
                                else if (cw.session.ccVisible)
                                    ccRow.take()
                                else
                                    toRow.take()
                                event.accepted = true
                            }
                        }
                    }
                }
            }
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

            // The text. The Board's is as tall as what is written in it,
            // within its bounds (editorHeight).
            Item {
                id: body
                Layout.fillWidth: true
                Layout.fillHeight: !cw.inlinePane
                Layout.minimumHeight: cw.inlinePane ? cw.editorHeight : cw.px(90)
                Layout.preferredHeight: cw.inlinePane ? cw.editorHeight : -1
                Loader {
                    id: editorLoader
                    objectName: "composeEditor"
                    anchors.fill: parent
                    anchors.leftMargin: cw.inlinePane ? 0 : cw.px(8)
                    anchors.rightMargin: cw.inlinePane ? 0 : cw.px(8)
                }
                Connections {
                    target: cw.editor
                    ignoreUnknownSignals: true
                    function onFilesDropped(urls) { cw.session.addAttachmentFiles(urls) }
                    // The view died and was made again: the session puts
                    // back what the editor last reported.
                    function onUnavailable() { cw.session.editorCrashed() }
                }
                Connections {
                    target: cw.editor ? cw.editor.session : null
                    ignoreUnknownSignals: true
                    function onPasteRequested(id, text) { cw.compose.pasted(cw.editor.session, id, text) }
                    function onPasteImageRequested() { cw.compose.pastedImage() }
                }
                Txt {
                    anchors.centerIn: parent
                    visible: !cw.compose.ownEditor && cw.editor !== null && !cw.editor.available
                    objectName: "noEditor"
                    // Omarchy catalog (omarchy/po)
                    text: qsTr("The editor is not available")
                    color: look.dim
                }
            }

            // The quoted message of a reply or a forward: a line that says
            // whose it is and whether it goes along, and the message under
            // it when unfolded.
            Rule { visible: cw.session.hasQuote; Layout.fillWidth: true; Layout.preferredHeight: 1 }
            RowLayout {
                visible: cw.session.hasQuote
                objectName: "quotedPanel"
                Layout.fillWidth: true
                Layout.preferredHeight: cw.px(34)
                Layout.leftMargin: cw.edge
                Layout.rightMargin: cw.edge
                spacing: cw.px(20)
                Txt {
                    objectName: "quoteHeading"
                    text: (cw.session.quoteCollapsed ? "▸  " : "▾  ") + cw.session.quoteHeading
                    color: cw.session.includeQuote ? theme.foreground : look.dim
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: cw.session.quoteCollapsed = !cw.session.quoteCollapsed
                    }
                }
                KeyHint {
                    action: cw.session.includeQuote ? "checked" : "unchecked"
                    tip: translator.plain(cw.session.includeLabel)
                    // As an icon the check's box and what it is about.
                    value: tip
                    checkable: true
                    checked: cw.session.includeQuote
                    objectName: "includeHint"
                    keys: cw.compose.keyOf("include")
                    label: (cw.session.includeQuote ? "[x] " : "[ ] ") + translator.plain(cw.session.includeLabel)
                    onActivated: cw.session.includeQuote = !cw.session.includeQuote
                }
            }
            Item {
                visible: cw.session.hasQuote && !cw.session.quoteCollapsed
                Layout.fillWidth: true
                // As tall as the message, up to 40 % of the window.
                readonly property real wanted: cw.quoted && cw.quoted.documentHeight > 0 ? cw.quoted.documentHeight : cw.px(120)
                Layout.preferredHeight: visible ? Math.round(Math.min(cw.height * 0.4, Math.max(cw.px(48), wanted))) : 0
                Loader {
                    id: quotedLoader
                    objectName: "quotedEditor"
                    anchors.fill: parent
                    anchors.leftMargin: cw.px(8)
                    anchors.rightMargin: cw.px(8)
                }
            }

            // The foot: the attachments, the formatting keys and the
            // actions. The text look has them as rows with a rule between
            // them; the mouse's look draws them on one card under the
            // editor, as the macOS client does.
            Rectangle {
                id: foot
                objectName: "composeCard"
                Layout.fillWidth: true
                Layout.leftMargin: cw.mouseLook && !cw.inlinePane ? cw.px(12) : 0
                Layout.rightMargin: cw.mouseLook && !cw.inlinePane ? cw.px(12) : 0
                Layout.topMargin: cw.mouseLook ? cw.px(6) : 0
                Layout.bottomMargin: cw.mouseLook && !cw.inlinePane ? cw.px(12) : 0
                Layout.preferredHeight: footerColumn.implicitHeight
                radius: theme.radius + cw.px(4)
                color: "transparent"
                border.width: cw.mouseLook ? 1 : 0
                border.color: look.line
                ColumnLayout {
                    id: footerColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    spacing: 0
                    // The attachments.
                    Rule { visible: attachments.count > 0 && !cw.mouseLook; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                    Flow {
                        visible: attachments.count > 0
                        objectName: "composeAttachments"
                        Layout.fillWidth: true
                        Layout.leftMargin: cw.footerInset
                        Layout.rightMargin: cw.footerInset
                        Layout.topMargin: cw.px(8)
                        Layout.bottomMargin: cw.px(8)
                        spacing: cw.px(8)
                        Repeater {
                            id: attachments
                            model: cw.session.attachments
                            delegate: Rectangle {
                                id: tile
                                required property int index
                                required property string name
                                required property string sizeText
                                objectName: "composeAttachment" + index
                                readonly property string text: name
                                width: Math.min(cw.px(260), column.width - cw.px(40))
                                height: cw.px(42)
                                radius: theme.radius
                                color: "transparent"
                                border.width: 1
                                border.color: look.line
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: cw.px(10)
                                    anchors.rightMargin: cw.px(10)
                                    spacing: cw.px(8)
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        Txt {
                                            text: tile.name
                                            color: theme.foreground
                                            elide: Text.ElideMiddle
                                            Layout.fillWidth: true
                                        }
                                        Txt {
                                            text: tile.sizeText
                                            color: look.dim
                                            font.pixelSize: cw.px(11)
                                        }
                                    }
                                    Txt {
                                        text: "×"
                                        color: look.dim
                                        MouseArea {
                                            anchors.fill: parent
                                            anchors.margins: -cw.px(8)
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: cw.session.removeAttachment(tile.index)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // The formatting keys, while asked for.
                    Rule { visible: cw.formatting && !cw.mouseLook; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                    Flow {
                        visible: cw.formatting
                        objectName: "formatKeys"
                        Layout.fillWidth: true
                        Layout.leftMargin: cw.footerInset
                        Layout.rightMargin: cw.footerInset
                        Layout.topMargin: cw.px(8)
                        Layout.bottomMargin: cw.px(8)
                        spacing: cw.px(22)
                        Repeater {
                            model: cw.formatting ? cw.compose.formatKeys() : []
                            delegate: KeyHint {
                                action: modelData.id
                                required property var modelData
                                keys: modelData.keys
                                label: modelData.label
                                onActivated: {
                                    cw.toText()
                                    cw.format(modelData.id)
                                }
                            }
                        }
                    }

                    // The assistant's row (write.go) and its rewrite
                    // (rewrite.go), while the one-shot requests of In App
                    // can run; never for a comment.
                    Rule { visible: assistantRow.visible && !cw.mouseLook; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                    ComposeAssistant {
                        id: assistantRow
                        objectName: "composeAssistant"
                        host: cw.compose
                        Layout.fillWidth: true
                        Layout.leftMargin: cw.footerInset
                        Layout.rightMargin: cw.footerInset
                    }

                    // The bottom: who it is from, and the keys.
                    Rule { visible: !cw.mouseLook; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                    // The Board's pane: the draft controller's line (saved,
                    // saving, why not) over its keys.
                    Txt {
                        objectName: "composeInlineStatus"
                        visible: cw.inlinePane && !cw.mouseLook && text !== ""
                        text: cw.session.status
                        color: look.dim
                        font.pixelSize: cw.px(11)
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        Layout.leftMargin: cw.edge
                        Layout.rightMargin: cw.edge
                        Layout.topMargin: cw.px(8)
                    }
                    Flow {
                        objectName: "composeKeys"
                        visible: !cw.mouseLook
                        Layout.fillWidth: true
                        Layout.leftMargin: cw.edge
                        Layout.rightMargin: cw.edge
                        Layout.topMargin: cw.px(9)
                        Layout.bottomMargin: cw.px(9)
                        spacing: cw.px(22)
                        KeyHint {
                            button: true
                            primary: true
                            action: "send"
                            objectName: "sendHint"
                            keys: cw.compose.keyOf("send")
                            label: translator.plain(qsTr("_Send"))
                            enabled_: cw.session.canSend
                            onActivated: cw.session.send()
                        }
                        KeyHint {
                            button: true
                            action: "save"
                            visible: cw.session.canSaveDraft
                            keys: cw.compose.keyOf("save")
                            label: translator.plain(qsTr("_Save Draft"))
                            onActivated: cw.session.saveNow()
                        }
                        KeyHint {
                            button: true
                            action: "attach"
                            visible: cw.session.canAttach
                            keys: cw.compose.keyOf("attach")
                            label: qsTr("Attach")
                            enabled_: cw.session.canAttach
                            onActivated: cw.attach()
                        }
                        KeyHint {
                            button: true
                            action: "formatting"
                            keys: cw.compose.keyOf("formatting")
                            label: qsTr("Formatting")
                            onActivated: cw.formatting = !cw.formatting
                        }
                        KeyHint {
                            button: true
                            action: "discard"
                            keys: cw.compose.keyOf("discard")
                            label: qsTr("Discard")
                            onActivated: cw.session.discard()
                        }
                        KeyHint {
                            visible: cw.fromLabel !== "" && !cw.session.comment && !cw.inlinePane
                            objectName: "fromHint"
                            action: "from"
                            keys: cw.fromChoosable ? cw.compose.keyOf("from") : qsTr("From")
                            label: cw.fromLabel
                            // As an icon: who it is from beside the icon.
                            tip: qsTr("From")
                            value: cw.fromLabel
                            clickable: cw.fromChoosable
                            onActivated: cw.pickFrom()
                        }
                        KeyHint {
                            action: "composeHelp"
                            // Omarchy catalog (omarchy/po)
                            label: qsTr("Shortcuts")
                            keys: cw.compose.keyOf("composeHelp")
                            onActivated: help.open = true
                        }
                    }
                    // The mouse's look: one row, as the macOS card's
                    // [Formatting] [Attach] [Image] … From [Send]. The
                    // icons have no frame until the pointer is on them;
                    // Send is the accent's, at the end.
                    RowLayout {
                        objectName: "composeActions"
                        visible: cw.mouseLook
                        Layout.fillWidth: true
                        Layout.margins: cw.px(8)
                        spacing: cw.px(4)
                        PushButton {
                            objectName: "formattingButton"
                            square: true
                            frameless: true
                            fontFamily: actionStyle.iconFamily
                            text: actionStyle.glyph("formatting")
                            tip: qsTr("Formatting")
                            keys: cw.compose.keyOf("formatting")
                            // A toggle: lit while its bar shows.
                            active: cw.formatting
                            Accessible.checkable: true
                            Accessible.checked: cw.formatting
                            onClicked: cw.formatting = !cw.formatting
                        }
                        PushButton {
                            objectName: "attachButton"
                            visible: cw.session.canAttach
                            square: true
                            frameless: true
                            fontFamily: actionStyle.iconFamily
                            text: actionStyle.glyph("attach")
                            tip: qsTr("Attach Files")
                            keys: cw.compose.keyOf("attach")
                            onClicked: cw.attach()
                        }
                        PushButton {
                            objectName: "pictureButton"
                            visible: cw.session.canAttach && cw.compose.applies("picture")
                            square: true
                            frameless: true
                            fontFamily: actionStyle.iconFamily
                            text: actionStyle.glyph("picture")
                            tip: qsTr("Insert Image")
                            keys: cw.compose.keyOf("picture")
                            onClicked: cw.picture()
                        }
                        Item { visible: !cw.inlinePane; Layout.fillWidth: true }
                        // The Board's pane: its status line and Discard
                        // before Send (pane_layout.go buildInlineFooter: Save
                        // Draft is its Ctrl+S).
                        Txt {
                            objectName: "composeInlineStatus"
                            visible: cw.inlinePane
                            text: cw.session.status
                            color: look.dim
                            font.pixelSize: cw.px(11)
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            Layout.leftMargin: cw.px(6)
                            Layout.alignment: Qt.AlignVCenter
                        }
                        PushButton {
                            objectName: "discardButton"
                            visible: cw.inlinePane
                            text: qsTr("Discard")
                            keys: cw.compose.keyOf("discard")
                            onClicked: cw.session.discard()
                        }
                        // Who it is from: a dim From and the address, a
                        // button with ▾ where a click chooses, plain text
                        // where there is nothing to choose. A comment has
                        // none.
                        Txt {
                            objectName: "fromCaption"
                            visible: cw.fromLabel !== "" && !cw.session.comment && !cw.inlinePane
                            text: qsTr("From")
                            color: look.dim
                            Layout.alignment: Qt.AlignVCenter
                        }
                        PushButton {
                            objectName: "fromButton"
                            visible: cw.fromChoosable && cw.fromLabel !== "" && !cw.session.comment && !cw.inlinePane
                            frameless: true
                            // Close to its From, as a value beside its name.
                            leftPadding: cw.px(6)
                            rightPadding: cw.px(8)
                            text: cw.fromLabel + "  ▾"
                            tip: qsTr("From")
                            keys: cw.compose.keyOf("from")
                            Layout.maximumWidth: cw.px(300)
                            onClicked: cw.pickFrom()
                        }
                        Txt {
                            objectName: "fromAddress"
                            visible: !cw.fromChoosable && cw.fromLabel !== "" && !cw.session.comment && !cw.inlinePane
                            text: cw.fromLabel
                            color: theme.foreground
                            elide: Text.ElideRight
                            Layout.maximumWidth: cw.px(300)
                            Layout.leftMargin: cw.px(6)
                            Layout.alignment: Qt.AlignVCenter
                        }
                        PushButton {
                            objectName: "sendButton"
                            Layout.leftMargin: cw.px(8)
                            square: true
                            primary: true
                            fontFamily: actionStyle.iconFamily
                            text: actionStyle.glyph("send")
                            tip: translator.plain(qsTr("_Send"))
                            keys: cw.compose.keyOf("send")
                            enabled: cw.session.canSend
                            onClicked: cw.session.send()
                        }
                    }
                }
            }
        }

        // The completion of the row being typed in, under that row.
        Rectangle {
            id: suggestions
            objectName: "suggestions"
            readonly property var row: cw.session.suggestionField === 2 ? bccRow : cw.session.suggestionField === 1 ? ccRow : toRow
            visible: cw.session.suggestionsVisible && !cw.overlay
            x: cw.edge + cw.labelWidth + cw.px(12)
            y: visible ? row.mapToItem(suggestions.parent, 0, row.height).y - cw.px(2) : 0
            width: Math.min(cw.px(520), parent.width - x - cw.edge)
            height: Math.min(suggestionRows.contentHeight, cw.px(28) * 8) + cw.px(8)
            radius: theme.radius
            color: look.raised
            border.width: 1
            border.color: look.line
            // The pointer is on the list: a row that loses the keyboard
            // then keeps what is typed (the press comes next).
            HoverHandler {
                id: suggestionsHover
                enabled: suggestions.visible
            }
            ListView {
                id: suggestionRows
                anchors.fill: parent
                anchors.margins: cw.px(4)
                model: cw.session.suggestions
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                currentIndex: cw.session.suggestionIndex
                highlightFollowsCurrentItem: false
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                delegate: Rectangle {
                    id: suggestion
                    required property int index
                    required property string name
                    required property string address
                    objectName: "suggestion" + index
                    readonly property string text: address
                    width: ListView.view ? ListView.view.width : 0
                    height: cw.px(28)
                    radius: theme.radius
                    color: index === cw.session.suggestionIndex ? look.selection : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: cw.px(10)
                        anchors.rightMargin: cw.px(10)
                        spacing: cw.px(12)
                        Txt {
                            visible: text !== ""
                            text: suggestion.name
                            color: look.bright
                            elide: Text.ElideRight
                            Layout.maximumWidth: suggestion.width * 0.45
                        }
                        Txt {
                            text: suggestion.address
                            color: theme.foreground
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: cw.session.acceptSuggestion(suggestion.index)
                    }
                }
            }
        }

        // Insert Link: where the link leads. An empty address takes the
        // link off the text.
        Item {
            id: linkPrompt
            property bool open: false
            anchors.fill: parent
            visible: open
            function show() {
                address.text = ""
                open = true
                address.forceActiveFocus()
            }
            function close() {
                open = false
                cw.toText()
            }
            function accept() {
                const to = address.text.trim()
                open = false
                cw.toText()
                if (to === "")
                    cw.editor.session.unlink()
                else
                    cw.editor.session.createLink(to)
            }
            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onClicked: linkPrompt.close()
                    onWheel: function (wheel) { wheel.accepted = true }
                }
            }
            Rectangle {
                objectName: "linkPrompt"
                anchors.centerIn: parent
                width: Math.min(parent.width - cw.px(48), cw.px(480))
                height: linkColumn.implicitHeight + cw.px(44)
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
                MouseArea { anchors.fill: parent }
                ColumnLayout {
                    id: linkColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: cw.px(22)
                    spacing: cw.px(12)
                    Txt {
                        text: qsTr("Insert Link")
                        color: look.bright
                        font.bold: true
                        Layout.fillWidth: true
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: cw.px(32)
                        radius: theme.radius
                        color: "transparent"
                        border.width: 1
                        border.color: theme.accent
                        TextInput {
                            id: address
                            objectName: "linkAddress"
                            anchors.fill: parent
                            anchors.leftMargin: cw.px(10)
                            anchors.rightMargin: cw.px(10)
                            verticalAlignment: TextInput.AlignVCenter
                            color: look.bright
                            selectionColor: look.selection
                            selectedTextColor: look.bright
                            clip: true
                            selectByMouse: true
                            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                            Keys.onReturnPressed: linkPrompt.accept()
                            Keys.onEnterPressed: linkPrompt.accept()
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: cw.px(24)
                        layoutDirection: Qt.RightToLeft
                        KeyHint {
                            button: true
                            primary: true
                            action: "insertLink"
                            keys: "Enter"
                            label: qsTr("Insert Link")
                            onActivated: linkPrompt.accept()
                        }
                        KeyHint {
                            button: true
                            action: "cancel"
                            keys: "Esc"
                            label: translator.plain(qsTr("_Cancel"))
                            onActivated: linkPrompt.close()
                        }
                    }
                }
            }
        }

        Toast {
            source: cw.compose
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            // Over the foot: the card of the mouse's look is higher.
            anchors.bottomMargin: cw.mouseLook ? foot.height + cw.px(24) : cw.px(52)
        }
        Picker {
            id: picker
            anchors.fill: parent
            onPicked: function (purpose, id, subject) { cw.picked(purpose, id) }
        }
        Question {
            source: cw.compose
            anchors.fill: parent
        }
        HelpSheet {
            id: help
            anchors.fill: parent
            sections: help.open ? cw.compose.helpSections() : []
        }
    }

    // The labels of the three rows are measured for one column of labels.
    Txt { id: toMeasure; visible: false; text: qsTr("To") }
    Txt { id: ccMeasure; visible: false; text: qsTr("Cc") }
    Txt { id: bccMeasure; visible: false; text: qsTr("Bcc") }

    Loader {
        id: dialogs
        active: false
        source: "AttachDialogs.qml"
        onLoaded: item.compose = cw.compose
    }
}
