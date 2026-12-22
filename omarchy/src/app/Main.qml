// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The main window: the three modes, and Mail as folders, the message list
// and the reading pane on one surface, driven by the keyboard. The window
// holds the layout and the keys; what a key does is the core's
// (src/core) through the objects main.cpp names: `mail`, `sidebar`,
// `list`, `messages`, `actions`, `reader`.
//
// Every text that comes from mail or from a server is drawn as plain text
// (qml/Txt.qml); the window's test fails on a text item that is not, and
// on a QML file that names another text format. The HTML of a message is
// only ever in the locked view (qml/HtmlBody.qml).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "qml"

ApplicationWindow {
    id: win
    width: 1440
    height: 900
    minimumWidth: 520
    minimumHeight: 420
    visible: true
    title: "Malachi Mail"
    color: theme.background
    // The desktop's monospace font, as Omarchy's own apps use it; Nerd Font
    // glyphs give the icons.
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    // Sizes are written for the desktop's default text size and follow it.
    function px(size) { return Math.round(size * look.scale) }

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    // The columns of Mail follow the window: at the default size the
    // sidebar and the list have their full widths, in a narrower window
    // both give way so that the message keeps at least a third of it. A
    // window too narrow for three columns shows one of them at a time:
    // Enter goes on from the folders to the list to the message, Escape
    // goes back.
    readonly property bool narrow: width < px(900)
    property string pane: "list" // narrow: "folders", "list" or "reader"
    // The dividers between them drag (PaneDivider.qml): a width the user
    // gave is kept (Omarchy-only settings pane-sidebar-width and
    // pane-list-width, 0 while never dragged), held within the window so
    // that the message keeps readingMinWidth; a double click goes back to
    // the width that follows the window.
    property int sidebarDragged: settings.value("pane-sidebar-width") || 0
    property int listDragged: settings.value("pane-list-width") || 0
    readonly property int readingMinWidth: px(320)
    // What the folders and the list may take: the window less the dividers
    // and the Assistant's panel at its own width. A panel that hides the
    // folders (sidebarHeld) has another width (panelShownWidth); the list
    // is still measured as beside the folders, so it keeps its width.
    readonly property int columnsRoom: width - 2 - (panelOpen && !narrow ? panelWidth + 1 : 0)
    readonly property int sidebarMin: px(140)
    readonly property int sidebarMax: Math.max(sidebarMin, Math.min(px(480), columnsRoom - listMin - readingMinWidth))
    readonly property int listMin: px(240)
    readonly property int listMax: Math.max(listMin, columnsRoom - sidebarWidth - readingMinWidth)
    readonly property int sidebarWidth: sidebarDragged > 0
                                        ? Math.max(sidebarMin, Math.min(sidebarMax, sidebarDragged))
                                        : Math.round(Math.min(px(250), width * 0.20))
    readonly property int listWidth: listDragged > 0
                                     ? Math.max(listMin, Math.min(listMax, listDragged))
                                     : Math.round(Math.min(px(440), width * 0.34))
    // The Assistant's panel (In App, AssistantPanel.qml) on the right of
    // Mail: unfolded by its toggle (Alt+A), the ✦ action, or a run from a
    // menu; there while In App is chosen and the Assistant shows. A narrow
    // window shows it alone, as one more column; Escape folds it there.
    property bool assistantOpen: false
    readonly property bool panelOpen: assistantOpen && assistant.panel.shown === true && mailMode && !welcome
    // The one panel beside the Calendar (GTK's calendar_assistant.go and
    // calendar_assistant_move.go): ✦ in the Calendar's header borrows it
    // from Mail, with its transcript; leaving the Calendar gives it back,
    // open there when it was open in the Calendar.
    property bool assistantBorrowed: false
    readonly property bool calendarPanelOpen: assistantOpen && assistantBorrowed && assistant.panel.shown === true
                                              && calendarMode
    readonly property bool assistantShown: panelOpen || calendarPanelOpen
    readonly property bool panelFull: assistantShown && narrow
    onCalendarModeChanged: if (!calendarMode) assistantBorrowed = false
    readonly property int panelWidth: Math.round(Math.max(px(280), Math.min(px(480), width * 0.28)))
    // The open panel beside Mail hides the folders (the rule of
    // ui/internal/assistant PanelSidebar): the list moves to the window's
    // edge at the width it had, and the message and the panel share what
    // it leaves, half each, until the divider between them is dragged (the
    // width is kept, Omarchy-only pane-assistant-width, 0 while never
    // dragged; a double click goes back to the half). The message keeps
    // readingMinWidth. Closing the panel brings the folders back. Not in a
    // narrow window, where the panel is a column alone, and not beside the
    // Calendar, where the panel has its own width.
    readonly property bool sidebarHeld: panelOpen && !narrow
    property int panelDragged: settings.value("pane-assistant-width") || 0
    readonly property int panelMin: px(280)
    // What the list leaves the message and the panel: the window less the
    // list and the two dividers.
    readonly property int panelRoom: width - listWidth - 2
    readonly property int panelMax: Math.max(panelMin, panelRoom - readingMinWidth)
    readonly property int panelShownWidth: !sidebarHeld
                                           ? panelWidth
                                           : Math.max(panelMin, Math.min(panelMax, panelDragged > 0 ? panelDragged : Math.floor(panelRoom / 2)))

    readonly property bool mailMode: windowState.mode === 0
    readonly property bool boardMode: windowState.mode === 1
    readonly property bool calendarMode: windowState.mode === 2
    // Tasks in the bar: the Calendar's page showing its Tasks view.
    readonly property bool tasksMode: calendarMode && calendar.state.page === "tasks"
    function showTasks() {
        windowState.setMode(2)
        calendar.action("tasksShow")
    }
    function showCalendar() {
        windowState.setMode(2)
        calendar.action("tasksHide")
    }
    // The mode as Print names it (printbridge.h).
    readonly property string printMode: mailMode ? "mail" : calendarMode ? "calendar" : "board"
    // No account at all: the window welcomes, and Enter adds one.
    readonly property bool welcome: mailbox.emptyReason === "noAccounts"
    readonly property bool bannerShown: banners.banner.kind !== undefined
    // Something lies over the window and has the keys.
    readonly property bool overlay: mail.questionOpen || calendarQuestion.open || picker.open || help.open || actionStyle.asking
                                    || addContact.open
    // The typing gate (typing_gate.go): while a text field has the
    // keyboard, a letter is text, and no single key acts on mail. The
    // Board's reply pane is one too, its editor included (a browser view,
    // no text field of Qt).
    readonly property bool typing: mail.takesTyping(win.activeFocusItem) || (boardMode && boardPage.composing)
    readonly property bool free: !typing && !overlay
    readonly property bool keys: mailMode && free
    // The quick-reply field has the keyboard: its keys act.
    readonly property bool quick: mailMode && !overlay && reading.quickEditing
    // A field of the Board's detail has the keyboard (the suggested
    // reply's pane, Suggest Reply's): Escape gives the keyboard back to the
    // board. The pane's own keys (Ctrl+Enter, Ctrl+S…) are its own
    // (ComposePane.qml).
    readonly property bool boardEditing: boardMode && !overlay && boardPage.editing

    // Closing the main window ends the application: every compose window
    // is asked first, and one with unsaved text asks back and keeps it.
    onClosing: function (close) { close.accepted = mail.requestClose() }

    // A message is fetched, and counts as read, only while it is on show.
    // The question of the first start (actions as text or as icons) comes
    // once the window has something to show: the folders, the welcome
    // page of a window without accounts, or why there is no daemon; at the
    // latest after 5 s. actionStyle asks only when nothing was chosen yet
    // and the run may ask (not in tests, not in a picture).
    readonly property bool settled: mailbox.loaded || win.welcome || connection.status === "unavailable"
                                    || connection.status === "mismatch"
    onSettledChanged: if (settled) actionStyle.offer()
    Component.onCompleted: if (settled) actionStyle.offer()
    Timer { running: true; interval: 5000; onTriggered: actionStyle.offer() }

    Binding { target: mail; property: "readerVisible"; value: !win.panelFull && (!win.narrow || win.pane === "reader") }
    // New mail in the folder on show is not notified while the window is
    // the active one.
    Binding { target: mail; property: "windowActive"; value: win.active }
    Connections {
        target: mail
        // Closing waited for a quick reply on its way; it is over.
        function onCloseWanted() { win.close() }
        function onReaderPageChanged() {
            if (mail.readerPage !== "message" && win.pane === "reader")
                win.pane = "list"
        }
        // A click on a notification brings the window forward (Wayland's
        // compositor decides whether it takes the keyboard).
        function onPresentWanted() {
            win.show()
            win.raise()
            win.requestActivate()
            if (win.narrow)
                win.pane = "reader"
        }
        // Show Mail of the Contacts window: Mail with the search of the
        // contact's address over every account (MailApp set it on the
        // list), the field showing it.
        // The hint of drafts an assistant left showed a Drafts folder.
        function onDraftsFolderShown() {
            windowState.setMode(0)
            if (win.narrow)
                win.pane = "list"
        }
        function onMailSearchWanted(query) {
            windowState.setMode(0)
            messageList.searchField.text = list.searchText
            messageList.startSearch()
        }
        // A question takes the keyboard from a field.
        function onQuestionChanged() {
            if (mail.questionOpen)
                sink.forceActiveFocus()
        }
    }
    // The Assistant's panel (assistantbridge.h): a run from a menu brings
    // the window forward in Mail with the panel unfolded (reveal), and the
    // question field takes the keyboard when the run waits for words.
    Connections {
        target: assistant
        function onPanelRevealRequested() {
            windowState.setMode(0)
            win.assistantOpen = true
            win.show()
            win.raise()
            win.requestActivate()
        }
        function onPanelFocusRequested() {
            win.assistantOpen = true
            Qt.callLater(assistantPanel.takeKeyboard)
        }
        function onPanelChanged() {
            if (assistant.panel.shown !== true && win.assistantOpen) {
                win.assistantOpen = false
                if (assistantPanel.editing)
                    sink.forceActiveFocus()
            }
        }
        // The event detail's Ask about This Event: the panel in the
        // Calendar, the question in its field with the keyboard there
        // (askAboutEvent).
        function onPanelAskRequested(text) {
            if (win.showCalendarAssistant())
                assistantPanel.setQuestion(text)
        }
        // A card of the panel opens the Calendar on its event: the panel,
        // open, goes with it (openCalendarRef).
        function onCalendarFollowRequested() {
            if (win.assistantOpen && assistant.panel.shown === true)
                win.assistantBorrowed = true
        }
    }
    // ✦ in the Calendar's header (revealCalendarAssistant): the panel
    // borrowed and shown, or folded when it shows already.
    function revealCalendarAssistant() {
        if (win.calendarPanelOpen) {
            win.assistantOpen = false
            if (assistantPanel.editing)
                sink.forceActiveFocus()
        } else {
            win.showCalendarAssistant()
        }
    }
    // The panel beside the Calendar with the keyboard in its field
    // (showCalendarAssistant); false while it may not show.
    function showCalendarAssistant() {
        if (assistant.panel.shown !== true || !win.calendarMode)
            return false
        win.assistantBorrowed = true
        win.assistantOpen = true
        Qt.callLater(assistantPanel.takeKeyboard)
        return true
    }
    // The toggle (GTK's assistant_panel_button, Alt+A): unfolded, the
    // field has the keyboard; folded, the keyboard goes back to the window.
    // In the Calendar it is ✦ of the Calendar's header.
    function toggleAssistantPanel() {
        if (win.calendarMode) {
            win.revealCalendarAssistant()
            return
        }
        if (win.panelOpen) {
            win.assistantOpen = false
            if (assistantPanel.editing)
                sink.forceActiveFocus()
        } else if (assistant.panel.shown === true) {
            win.assistantOpen = true
            Qt.callLater(assistantPanel.takeKeyboard)
        }
    }
    // The mail rules' questions of this window (rulesbridge.h): Apply
    // Rules… (rules_menus.go asks it over the main window). A question
    // withdrawn is the rules' only when the rules asked the one shown.
    Connections {
        target: rules
        function onQuestion(question) {
            if (question.owner !== "main")
                return
            calendarQuestion.show(question, rules)
            sink.forceActiveFocus()
        }
        function onQuestionClosed(id) {
            if (calendarQuestion.target === rules)
                calendarQuestion.withdraw(id)
        }
    }
    // Bulk mail's questions of this window (bulkbridge.h): Unsubscribe's
    // confirmation and the dialog after an unverified request, Enter their
    // default (GTK's suggested answer), Escape Cancel.
    Connections {
        target: bulkmail
        function onQuestion(question) {
            if (question.owner !== "main")
                return
            calendarQuestion.show(question, bulkmail)
            sink.forceActiveFocus()
        }
    }
    // n (bulk.go's button, which has no key there): Unsubscribe or Leave
    // List of the message on show; in a conversation, of the newest member
    // that offers it. Nothing happens without the question.
    function unsubscribe() {
        if (mail.readerPage !== "message")
            return
        if (!reading.conversationShown) {
            bulkmail.unsubscribe(reader.bulk, "main")
            return
        }
        const refs = conversation.bulkRefs()
        for (let i = 0; i < refs.length; ++i) {
            if ((bulkmail.strip(refs[i]).action || "") !== "") {
                bulkmail.unsubscribe(refs[i], "main")
                return
            }
        }
    }
    // The Calendar (calendarbridge.h): its questions (over the editor when
    // they are the editor's), the "+N more" menu that Escape or leaving
    // closes, the editor brought up, and Show Invitation in Mail, which
    // MailApp reveals in Mail.
    Connections {
        target: calendar
        function onQuestion(question) {
            // Preferences → Calendar's: over the Preferences window.
            if (question.owner === "prefs")
                return
            if (question.owner === "editor" && calendarEditor.item) {
                calendarEditor.item.ask(question)
                return
            }
            if (question.owner === "taskEditor" && taskEditor.item) {
                taskEditor.item.ask(question)
                return
            }
            calendarQuestion.show(question)
            sink.forceActiveFocus()
        }
        function onQuestionClosed(id) {
            if (calendarQuestion.target === calendar)
                calendarQuestion.withdraw(id)
            if (calendarEditor.item)
                calendarEditor.item.withdraw(id)
            if (taskEditor.item)
                taskEditor.item.withdraw(id)
        }
        function onClosePopover() {
            if (picker.open && picker.purpose === "calendarMore")
                picker.close()
        }
        function onEditorRaised() {
            if (calendarEditor.item)
                calendarEditor.item.bringUp()
        }
        function onCaldavRaised() {
            if (caldavWizard.item)
                caldavWizard.item.bringUp()
        }
        function onShowInvitation(accountId, messageId) {
            windowState.setMode(0)
        }
        function onTaskEditorRaised() {
            if (taskEditor.item)
                taskEditor.item.bringUp()
        }
        // A task's Show in Mail: as Show Invitation in Mail.
        function onShowTaskMessage(accountId, messageId) {
            windowState.setMode(0)
        }
        // An invitation card's Show in Calendar (from the reading pane or
        // a message window): the main window up in Calendar mode; turning
        // to it sends the page's enter, and a window already there sends
        // it again (Window.showInCalendar).
        function onShowInCalendar() {
            win.show()
            win.raise()
            win.requestActivate()
            if (windowState.mode === 2)
                calendar.action("enter")
            else
                windowState.setMode(2)
        }
    }
    // The Board's menus (the case's context menu, Move To, Remind…) in the
    // picker, and Show in Mail, which MailApp reveals in Mail.
    Connections {
        target: board
        function onMenu(menu) {
            const items = []
            for (let i = 0; i < menu.items.length; i++) {
                const it = menu.items[i]
                items.push({ id: it.id, label: (it.checked ? "● " : "") + it.label, detail: it.detail || "",
                             enabled: it.enabled, section: it.section, depth: 0 })
            }
            win.boardMenuCase = menu.id
            sink.forceActiveFocus()
            picker.show(menu.kind === "state" ? "boardState" : menu.kind === "remind" ? "boardRemind" : "boardMenu",
                        menu.title, items)
        }
        function onShowInMail(accountId, messageId, folderId, threadId) {
            windowState.setMode(0)
        }
    }
    // So does the question of the first start: Enter and Esc are its own,
    // not the search's or the quick reply's under it (Esc does nothing
    // there: the question must be answered).
    Connections {
        target: actionStyle
        function onAskingChanged() {
            if (actionStyle.asking)
                sink.forceActiveFocus()
        }
    }

    function goBack() {
        if (actionStyle.asking)
            return // the question of the first start has no Escape: it must be answered
        else if (addContact.open)
            addContact.cancel()
        else if (help.open)
            help.open = false
        else if (mail.questionOpen)
            mail.cancelQuestion()
        else if (calendarQuestion.open)
            calendarQuestion.cancel()
        else if (picker.open)
            picker.close()
        else if (reading.quickEditing)
            sink.forceActiveFocus() // the text stays with its message
        else if (win.boardEditing)
            sink.forceActiveFocus() // the reply stays with its case (board.EscapeFor)
        else if (win.typing) {
            mail.closeSearch()
            sink.forceActiveFocus()
        } else if (win.calendarMode && win.panelFull)
            win.assistantOpen = false
        else if (win.calendarMode)
            calendarPage.pressEscape()
        else if (win.boardMode)
            boardPage.pressEscape()
        else if (!win.mailMode)
            return
        else if (list.selectedCount > 1)
            list.clearSelection()
        else if (win.panelFull)
            win.assistantOpen = false
        else if (win.narrow && win.pane === "reader")
            win.pane = "list"
        else if (list.searchActive)
            mail.closeSearch()
        else if (win.narrow && win.pane === "list")
            win.pane = "folders"
        else if (mail.toastText !== "")
            mail.dismissToast()
    }
    function goOn() {
        // Enter gives a question its default answer: Cancel for each of
        // the main window's (GTK's ConfirmDestructive, the link's dialog).
        if (actionStyle.asking)
            styleQuestion.accept()
        else if (addContact.open)
            addContact.confirm() // Add (contacts_chips.go: Enter in a field)
        else if (mail.questionOpen && mail.questionDestructive)
            mail.cancelQuestion()
        else if (mail.questionOpen)
            mail.confirmQuestion()
        else if (calendarQuestion.open)
            calendarQuestion.accept()
        else if (picker.open)
            picker.accept()
        else if (!help.open && win.calendarMode)
            calendarPage.pressEnter()
        else if (!help.open && win.boardMode)
            boardPage.pressEnter()
        else if (!help.open && win.mailMode && win.welcome)
            mail.addAccount()
        else if (!help.open && win.mailMode && (!win.narrow || win.pane !== "folders")
                 && mail.openSelection(!win.narrow || win.pane === "reader"))
            return // a draft or a message opened in its window, a thread folded
        else if (!help.open && win.mailMode && win.narrow) {
            if (win.pane === "folders")
                win.pane = "list"
            else if (win.pane === "list" && list.selectedCount === 1)
                win.pane = "reader"
        }
    }

    function openMessageMenu() {
        if (list.selectedCount > 0)
            picker.show("message", list.selectedCount === 1 ? qsTr("Message") : list.selectedText, mail.messageMenu())
    }
    // Change Status (issue_card.go): the menu of the issue on show, its
    // rows once the site answered (issues.menuItems of this opening).
    function openTransitions() {
        if (mail.openTransitions())
            picker.show("transition", issues.menuTitle, issues.menuItems, issues.menuGeneration)
    }
    Connections {
        target: conversation
        function onAttachmentMenuRequested(handle, title) { win.openAttachmentMenuOf(handle, title) }
    }
    // A picture a message of this window shows inline (the reader's or a
    // conversation card's): the menu of its part, Save As… among it.
    Connections {
        target: mail
        function onImageMenuShown(url) {
            const handle = mail.imageHandle(url)
            if (handle !== "")
                win.openAttachmentMenuOf(handle, reader.handleFileName(handle))
        }
    }
    Connections {
        target: issues
        function onMenuChanged() {
            if (picker.open && picker.purpose === "transition" && picker.subject === issues.menuGeneration)
                picker.replace(issues.menuItems)
        }
    }
    Connections {
        target: picker
        // A late answer of a menu that closed is dropped.
        function onOpenChanged() {
            if (!picker.open && picker.purpose === "transition")
                issues.closeMenu()
        }
    }
    function openMovePicker() {
        if (actions.canMove)
            picker.show("move", qsTr("Move To"), mail.moveTargets())
    }
    function openQuickModes() {
        const modes = mail.quickModeItems()
        if (modes.length < 2)
            return
        sink.forceActiveFocus()
        picker.show("quickMode", qsTr("Reply"), modes)
    }
    function openAccountStates() {
        banners.refresh()
        // Omarchy catalog (omarchy/po)
        picker.show("accountState", qsTr("Accounts"), mail.accountStateItems())
    }
    function openFolderMenu(row) {
        if (row >= 0)
            picker.show("sidebar", mail.sidebarMenuTitle(row), mail.sidebarMenu(row), row)
    }
    // The menu of one attachment (its secondary button, its ▾): View for
    // an attached message, Open in the default application, Save As…. The
    // handle names that attachment
    // of the message on show, and nothing once another is shown.
    property string attachmentMenuHandle: ""
    // The case a menu of the Board was opened on (board.menu's id).
    property string boardMenuCase: ""
    function openAttachmentMenu(index) {
        const row = reader.attachments[index]
        win.openAttachmentMenuOf(mail.attachmentHandle(index), row ? row.name : "")
    }
    // The same menu for any handle: a conversation card's chip
    // (conversation.attachmentHandle) as well.
    function openAttachmentMenuOf(handle, title) {
        const items = reader.attachmentMenu(handle, true)
        if (handle === "" || items.length === 0)
            return
        win.attachmentMenuHandle = handle
        picker.show("attachment", title, win.withAskItem(items, handle))
    }
    // An attachment's menu with "Ask the Assistant…" while the Assistant
    // shows (window/assistant.go bindAskItem), enabled while the file can
    // be handed over (with In App: while the panel can run, for a part it
    // reads); the handler is looked up again for the next time.
    function withAskItem(items, handle) {
        if (assistant.state.shown !== true)
            return items
        assistant.action("refresh")
        return items.concat([{ id: "ask", label: assistant.state.askFile, enabled: mail.canAskAssistant(handle),
                               depth: 0, section: true }])
    }
    // The ✦ Assistant menu on the selection (assistantbridge.h): its rows
    // are the Go side's, a pick goes back through mail.runAssistant. With
    // In App the ✦ unfolds the panel instead (assistant.ButtonOpensPanel).
    function openAssistantMenu() {
        if (assistant.state.shown !== true)
            return
        if (assistant.state.opensPanel === true) {
            win.assistantOpen = true
            Qt.callLater(assistantPanel.takeKeyboard)
            return
        }
        const menu = mail.assistantMenu()
        if (menu.items && menu.items.length > 0)
            picker.show("assistant", menu.title, menu.items)
    }
    // An address of the message's header (addresses.go chip): its menu,
    // Copy Address, New Message and the contacts item (contacts_chips.go:
    // Show Contact, or Add to Contacts… over this window). The address it
    // is for while the picker shows it.
    property var addressMenuFor: ({})
    function openAddressMenu(name, address, full) {
        if (address === "")
            return
        win.addressMenuFor = { name: name, address: address }
        picker.show("address", full !== "" ? full : address, mail.addressMenu(reader.messageId, address))
    }
    // @: the header's addresses, one picked first (its menu then).
    property var addressRows: []
    function openAddresses() {
        if (mail.readerPage !== "message" || reading.conversationShown)
            return
        win.addressRows = reading.addressItems()
        picker.show("addresses", qsTr("Addresses of the message"), win.addressRows)
    }
    // The lookup answered while the menu shows: its contacts item follows.
    Connections {
        target: contacts
        function onChipsChanged() {
            if (picker.open && picker.purpose === "address")
                picker.replace(mail.addressMenu(reader.messageId, win.addressMenuFor.address || ""))
        }
        // Contact added of the sheet over this window.
        function onChipToast(owner, text) {
            if (owner === "main")
                mail.showToast(text)
        }
    }
    // One attachment is acted on at once; of several, one is picked first.
    function withAttachment(purpose) {
        const items = mail.attachmentItems()
        if (mail.readerPage !== "message" || items.length === 0)
            return
        if (items.length === 1) {
            if (items[0].enabled)
                win.picked(purpose, items[0].id, -1)
            return
        }
        picker.show(purpose, reader.attachmentSummary, items)
    }
    function picked(purpose, id, subject) {
        // The calendar of a card of events the assistant proposed: the
        // card's proposal is in the purpose.
        if (purpose.startsWith("assistantTaskList:")) {
            assistant.action("panelTaskList", { id: purpose.substring("assistantTaskList:".length), list: id })
            return
        }
        if (purpose.startsWith("assistantCalendar:")) {
            assistant.action("panelEventCalendar", { id: purpose.substring("assistantCalendar:".length), calendar: id })
            return
        }
        switch (purpose) {
        case "addresses": {
            const row = win.addressRows[parseInt(id)]
            if (row)
                win.openAddressMenu(row.name, row.address, row.label)
            break
        }
        case "address": {
            const say = mail.runAddressItem(id, reader.accountId, reader.messageId, win.addressMenuFor.name || "",
                                            win.addressMenuFor.address || "", "main")
            if (say !== "")
                mail.showToast(say)
            break
        }
        case "message":
            if (id === "moveTo")
                win.openMovePicker()
            else if (id === "changeStatus")
                win.openTransitions()
            else
                mail.runMessageItem(id)
            break
        case "move":
            actions.moveTo(id)
            break
        case "transition":
            issues.pick(id)
            break
        case "sidebar":
            mail.runSidebarItem(subject, id)
            break
        case "open":
            // o: the quick look, as a click on the tile (an attached
            // message's window for an attached message).
            if (reader.isAttachedMessage(id))
                mail.viewAttachedMessage(id)
            else
                reader.previewHandle(id)
            break
        case "attachment":
            if (id === "view")
                mail.viewAttachedMessage(win.attachmentMenuHandle)
            else if (id === "open")
                reader.openHandle(win.attachmentMenuHandle)
            else if (id === "save")
                win.saveOne(win.attachmentMenuHandle)
            else if (id === "ask")
                mail.askAssistantAttachment(win.attachmentMenuHandle)
            break
        case "assistant":
            mail.runAssistant(id)
            break
        case "accountState":
            mail.runAccountState(id)
            break
        case "quickMode":
            if (id === "forward") {
                quickReply.forward()
                break
            }
            quickReply.setMode(parseInt(id))
            reading.focusQuickReply()
            break
        case "save":
            win.saveOne(id)
            break
        case "calendarAdd":
            // Add CalDAV Calendar… is the CalDAV sheet of the GTK client
            // (calendar_caldav.go, CalDAVWizardWindow.qml); Sync Microsoft
            // Calendar is Preferences → Accounts.
            if (id === "caldav")
                calendar.action("caldavOpen")
            else
                mail.openPreferences("accounts")
            break
        case "calendarMore":
            calendar.action("open", { key: id })
            break
        case "taskMenu": {
            // "action:task" (CalendarPage.openTaskMenu).
            const at = id.indexOf(":")
            if (at > 0)
                calendar.action(id.substring(0, at), { task: id.substring(at + 1) })
            break
        }
        case "boardMenu":
            // The case's context menu: each item is the action itself
            // (stateMenu and remindMenu open the next menu).
            board.action(id, { id: win.boardMenuCase })
            break
        case "boardState":
            board.action("setState", { id: win.boardMenuCase, state: id })
            break
        case "boardRemind":
            if (id === "none")
                board.action("remind", { id: win.boardMenuCase, none: true })
            else
                board.action("remind", { id: win.boardMenuCase, at: parseInt(id.substring("at:".length)) })
            break
        case "boardAccount":
            // BoardPage.pickAccount's ids: "account:" and the account's id.
            board.action("setAccount", { account: id.substring("account:".length) })
            break
        }
    }
    function saveOne(handle) {
        if (handle === "")
            return
        dialogs.active = true
        dialogs.item.saveOne(handle)
    }
    function saveAll() {
        if (!reader.saveAllVisible || !reader.saveAllEnabled)
            return
        dialogs.active = true
        dialogs.item.saveAll(mail.saveAllHandle())
    }

    // --- the keys ----------------------------------------------------------
    // One Shortcut per key, so that `omarchy agent look app --keys` can
    // press each. The keys are those of the table (app/keytable.h), which
    // the sheet under "?" is made of; tst_keytable holds the two together. Single keys act on mail only in Mail, with nothing over
    // the window and no text field holding the keyboard (win.keys).

    // Moving.
    Shortcut { sequence: "J"; enabled: win.keys; onActivated: mail.moveCursor(1) }
    Shortcut { sequence: "Down"; enabled: win.keys; onActivated: mail.moveCursor(1) }
    Shortcut { sequence: "K"; enabled: win.keys; onActivated: mail.moveCursor(-1) }
    Shortcut { sequence: "Up"; enabled: win.keys; onActivated: mail.moveCursor(-1) }
    Shortcut { sequence: "Shift+Down"; enabled: win.keys; onActivated: mail.extendCursor(1) }
    Shortcut { sequence: "Shift+Up"; enabled: win.keys; onActivated: mail.extendCursor(-1) }
    Shortcut { sequence: "X"; enabled: win.keys; onActivated: mail.toggleCursor() }
    Shortcut { sequence: "Ctrl+A"; enabled: win.keys; onActivated: list.selectAll() }
    Shortcut { sequence: "Right"; enabled: win.keys; onActivated: mail.expandCursor() }
    Shortcut { sequence: "L"; enabled: win.keys; onActivated: mail.expandCursor() }
    Shortcut { sequence: "Left"; enabled: win.keys; onActivated: mail.collapseCursor() }
    Shortcut { sequence: "H"; enabled: win.keys; onActivated: mail.collapseCursor() }
    // The folders of the sidebar, across accounts.
    Shortcut { sequence: "Shift+J"; enabled: win.keys; onActivated: sidebar.selectNext() }
    Shortcut { sequence: "Alt+Down"; enabled: win.keys; onActivated: sidebar.selectNext() }
    Shortcut { sequence: "Shift+K"; enabled: win.keys; onActivated: sidebar.selectPrevious() }
    Shortcut { sequence: "Alt+Up"; enabled: win.keys; onActivated: sidebar.selectPrevious() }
    Shortcut { sequence: "Space"; enabled: win.keys; onActivated: reading.scrollPage(1) }
    Shortcut { sequence: "Shift+Space"; enabled: win.keys; onActivated: reading.scrollPage(-1) }

    // The selected messages (MessageAccels of the GTK client, and what its
    // toolbar and menus do there).
    Shortcut { sequence: "A"; enabled: win.keys; onActivated: actions.archive() }
    Shortcut { sequence: "Delete"; enabled: win.keys; onActivated: actions.trash() }
    Shortcut { sequence: "D"; enabled: win.keys; onActivated: actions.trash() }
    Shortcut { sequence: "#"; enabled: win.keys; onActivated: actions.trash() }
    Shortcut { sequence: "!"; enabled: win.keys; onActivated: actions.junk() }
    Shortcut { sequence: "U"; enabled: win.keys; onActivated: actions.markUnread() }
    Shortcut { sequence: "Shift+U"; enabled: win.keys; onActivated: actions.markRead() }
    Shortcut { sequence: "S"; enabled: win.keys; onActivated: actions.toggleFlag() }
    Shortcut { sequence: "V"; enabled: win.keys; onActivated: win.openMovePicker() }
    Shortcut { sequence: "M"; enabled: win.keys; onActivated: win.openMessageMenu() }
    Shortcut { sequence: "Menu"; enabled: win.keys; onActivated: win.openMessageMenu() }
    Shortcut { sequence: "Shift+F10"; enabled: win.keys; onActivated: win.openMessageMenu() }
    Shortcut { sequence: "Shift+T"; enabled: win.keys; onActivated: win.openTransitions() }
    Shortcut { sequence: "Shift+M"; enabled: win.keys; onActivated: win.openFolderMenu(sidebar.currentRow) }
    Shortcut { sequence: "Shift+A"; enabled: win.keys && assistant.state.shown === true; onActivated: win.openAssistantMenu() }
    Shortcut { sequence: "Alt+A"; enabled: ((win.mailMode && !win.welcome) || win.calendarMode) && !win.overlay && assistant.panel.shown === true; onActivated: win.toggleAssistantPanel() }
    // Undo in Mail and on the Board (undo.go: not in the Calendar, not
    // while typing); the board's Archive and Delete are on the same stack.
    Shortcut { sequence: "Ctrl+Z"; enabled: (win.mailMode || win.boardMode) && win.free; onActivated: actions.undoLast() }
    // Writing: each opens a compose window (qml/ComposeWindow.qml).
    Shortcut { sequence: "Ctrl+N"; enabled: win.mailMode && !win.overlay; onActivated: actions.newMessage() }
    Shortcut { sequence: "R"; enabled: win.keys; onActivated: actions.reply() }
    Shortcut { sequence: "Shift+R"; enabled: win.keys; onActivated: actions.replyAll() }
    Shortcut { sequence: "F"; enabled: win.keys; onActivated: actions.forward() }
    // The banners over a draft and over a message of the Outbox.
    Shortcut { sequence: "E"; enabled: win.keys && mail.draftBanner; onActivated: actions.editDraft() }
    Shortcut { sequence: "T"; enabled: win.keys && mail.outboxButton !== ""; onActivated: actions.retrySelected() }

    // The quick reply under the message: `i` gives its field the keyboard,
    // and while it has it the bar's own keys act.
    Shortcut { sequence: "I"; enabled: win.keys && reading.quickShown; onActivated: reading.focusQuickReply() }
    Shortcut { sequence: "Ctrl+Return"; enabled: win.quick; onActivated: quickReply.send() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: win.quick; onActivated: quickReply.send() }
    Shortcut { sequence: "Ctrl+M"; enabled: win.quick && quickReply.canOpen; onActivated: win.openQuickModes() }
    Shortcut { sequence: "Ctrl+O"; enabled: win.quick && quickReply.canOpen; onActivated: quickReply.openInWindow() }
    Shortcut { sequence: "Ctrl+Shift+F"; enabled: win.quick && quickReply.canForward; onActivated: quickReply.forward() }

    // The list.
    Shortcut { sequence: "/"; enabled: win.keys; onActivated: messageList.startSearch() }
    Shortcut { sequence: "Ctrl+F"; enabled: win.mailMode && !win.overlay; onActivated: messageList.startSearch() }
    // The search in the user's own words (search_ownwords.go: Alt+Enter in
    // the search field), while the one-shot requests of In App can run.
    Shortcut {
        sequence: "Alt+Return"
        enabled: win.mailMode && !win.overlay && messageList.searchField.activeFocus && messageList.ownWordsReady
        onActivated: messageList.searchInOwnWords()
    }
    Shortcut {
        sequence: "Alt+Enter"
        enabled: win.mailMode && !win.overlay && messageList.searchField.activeFocus && messageList.ownWordsReady
        onActivated: messageList.searchInOwnWords()
    }
    // The Calendar's search (the GTK client's search bar takes typing too:
    // a character on the window starts it, CalendarPage.keyPressed).
    Shortcut { sequence: "Ctrl+F"; enabled: win.calendarMode && !win.overlay; onActivated: calendarPage.startSearch() }
    Shortcut { sequence: "Shift+F"; enabled: win.keys; onActivated: mail.cycleFilter() }
    Shortcut { sequence: "Shift+G"; enabled: win.keys; onActivated: mail.toggleGrouping() }
    Shortcut {
        sequence: "Ctrl+R"
        enabled: win.mailMode && !win.overlay
        onActivated: {
            if (list.canRetry)
                list.retry()
            actions.checkMail()
        }
    }

    // The message on show.
    Shortcut { sequence: "P"; enabled: win.keys && reader.remoteBarVisible; onActivated: reader.loadImages() }
    Shortcut { sequence: "Shift+P"; enabled: win.keys && reader.remoteBarVisible; onActivated: reader.trustSender() }
    Shortcut { sequence: "Shift+D"; enabled: win.keys && reader.picturesBarVisible; onActivated: reader.downloadPictures() }
    Shortcut { sequence: "."; enabled: win.keys && reader.quotedButtonVisible; onActivated: reader.toggleQuoted() }
    Shortcut { sequence: "N"; enabled: win.keys; onActivated: win.unsubscribe() }
    // A conversation: every card folded or unfolded, the chat or the cards.
    Shortcut { sequence: "Z"; enabled: win.keys && reading.conversationShown && conversation.foldAllLabel !== ""; onActivated: conversation.foldAll() }
    Shortcut { sequence: "C"; enabled: win.keys && reading.conversationShown; onActivated: conversation.toggleLayout() }
    Shortcut { sequence: "O"; enabled: win.keys; onActivated: win.withAttachment("open") }
    Shortcut { sequence: "Shift+O"; enabled: win.keys; onActivated: win.withAttachment("save") }
    // The header's addresses and their menus (addresses.go chip); More
    // Details… while Add to Contacts… is open (contacts_chips.go).
    Shortcut { sequence: "@"; enabled: win.keys; onActivated: win.openAddresses() }
    Shortcut { sequence: "Ctrl+D"; enabled: addContact.open; onActivated: addContact.more() }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: win.keys; onActivated: win.saveAll() }

    // A menu on the surface.
    // The question of the first start: ← → and h l between its two
    // samples, which stand side by side; ↓ ↑ and j k as well.
    Shortcut { sequence: "Right"; enabled: actionStyle.asking; onActivated: styleQuestion.move(1) }
    Shortcut { sequence: "Left"; enabled: actionStyle.asking; onActivated: styleQuestion.move(-1) }
    Shortcut { sequence: "L"; enabled: actionStyle.asking; onActivated: styleQuestion.move(1) }
    Shortcut { sequence: "H"; enabled: actionStyle.asking; onActivated: styleQuestion.move(-1) }
    Shortcut { sequence: "Down"; enabled: actionStyle.asking; onActivated: styleQuestion.move(1) }
    Shortcut { sequence: "Up"; enabled: actionStyle.asking; onActivated: styleQuestion.move(-1) }
    Shortcut { sequence: "J"; enabled: actionStyle.asking; onActivated: styleQuestion.move(1) }
    Shortcut { sequence: "K"; enabled: actionStyle.asking; onActivated: styleQuestion.move(-1) }
    // Tab walks nowhere while it is open: not into a field under it.
    Shortcut { sequences: ["Tab", "Shift+Tab"]; enabled: actionStyle.asking; onActivated: {} }
    Shortcut { sequence: "J"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "Down"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "K"; enabled: picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "Up"; enabled: picker.open; onActivated: picker.move(-1) }

    // The yes of the question on the window: a key of its own, Enter
    // cancels. (Ctrl+Enter of the quick reply acts only with no question.)
    Shortcut { sequence: "Ctrl+Return"; enabled: mail.questionDestructive; onActivated: mail.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: mail.questionDestructive; onActivated: mail.confirmQuestion() }

    // The window.
    // The question of the first start has them whatever has the keyboard.
    Shortcut { sequence: "Return"; enabled: !win.typing || actionStyle.asking || addContact.open; onActivated: win.goOn() }
    Shortcut { sequence: "Enter"; enabled: !win.typing || actionStyle.asking || addContact.open; onActivated: win.goOn() }
    // In the quick reply Escape gives the keyboard back; a field of its own
    // (the search) takes the key itself.
    Shortcut {
        sequence: "Escape"
        enabled: !win.typing || reading.quickEditing || win.boardEditing || actionStyle.asking || addContact.open
        onActivated: win.goBack()
    }
    Shortcut { sequence: "1"; enabled: win.free; onActivated: windowState.setMode(0) }
    Shortcut { sequence: "2"; enabled: win.free; onActivated: windowState.setMode(1) }
    Shortcut { sequence: "3"; enabled: win.free; onActivated: win.showCalendar() }
    Shortcut { sequence: "Ctrl+1"; enabled: !win.overlay; onActivated: windowState.setMode(0) }
    Shortcut { sequence: "Ctrl+2"; enabled: !win.overlay; onActivated: windowState.setMode(1) }
    Shortcut { sequence: "Ctrl+3"; enabled: !win.overlay; onActivated: win.showCalendar() }
    Shortcut {
        sequence: "?"
        enabled: !win.typing && !mail.questionOpen && !picker.open && !actionStyle.asking
        onActivated: help.open = !help.open
    }
    Shortcut { sequence: "Q"; enabled: win.free; onActivated: win.close() }
    // Accounts (stage Q3): Preferences, the banner's action, the accounts
    // and their state.
    Shortcut { sequence: "Ctrl+,"; enabled: !win.overlay; onActivated: mail.openPreferences() }
    Shortcut { sequence: "Ctrl+Shift+B"; enabled: !win.overlay; onActivated: mail.openContacts() }
    // Print (print.go win.print): in Mail the selection, in the Calendar
    // its event or day; never on the Board, nor with nothing to print or
    // too much (refreshPrint, the Go archive's answer).
    Shortcut {
        sequence: "Ctrl+P"
        enabled: !win.overlay && mail.printEnabled(win.printMode, mail.printRows)
        onActivated: mail.print(win.printMode)
    }
    // The welcome page's second offer: a Jira account instead of mail.
    Shortcut { sequence: "Ctrl+J"; enabled: win.mailMode && win.welcome && !win.overlay; onActivated: mail.addJiraAccount() }
    Shortcut { sequence: "B"; enabled: win.free && win.bannerShown; onActivated: mail.bannerAction() }
    Shortcut { sequence: "Shift+S"; enabled: win.free; onActivated: win.openAccountStates() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Where the keyboard rests while no field has it.
        Item {
            id: sink
            objectName: "sink"
            focus: true
            // In the Calendar every key the window's Shortcuts leave goes
            // to calendar.KeyFor (calendar_keys.go); on the Board to its
            // page (BoardPage.keyPressed).
            Keys.onPressed: function (event) {
                if (win.calendarMode && !win.overlay)
                    event.accepted = calendarPage.keyPressed(event)
                else if (win.boardMode && !win.overlay)
                    event.accepted = boardPage.keyPressed(event)
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The top line: where you are on the left, the three modes on the right.
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: win.px(48)
                Layout.leftMargin: win.px(20)
                Layout.rightMargin: win.px(20)
                spacing: win.px(24)

                // A narrow window's way back (GTK's navigation view): from
                // the message to the list, from the list to the folders.
                KeyHint {
                    objectName: "narrowBack"
                    button: true
                    action: "back"
                    visible: win.mailMode && win.narrow && win.pane !== "folders"
                    keys: mail.keyOf("back")
                    label: qsTr("Back")
                    onActivated: win.pane = win.pane === "reader" ? "list" : "folders"
                }
                Txt {
                    Layout.fillWidth: true
                    objectName: "where"
                    text: !win.mailMode ? (windowState.mode === 1 ? qsTr("Board") : win.tasksMode ? qsTr("Tasks", "tasks") : qsTr("Calendar"))
                          : sidebar.currentRow < 0 ? ""
                          : sidebar.currentUnified || list.searchActive ? list.title
                          : sidebar.currentAccountName + "  /  " + list.title
                    color: look.bright
                    elide: Text.ElideRight
                }
                // New Message for the mouse (Ctrl+N): beside the modes, its
                // name beside the pencil in the mouse's look as well, as the
                // Assistant's (a lone pencil says little). A narrow window
                // has no room for the name: the pencil alone, and as text
                // the key is left to the sheet of shortcuts.
                KeyHint {
                    objectName: "newMessage"
                    action: "newMessage"
                    visible: win.mailMode && !win.welcome && (!win.narrow || iconMode)
                    keys: mail.keyOf("newMessage")
                    label: qsTr("New Message")
                    value: actionStyle.icons && !win.narrow ? label : ""
                    onActivated: actions.newMessage()
                }
                // The modes, and Tasks beside them: the Calendar's page with
                // its Tasks view on show (calendar.tasks), not a mode of its
                // own.
                Repeater {
                    model: [
                        { glyph: "", name: qsTr("Mail") },
                        { glyph: "", name: qsTr("Board") },
                        { glyph: "", name: qsTr("Calendar") },
                        { glyph: "\uf0ae", name: qsTr("Tasks", "tasks") }
                    ]
                    delegate: Txt {
                        required property var modelData
                        required property int index
                        objectName: "mode" + index
                        readonly property bool current: index === 3 ? win.tasksMode
                                                        : index === 2 ? win.calendarMode && !win.tasksMode
                                                        : windowState.mode === index
                        text: (win.narrow ? "" : modelData.glyph + "  ") + modelData.name
                        color: current ? theme.accent : look.dim
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: index === 3 ? win.showTasks() : index === 2 ? win.showCalendar() : windowState.setMode(index)
                        }
                    }
                }
            }
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

            // The sync group's bar (ui/internal/syncctl Bar), over every
            // mode as the account banner's look: the group is locked
            // (Enter Password… opens the unlock sheet over Preferences →
            // Sync), has conflicts (Resolve… opens their dialog there) or
            // ended (Set Up Sync… shows the page).
            Rectangle {
                id: syncBar
                objectName: "syncBar"
                readonly property var bar: (syncGroup.state || ({})).bar || ({})
                readonly property string kind: bar.kind || ""
                visible: kind !== ""
                Layout.fillWidth: true
                Layout.preferredHeight: syncLine.implicitHeight + win.px(16)
                color: look.raised
                function act() {
                    mail.openPreferences("sync")
                    if (syncBar.kind === "locked")
                        syncGroup.action("unlock")
                    else if (syncBar.kind === "conflicts")
                        syncGroup.action("resolve")
                }
                RowLayout {
                    id: syncLine
                    anchors.fill: parent
                    anchors.leftMargin: win.px(20)
                    anchors.rightMargin: win.px(20)
                    spacing: win.px(20)
                    Txt {
                        objectName: "syncBarText"
                        text: syncBar.bar.text || ""
                        color: look.bright
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    KeyHint {
                        button: true
                        action: "prefsPageSync"
                        objectName: "syncBarAction"
                        visible: label !== ""
                        label: translator.plain(syncBar.bar.action || "")
                        onActivated: syncBar.act()
                    }
                }
            }
            Rule { visible: syncBar.visible; Layout.fillWidth: true; Layout.preferredHeight: 1 }

            // The pages, and the Assistant's one panel at their right: in
            // Mail, or borrowed by the Calendar (calendarPanelOpen). A
            // narrow window shows the panel alone.
            RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            StackLayout {
                visible: !win.panelFull
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: windowState.mode

                // Mail: folders, the list, the message; the welcome page
                // while there is no account; the banner of an account over
                // them.
                ColumnLayout {
                spacing: 0
                Rectangle {
                    objectName: "banner"
                    visible: win.bannerShown && !win.welcome
                    Layout.fillWidth: true
                    Layout.preferredHeight: bannerLine.implicitHeight + win.px(16)
                    color: look.raised
                    RowLayout {
                        id: bannerLine
                        anchors.fill: parent
                        anchors.leftMargin: win.px(20)
                        anchors.rightMargin: win.px(20)
                        spacing: win.px(20)
                        Txt {
                            objectName: "bannerTitle"
                            text: banners.banner.title || ""
                            color: look.bright
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        KeyHint {
                            button: true
                            action: "banner"
                            objectName: "bannerAction"
                            visible: label !== ""
                            keys: mail.keyOf("banner")
                            label: banners.banner.actionLabel || ""
                            onActivated: mail.bannerAction()
                        }
                    }
                }
                Rule { visible: win.bannerShown && !win.welcome; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                Item {
                    objectName: "welcome"
                    visible: win.welcome
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    ColumnLayout {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - win.px(48), win.px(460))
                        spacing: win.px(12)
                        Txt {
                            text: qsTr("No Accounts")
                            color: look.bright
                            font.bold: true
                            font.pixelSize: win.px(18)
                            horizontalAlignment: Text.AlignHCenter
                            Layout.fillWidth: true
                        }
                        Txt {
                            text: qsTr("Add a mail account to start reading and sending mail.")
                            color: look.dim
                            wrapMode: Text.Wrap
                            horizontalAlignment: Text.AlignHCenter
                            Layout.fillWidth: true
                        }
                        // The three buttons as wide as the widest of them.
                        KeyHint {
                            id: welcomeAdd
                            button: true
                            primary: true
                            action: "addAccount"
                            objectName: "welcomeAdd"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: welcomeButtonsWidth.value
                            Layout.topMargin: win.px(8)
                            keys: mail.keyOf("goOn")
                            label: translator.plain(qsTr("_Add Account…"))
                            onActivated: mail.addAccount()
                        }
                        // An issue tracker instead (the Jira assistant), as
                        // the GTK client's no_accounts_page offers it.
                        KeyHint {
                            id: welcomeAddJira
                            button: true
                            action: "addJira"
                            objectName: "welcomeAddJira"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: welcomeButtonsWidth.value
                            keys: mail.keyOf("addJira")
                            label: translator.plain(qsTr("Add _Jira Account…"))
                            onActivated: mail.addJiraAccount()
                        }
                        KeyHint {
                            id: welcomePreferences
                            button: true
                            action: "preferences"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: welcomeButtonsWidth.value
                            keys: mail.keyOf("preferences")
                            label: translator.plain(qsTr("_Preferences"))
                            onActivated: mail.openPreferences()
                        }
                        QtObject {
                            id: welcomeButtonsWidth
                            // In the text look the hints keep their own width.
                            readonly property real value: welcomeAdd.buttonMode
                                ? Math.max(welcomeAdd.implicitWidth, welcomeAddJira.implicitWidth, welcomePreferences.implicitWidth)
                                : -1
                        }
                    }
                }
                RowLayout {
                    visible: !win.welcome
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    Sidebar {
                        id: folders
                        objectName: "folders"
                        visible: !win.panelFull && !win.sidebarHeld && (!win.narrow || win.pane === "folders")
                        Layout.preferredWidth: win.sidebarWidth
                        Layout.fillWidth: win.narrow
                        Layout.fillHeight: true
                        onFolderOpened: if (win.narrow) win.pane = "list"
                        onMenuRequested: function (row) { win.openFolderMenu(row) }
                    }
                    PaneDivider {
                        objectName: "sidebarSplit"
                        visible: !win.narrow && !win.sidebarHeld
                        size: win.sidebarWidth
                        minimum: win.sidebarMin
                        maximum: win.sidebarMax
                        onResized: function (size) { win.sidebarDragged = size }
                        onFinished: settings.setValue("pane-sidebar-width", win.sidebarDragged)
                        onReset: {
                            win.sidebarDragged = 0
                            settings.setValue("pane-sidebar-width", 0)
                        }
                    }
                    MessageList {
                        id: messageList
                        objectName: "messageList"
                        visible: !win.panelFull && (!win.narrow || win.pane === "list")
                        Layout.preferredWidth: win.listWidth
                        Layout.fillWidth: win.narrow
                        Layout.fillHeight: true
                        onMenuRequested: win.openMessageMenu()
                        onSearchLeft: sink.forceActiveFocus()
                    }
                    PaneDivider {
                        objectName: "listSplit"
                        visible: !win.narrow
                        size: win.listWidth
                        minimum: win.listMin
                        maximum: win.listMax
                        onResized: function (size) { win.listDragged = size }
                        onFinished: settings.setValue("pane-list-width", win.listDragged)
                        onReset: {
                            win.listDragged = 0
                            settings.setValue("pane-list-width", 0)
                        }
                    }
                    ReadingPane {
                        id: reading
                        objectName: "reading"
                        visible: !win.panelFull && (!win.narrow || win.pane === "reader")
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        assistantPanelOpen: win.panelOpen
                        onAssistantPanelRequested: win.toggleAssistantPanel()
                        onAttachmentMenuRequested: function (index) { win.openAttachmentMenu(index) }
                        onSaveAllRequested: win.saveAll()
                        onMoveRequested: win.openMovePicker()
                        onMenuRequested: win.openMessageMenu()
                        onAssistantRequested: win.openAssistantMenu()
                        onQuickModeRequested: win.openQuickModes()
                        onStatusRequested: win.openTransitions()
                        onAddressMenuRequested: function (name, address, full) { win.openAddressMenu(name, address, full) }
                    }
                }
                }
                BoardPage {
                    id: boardPage
                    objectName: "boardPage"
                    shown: win.boardMode
                    onPickRequested: function (purpose, title, items) { picker.show(purpose, title, items) }
                    onKeyboardReleased: sink.forceActiveFocus()
                }
                CalendarPage {
                    id: calendarPage
                    objectName: "calendarPage"
                    shown: win.calendarMode
                    assistantPanelOpen: win.calendarPanelOpen
                    onPickRequested: function (purpose, title, items) { picker.show(purpose, title, items) }
                    onKeyboardReleased: sink.forceActiveFocus()
                    onAssistantPanelRequested: win.revealCalendarAssistant()
                }
            }
            Rule { visible: win.assistantShown && !win.narrow && !win.sidebarHeld; Layout.preferredWidth: 1; Layout.fillHeight: true }
            // Beside Mail the panel's divider drags.
            PaneDivider {
                objectName: "assistantSplit"
                visible: win.sidebarHeld
                sizesAfter: true
                size: win.panelShownWidth
                minimum: win.panelMin
                maximum: win.panelMax
                onResized: function (size) { win.panelDragged = size }
                onFinished: settings.setValue("pane-assistant-width", win.panelDragged)
                onReset: {
                    win.panelDragged = 0
                    settings.setValue("pane-assistant-width", 0)
                }
            }
            // The Assistant's panel (In App).
            AssistantPanel {
                id: assistantPanel
                objectName: "assistantPanel"
                visible: win.assistantShown
                Layout.preferredWidth: win.panelShownWidth
                Layout.fillWidth: win.narrow
                Layout.fillHeight: true
                onHideRequested: win.toggleAssistantPanel()
                onKeyboardReleased: sink.forceActiveFocus()
                onPickRequested: function (purpose, title, items) {
                    sink.forceActiveFocus()
                    picker.show(purpose, title, items)
                }
            }
            }

            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: win.px(28)
                Layout.leftMargin: win.px(20)
                Layout.rightMargin: win.px(20)
                spacing: win.px(16)
                Txt {
                    objectName: "status"
                    Layout.fillWidth: true
                    text: win.calendarMode ? (calendar.state.status ? calendar.state.status.line : "")
                                           : (mail.statusBusy ? "  " : "") + mail.statusText
                    color: connection.status === "mismatch" ? theme.accent : look.dim
                    elide: Text.ElideRight
                    font.pixelSize: win.px(11)
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.openAccountStates()
                    }
                }
                // The Calendar's unanswered invitations, at the right of
                // its status line; a click lists them.
                Txt {
                    objectName: "calendarStatusUnanswered"
                    readonly property string line: calendar.state.status ? calendar.state.status.unanswered : ""
                    visible: win.calendarMode && line !== ""
                    text: line
                    color: theme.accent
                    font.pixelSize: win.px(11)
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: calendar.action("showUnanswered")
                    }
                }
                // Drafts an assistant left for the user (waitingdrafts.h), in
                // every mode: plain text, a click opens the one or shows the
                // Drafts folder; with icons a pencil before the text.
                Item {
                    id: waitingHint
                    objectName: "waitingDrafts"
                    visible: waitingDrafts.shown
                    implicitWidth: waitingRow.implicitWidth
                    implicitHeight: waitingRow.implicitHeight
                    Layout.maximumWidth: win.px(420)
                    Accessible.role: Accessible.Button
                    Accessible.name: waitingDrafts.text
                    Accessible.description: waitingDrafts.tooltip
                    Accessible.onPressAction: waitingDrafts.activate()
                    RowLayout {
                        id: waitingRow
                        anchors.fill: parent
                        spacing: win.px(6)
                        Txt {
                            objectName: "waitingDraftsIcon"
                            visible: actionStyle.icons && actionStyle.iconFamily !== ""
                            Accessible.ignored: true
                            text: actionStyle.glyph("editDraft")
                            color: waitingArea.containsMouse ? look.bright : theme.accent
                            font.family: actionStyle.iconFamily
                            font.pixelSize: win.px(12)
                        }
                        Txt {
                            objectName: "waitingDraftsText"
                            Accessible.ignored: true
                            Layout.fillWidth: true
                            text: waitingDrafts.text
                            color: waitingArea.containsMouse ? look.bright : theme.accent
                            elide: Text.ElideRight
                            font.pixelSize: win.px(11)
                        }
                    }
                    TipArea {
                        anchors.fill: parent
                        tip: waitingDrafts.tooltip
                    }
                    MouseArea {
                        id: waitingArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: waitingDrafts.activate()
                    }
                }
                // Contacts (GTK's Contacts button of the header), as
                // Preferences beside it: the key and the name, or its icon.
                KeyHint {
                    objectName: "contactsHintIcon"
                    visible: actionStyle.icons
                    action: "contacts"
                    keys: mail.keyOf("contacts")
                    label: translator.plain(qsTr("Contacts"))
                    tint: look.dim
                    iconSize: win.px(12)
                    onActivated: mail.openContacts()
                }
                Txt {
                    objectName: "contactsHint"
                    visible: !actionStyle.icons
                    text: mail.keyOf("contacts") + "  " + translator.plain(qsTr("Contacts"))
                    color: look.dim
                    font.pixelSize: win.px(11)
                    Accessible.role: Accessible.Button
                    Accessible.name: translator.plain(qsTr("Contacts"))
                    Accessible.description: mail.keyOf("contacts")
                    Accessible.onPressAction: mail.openContacts()
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: mail.openContacts()
                    }
                }
                // Preferences, beside the shortcuts and as dim: the key and
                // the GTK client's name, or its icon (Toolbar Display at
                // Icons Only) with both in its tooltip.
                KeyHint {
                    objectName: "prefsHintIcon"
                    visible: actionStyle.icons
                    action: "preferences"
                    keys: mail.keyOf("preferences")
                    label: translator.plain(qsTr("Preferences"))
                    tint: look.dim
                    iconSize: win.px(12)
                    onActivated: mail.openPreferences()
                }
                Txt {
                    objectName: "prefsHint"
                    visible: !actionStyle.icons
                    text: mail.keyOf("preferences") + "  " + translator.plain(qsTr("Preferences"))
                    color: look.dim
                    font.pixelSize: win.px(11)
                    Accessible.role: Accessible.Button
                    Accessible.name: translator.plain(qsTr("Preferences"))
                    Accessible.description: mail.keyOf("preferences")
                    Accessible.onPressAction: mail.openPreferences()
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: mail.openPreferences()
                    }
                }
                // As an icon (Toolbar Display at Icons Only), dim as the line.
                KeyHint {
                    objectName: "helpHintIcon"
                    visible: actionStyle.icons
                    action: "help"
                    keys: mail.keyOf("help")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Shortcuts")
                    tint: look.dim
                    iconSize: win.px(12)
                    onActivated: help.open = true
                }
                Txt {
                    objectName: "helpHint"
                    visible: !actionStyle.icons
                    // Omarchy catalog (omarchy/po)
                    text: "?  " + qsTr("Shortcuts")
                    color: look.dim
                    font.pixelSize: win.px(11)
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: help.open = true
                    }
                }
            }
        }

        Toast {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: win.px(44)
        }
        Picker {
            id: picker
            anchors.fill: parent
            onPicked: function (purpose, id, subject) { win.picked(purpose, id, subject) }
        }
        // Add to Contacts… of an address over this window.
        AddContactSheet {
            id: addContact
            anchors.fill: parent
            owner: "main"
            moreKeys: mail.keyOf("addressMore")
            moreAction: "addressMore"
            onClosed: sink.forceActiveFocus()
        }
        Question {
            anchors.fill: parent
        }
        CalendarQuestion {
            id: calendarQuestion
            anchors.fill: parent
        }
        HelpSheet {
            id: help
            anchors.fill: parent
            // Made when the sheet opens: the names follow the language and
            // the message on show.
            sections: help.open ? mail.helpSections() : []
        }
        ActionStyleQuestion {
            id: styleQuestion
            anchors.fill: parent
        }
    }

    // The Calendar's New Event / Edit Event window, while calendar.editor
    // is open.
    Loader {
        id: calendarEditor
        active: !!calendar.editor.open
        sourceComponent: EventEditorWindow {}
    }

    // The Tasks view's New Task / Edit Task window, while
    // calendar.taskEditor is open.
    Loader {
        id: taskEditor
        active: !!calendar.taskEditor.open
        sourceComponent: TaskEditorWindow {}
    }

    // The Calendar's Add CalDAV Calendar window, while calendar.caldav is
    // open (the sidebar's Add Calendar menu, Preferences → Calendar and
    // Integrations open it).
    Loader {
        id: caldavWizard
        active: !!calendar.caldav.open
        sourceComponent: CalDAVWizardWindow {}
    }

    // The web storage assistant (Preferences → Integrations: Add… of Web
    // Storage, a storage row's Edit), while webStorage.state is open.
    Loader {
        id: storageWizard
        active: !!webStorage.state.open
        sourceComponent: StorageWizardWindow {}
    }
    Connections {
        target: webStorage
        function onRaised() {
            if (storageWizard.item)
                storageWizard.item.bringUp()
        }
    }

    Loader {
        id: dialogs
        active: false
        source: "qml/SaveDialogs.qml"
    }
}
