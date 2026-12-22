// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Preferences: the pages as tabs in the head, the rows of the page under
// them, and the keyboard on one row at a time. The rows and every rule are the
// core's (core/preferencesmodel.h), which the window reaches through
// `host.prefs`; the window draws the rows by their kind and holds the
// keys (app/keytable.h, section Preferences). No row takes text, so the
// keys are letters as in the main window; a text row of the AI page
// (About You) and a proposal's Edit… take it in their sheet
// (TextSheet.qml), which has the keyboard while it is open.
//
// An account's name, address and state come from the daemon and a known
// sender's address from mail: all of it is drawn as plain text.
//
// The Calendar page's rows are the calendar bridge's (`calendar.prefs`,
// app/calendarbridge.h) through the model; its questions (owner "prefs":
// Remove Account with its check box, Sign In…'s consent) and Replace
// Password…'s prompt (passwordRequested) are asked over this window, as
// GTK asks them over its preferences dialog (preferences_calendar.go).
//
// The Rules page's rows are the rules bridge's (`rules.page`,
// app/rulesbridge.h) through the model: Space a rule's switch (one that
// sends mail asks first), Enter its Edit Rule… (the editor's window,
// RuleEditorWindow.qml), Del its Remove Rule (asked first), Ctrl or Alt
// with ↑ ↓ its place; their questions (owner "prefs") are asked here.
//
// The Sync page's rows are the sync group's (`syncGroup.state`,
// app/syncbridge.h) through the model; what they open (Set Up Sync…,
// Unlock…, Remove…, Resolve…, …) is a sheet of the group over this window
// (SyncSheet.qml), which has the keyboard while it is open. The page has
// no number key: Tab from Integrations reaches it, and the numbers stay
// on the pages they were on.
//
// The Contacts page's rows are the Contacts bridge's (`contacts.prefsPage`,
// app/contactsbridge.h) through the model: Space switches Sync Contacts
// or a book, Enter is a consent row's Allow… (preferences_contacts.go).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: pw
    required property var host
    readonly property var prefs: host.prefs

    width: px(820)
    height: px(620)
    minimumWidth: px(560)
    minimumHeight: px(420)
    title: translator.plain(qsTr("Preferences"))
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    // The centred column the headings and the rows draw in, px(20) from
    // the window's edges while it is narrower than its widest (the rows
    // work it out from their own width the same way).
    readonly property real columnWidth: Math.max(0, Math.min(px(860), width - px(40)))
    readonly property real columnX: Math.round((width - columnWidth) / 2)

    readonly property bool asking: pw.host.removeOpen || prefsQuestion.open || passwordPrompt.open
    // A text is being written in the sheet: its keys are the field's.
    readonly property bool editing: textSheet.open || keyImport.open || syncSheet.open
    // The main window's question (the Board's and the Assistant's consent
    // that a switch of this window asks) is asked over this window too:
    // under it, the user would not see it (GTK asks over the dialog).
    readonly property bool mailAsking: mail.questionOpen
    readonly property bool overlay: asking || mailAsking || help.open || editing
    readonly property bool keys: !overlay && pw.prefs !== null
    // The row the keyboard is on, by its id: it stays on its row while the
    // rows are made again.
    property string currentId: ""
    property int current: -1
    // The working day ← → are on, in a days row of the Calendar page.
    property int dayIndex: 0
    onCurrentIdChanged: {
        pw.current = pw.prefs ? pw.prefs.indexOf(pw.currentId) : -1
        pw.dayIndex = 0
    }

    // The keyboard goes to a sheet of Sync that is open as the window
    // comes or comes back (the main window's bar opened it).
    onActiveFocusItemChanged: {
        if (syncSheet.open && activeFocusItem === sink)
            Qt.callLater(syncSheet.takeFirst)
    }

    onClosing: {
        // What was typed is saved as the page goes (prefsLeave).
        textSheet.drop()
        keyImport.cancel()
        syncSheet.cancel()
        pw.host.closing()
    }

    Connections {
        target: pw.prefs
        function onRowsChanged() { pw.settle() }
        function onCurrentPageChanged() { pw.currentId = ""; pw.settle() }
    }
    Component.onCompleted: pw.settle()

    // The calendar's questions of this window and Replace Password….
    Connections {
        target: calendar
        function onQuestion(question) {
            if (question.owner !== "prefs")
                return
            prefsQuestion.show(question)
            sink.forceActiveFocus()
        }
        // Each bridge counts its questions: a withdrawn one is the
        // calendar's only when the calendar asked the one shown.
        function onQuestionClosed(id) {
            if (prefsQuestion.target === calendar)
                prefsQuestion.withdraw(id)
        }
        function onPasswordRequested(request) { passwordPrompt.show(request) }
    }
    // Signed mail's questions of Security (Confirm This Key?, Remove This
    // Key?; preferences_security.go asks them over the dialog).
    Connections {
        target: signatures
        function onQuestion(question) {
            if (question.owner !== "prefs")
                return
            prefsQuestion.show(question, signatures)
            sink.forceActiveFocus()
        }
        function onQuestionClosed(id) {
            if (prefsQuestion.target === signatures)
                prefsQuestion.withdraw(id)
        }
    }
    // The rules' questions of this window: a switch of a rule that sends
    // mail, Remove Rule (preferences_rules.go asks them over the dialog).
    Connections {
        target: rules
        function onQuestion(question) {
            if (question.owner !== "prefs")
                return
            prefsQuestion.show(question, rules)
            sink.forceActiveFocus()
        }
        function onQuestionClosed(id) {
            if (prefsQuestion.target === rules)
                prefsQuestion.withdraw(id)
        }
    }

    // The keyboard is on a row of the page: the first one when the row it
    // was on went.
    function settle() {
        if (!pw.prefs)
            return
        if (pw.currentId === "" || pw.prefs.indexOf(pw.currentId) < 0)
            pw.currentId = pw.idAt(0)
        pw.current = pw.prefs.indexOf(pw.currentId)
    }
    function idAt(i) {
        return pw.prefs ? pw.prefs.rowIdAt(i) : ""
    }
    function moveRow(delta) {
        const n = pw.prefs.count
        if (n === 0)
            return
        let i = pw.current < 0 ? 0 : pw.current + delta
        i = Math.max(0, Math.min(n - 1, i))
        pw.currentId = pw.idAt(i)
        rows.positionViewAtIndex(i, ListView.Contain)
    }
    function page(i) {
        if (i >= 0 && i < pw.prefs.pageIds.length)
            pw.prefs.currentPage = i
    }
    // The pages' number keys by their ids: Sync, the page that came
    // last, has none, and the others kept theirs.
    readonly property var pageKeys: ({ general: "1", messageList: "2", accounts: "3", integrations: "4", rules: "5",
                                       calendar: "6", contacts: "7", security: "8", ai: "9", board: "0" })
    function pageById(id) {
        pw.page(pw.prefs.pageIds.indexOf(id))
    }
    function stepPage(delta) {
        const n = pw.prefs.pageIds.length
        pw.page((pw.prefs.currentPage + delta + n) % n)
    }
    function kindOf(id) {
        const row = pw.prefs ? pw.prefs.rowData(id) : {}
        return row.kind || ""
    }
    // Enter, or a row's button: a text row opens its field, any other row
    // does its thing (core/preferencesmodel.h activate).
    function activateRow(id) {
        if (pw.kindOf(id) === "text")
            textSheet.show(id)
        else if (id === "pgp-import")
            keyImport.show() // Import Key… (preferences_security.go importKey)
        else
            pw.prefs.activate(id)
    }
    // e on a proposal: its Edit….
    function editProposal() {
        if (pw.kindOf(pw.currentId) === "proposal")
            textSheet.show(pw.currentId)
    }
    function toggle() {
        const kind = pw.kindOf(pw.currentId)
        if (pw.currentId === "pgp-import")
            keyImport.show()
        else if (kind === "toggle" || kind === "action" || kind === "calendar")
            pw.prefs.activate(pw.currentId)
        else if (kind === "rule") // its switch; Enter is Edit Rule…
            pw.prefs.setValue(pw.currentId, pw.prefs.value(pw.currentId) !== true)
        else if (kind === "days")
            pw.prefs.toggleDay(pw.currentId, pw.dayIndex)
    }
    // ← →: a choice or a number steps, the working days move between days.
    function step(delta) {
        if (pw.kindOf(pw.currentId) !== "days") {
            pw.prefs.step(pw.currentId, delta)
            return
        }
        const days = pw.prefs.rowData(pw.currentId).days || []
        pw.dayIndex = Math.max(0, Math.min(days.length - 1, pw.dayIndex + delta))
    }
    function goBack() {
        if (textSheet.open)
            textSheet.cancel()
        else if (syncSheet.open)
            syncSheet.cancel()
        else if (keyImport.open)
            keyImport.cancel()
        else if (help.open)
            help.open = false
        else if (pw.mailAsking)
            mail.cancelQuestion()
        else if (passwordPrompt.open)
            passwordPrompt.cancel()
        else if (prefsQuestion.open)
            prefsQuestion.cancel()
        else if (pw.asking)
            pw.host.cancelRemove()
        else
            pw.close()
    }
    function goOn() {
        if (help.open)
            help.open = false
        else if (pw.mailAsking && mail.questionDestructive)
            mail.cancelQuestion() // Enter's answer as in the main window
        else if (pw.mailAsking)
            mail.confirmQuestion()
        else if (passwordPrompt.open)
            passwordPrompt.confirm()
        else if (prefsQuestion.open)
            prefsQuestion.accept() // its default: Cancel for Remove Account
        else if (pw.asking)
            pw.host.cancelRemove() // Cancel, the default answer of GTK's question
        else
            pw.activateRow(pw.currentId)
    }
    // Ctrl+Enter, a question open: its yes.
    function confirmQuestion() {
        if (prefsQuestion.open)
            prefsQuestion.answer("confirm")
        else
            pw.host.confirmRemove()
    }
    // d, a question open: its check box.
    function toggleCheck() {
        if (prefsQuestion.open)
            prefsQuestion.toggleCheck()
        else
            pw.host.toggleRemoveData()
    }

    // --- the keys (app/keytable.h, section Preferences) -------------------------
    Shortcut { sequence: "1"; enabled: pw.keys; onActivated: pw.pageById("general") }
    Shortcut { sequence: "2"; enabled: pw.keys; onActivated: pw.pageById("messageList") }
    Shortcut { sequence: "3"; enabled: pw.keys; onActivated: pw.pageById("accounts") }
    Shortcut { sequence: "4"; enabled: pw.keys; onActivated: pw.pageById("integrations") }
    Shortcut { sequence: "5"; enabled: pw.keys; onActivated: pw.pageById("rules") }
    Shortcut { sequence: "6"; enabled: pw.keys; onActivated: pw.pageById("calendar") }
    Shortcut { sequence: "7"; enabled: pw.keys; onActivated: pw.pageById("contacts") }
    Shortcut { sequence: "8"; enabled: pw.keys; onActivated: pw.pageById("security") }
    Shortcut { sequence: "9"; enabled: pw.keys; onActivated: pw.pageById("ai") }
    Shortcut { sequence: "0"; enabled: pw.keys; onActivated: pw.pageById("board") }
    Shortcut { sequence: "Tab"; enabled: pw.keys; onActivated: pw.stepPage(1) }
    Shortcut { sequence: "Shift+Tab"; enabled: pw.keys; onActivated: pw.stepPage(-1) }
    Shortcut { sequence: "J"; enabled: pw.keys; onActivated: pw.moveRow(1) }
    Shortcut { sequence: "Down"; enabled: pw.keys; onActivated: pw.moveRow(1) }
    Shortcut { sequence: "K"; enabled: pw.keys; onActivated: pw.moveRow(-1) }
    Shortcut { sequence: "Up"; enabled: pw.keys; onActivated: pw.moveRow(-1) }
    Shortcut { sequence: "Left"; enabled: pw.keys; onActivated: pw.step(-1) }
    Shortcut { sequence: "H"; enabled: pw.keys; onActivated: pw.step(-1) }
    Shortcut { sequence: "Right"; enabled: pw.keys; onActivated: pw.step(1) }
    Shortcut { sequence: "L"; enabled: pw.keys; onActivated: pw.step(1) }
    Shortcut { sequence: "Space"; enabled: pw.keys; onActivated: pw.toggle() }
    // In the sheet, Enter is its field's (a new line, or a proposal's Save).
    Shortcut { sequence: "Return"; enabled: pw.prefs !== null && !pw.editing; onActivated: pw.goOn() }
    Shortcut { sequence: "Enter"; enabled: pw.prefs !== null && !pw.editing; onActivated: pw.goOn() }
    Shortcut { sequence: "Shift+E"; enabled: pw.keys; onActivated: pw.host.toggleEnabled(pw.currentId) }
    Shortcut { sequence: "Ctrl+Up"; enabled: pw.keys; onActivated: pw.host.moveRow(pw.currentId, -1) }
    Shortcut { sequence: "Ctrl+Down"; enabled: pw.keys; onActivated: pw.host.moveRow(pw.currentId, 1) }
    // A rule's place, as GTK's rows take Alt too (preferences_rules.go).
    Shortcut { sequence: "Alt+Up"; enabled: pw.keys; onActivated: pw.host.moveRow(pw.currentId, -1) }
    Shortcut { sequence: "Alt+Down"; enabled: pw.keys; onActivated: pw.host.moveRow(pw.currentId, 1) }
    Shortcut { sequence: "Delete"; enabled: pw.keys; onActivated: pw.host.removeRow(pw.currentId) }
    Shortcut { sequence: "E"; enabled: pw.keys; onActivated: pw.editProposal() }
    Shortcut { sequence: "D"; enabled: pw.asking && !passwordPrompt.open; onActivated: pw.toggleCheck() }
    // Remove, with its question open; Enter cancels it.
    Shortcut { sequence: "Ctrl+Return"; enabled: pw.asking && !passwordPrompt.open; onActivated: pw.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: pw.asking && !passwordPrompt.open; onActivated: pw.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Return"; enabled: pw.mailAsking && mail.questionDestructive; onActivated: mail.confirmQuestion() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: pw.mailAsking && mail.questionDestructive; onActivated: mail.confirmQuestion() }
    Shortcut { sequence: "?"; enabled: !pw.asking && !pw.mailAsking && !pw.editing; onActivated: help.open = !help.open }
    Shortcut { sequence: "F1"; enabled: !pw.asking && !pw.mailAsking && !pw.editing; onActivated: help.open = !help.open }
    Shortcut { sequence: "Escape"; onActivated: pw.goBack() }
    Shortcut { sequence: "Q"; enabled: !pw.overlay; onActivated: pw.close() }

    Item {
        anchors.fill: parent

        Item {
            id: sink
            objectName: "sink"
            focus: true
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The head: a raised band as the foot's, the app's logo and
            // the window's title on the left, the pages as tabs, the ?
            // of the shortcuts on the right (Superwhisper's settings). A
            // narrower window keeps the logo alone and draws the pages as
            // their icons, the current one with its name, then as icons
            // alone; what fits decides, not a fixed width.
            Rectangle {
                id: head
                objectName: "prefsHeader"
                Layout.fillWidth: true
                Layout.preferredHeight: pw.px(46)
                color: look.raised

                readonly property real pad: pw.px(16)
                readonly property real tabPad: pw.px(10)
                readonly property real tabSpacing: pw.px(4)
                readonly property real iconGap: pw.px(8)
                readonly property real iconBox: pw.px(18)
                readonly property var names: pw.prefs ? pw.prefs.pages : []
                // The pages with their names, and the widest name.
                readonly property real namesWidth: {
                    let w = 0
                    for (let i = 0; i < names.length; ++i)
                        w += Math.ceil(tabMetrics.advanceWidth(names[i])) + 2 * tabPad
                    return w + Math.max(0, names.length - 1) * tabSpacing
                }
                readonly property real longestName: {
                    let w = 0
                    for (let i = 0; i < names.length; ++i)
                        w = Math.max(w, Math.ceil(tabMetrics.advanceWidth(names[i])))
                    return w
                }
                readonly property real iconsWidth: names.length * (iconBox + 2 * tabPad)
                                                   + Math.max(0, names.length - 1) * tabSpacing
                // Where the tabs start: after the title, or after the logo.
                readonly property real titleEnd: pad + logo.width + pw.px(10) + titleText.implicitWidth + pw.px(24)
                readonly property real logoEnd: pad + logo.width + pw.px(24)
                readonly property real rightWidth: helpButton.width + pw.px(10)
                // 0: the title and the names; 1: the icons, the current
                // page's with its name; 2: the icons alone.
                readonly property int stage: namesWidth <= width - titleEnd - rightWidth ? 0
                                           : iconsWidth + iconGap + longestName <= width - logoEnd - rightWidth ? 1 : 2

                // The tabs' width at this stage.
                readonly property real tabsWidth: {
                    if (stage === 0)
                        return namesWidth
                    if (stage === 2)
                        return iconsWidth
                    const i = pw.prefs ? pw.prefs.currentPage : -1
                    return iconsWidth + (i >= 0 && i < names.length ? iconGap + Math.ceil(tabMetrics.advanceWidth(names[i])) : 0)
                }

                FontMetrics {
                    id: tabMetrics
                    font: pw.font
                }

                Image {
                    id: logo
                    objectName: "prefsLogo"
                    source: "qrc:/malachi-omarchy.png"
                    x: head.pad
                    anchors.verticalCenter: parent.verticalCenter
                    width: pw.px(18)
                    height: pw.px(18)
                    sourceSize.width: width * 2
                    sourceSize.height: height * 2
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    Accessible.ignored: true
                }
                Txt {
                    id: titleText
                    objectName: "prefsTitle"
                    visible: head.stage === 0
                    anchors.left: logo.right
                    anchors.leftMargin: pw.px(10)
                    anchors.verticalCenter: parent.verticalCenter
                    text: pw.title
                    color: theme.accent
                    font.bold: true
                }

                // The pages, each with its key: the current one underlined
                // in the accent; it scrolls when even the icons do not fit.
                ListView {
                    id: pages
                    objectName: "pages"
                    // In the middle of the room they have.
                    readonly property real start: head.stage === 0 ? head.titleEnd : head.logoEnd
                    readonly property real room: Math.max(0, head.width - start - head.rightWidth)
                    x: start + Math.max(0, Math.floor((room - head.tabsWidth) / 2))
                    width: Math.min(room, Math.ceil(head.tabsWidth) + 1)
                    height: parent.height
                    orientation: ListView.Horizontal
                    clip: true
                    spacing: head.tabSpacing
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentWidth > width
                    highlightFollowsCurrentItem: false
                    keyNavigationEnabled: false
                    model: head.names
                    currentIndex: pw.prefs ? pw.prefs.currentPage : -1
                    function reveal() {
                        if (currentIndex >= 0 && currentIndex < count)
                            positionViewAtIndex(currentIndex, ListView.Contain)
                    }
                    onCurrentIndexChanged: Qt.callLater(pages.reveal)
                    onCountChanged: Qt.callLater(pages.reveal)
                    onWidthChanged: Qt.callLater(pages.reveal)
                    delegate: Item {
                        id: pageTab
                        required property string modelData
                        required property int index
                        readonly property bool on: pw.prefs.currentPage === index
                        // The page's icon by its id (the table's prefsPage…);
                        // its number without the icons' font.
                        readonly property string glyphId: ({ general: "prefsPageGeneral", messageList: "prefsPageMessageList", accounts: "prefsPageAccounts", integrations: "prefsPageIntegrations", sync: "prefsPageSync", rules: "prefsPageRules", calendar: "prefsPageCalendar", contacts: "prefsPageContacts", security: "prefsPageSecurity", ai: "prefsPageAi", board: "prefsPageBoard" })[pw.prefs.pageIds[index] || ""] || ""
                        readonly property string glyph: actionStyle.iconFamily !== "" && glyphId !== "" ? actionStyle.glyph(glyphId) : ""
                        readonly property bool showIcon: head.stage > 0
                        readonly property bool showName: head.stage === 0 || (head.stage === 1 && on)
                        readonly property color tint: on ? theme.foreground
                                                         : tabArea.containsMouse ? Qt.tint(look.dim, Qt.alpha(theme.foreground, 0.6))
                                                         : look.dim
                        objectName: "page" + index
                        width: tabRow.implicitWidth + 2 * head.tabPad
                        height: ListView.view ? ListView.view.height : pw.px(46)
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData
                        Row {
                            id: tabRow
                            anchors.centerIn: parent
                            spacing: head.iconGap
                            Txt {
                                objectName: "pageIcon"
                                visible: pageTab.showIcon
                                anchors.verticalCenter: parent.verticalCenter
                                width: head.iconBox
                                horizontalAlignment: Text.AlignHCenter
                                text: pageTab.glyph !== "" ? pageTab.glyph : (pw.pageKeys[pw.prefs.pageIds[pageTab.index] || ""] || "·")
                                font.family: pageTab.glyph !== "" ? actionStyle.iconFamily : pw.font.family
                                font.pixelSize: pageTab.glyph !== "" ? pw.px(15) : pw.font.pixelSize
                                font.bold: pageTab.glyph === ""
                                color: pageTab.tint
                                Accessible.ignored: true
                            }
                            Txt {
                                objectName: "pageName"
                                visible: pageTab.showName
                                anchors.verticalCenter: parent.verticalCenter
                                text: pageTab.modelData
                                color: pageTab.tint
                            }
                        }
                        Rectangle {
                            visible: pageTab.on
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 3
                            color: theme.accent
                        }
                        MouseArea {
                            id: tabArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: pw.page(pageTab.index)
                        }
                        // An icon's page by its name.
                        Loader {
                            active: tabArea.containsMouse && !pageTab.showName
                            sourceComponent: ToolTip {
                                visible: true
                                delay: 600
                                y: pageTab.height + pw.px(4)
                                padding: pw.px(7)
                                contentItem: Txt {
                                    text: pageTab.modelData
                                    color: theme.foreground
                                }
                                background: Rectangle {
                                    radius: theme.radius
                                    color: look.raised
                                    border.width: 1
                                    border.color: look.line
                                }
                            }
                        }
                    }
                }

                // The ? of the shortcuts, as the foot's hint of the text
                // look (the icon look's foot leaves it out).
                Item {
                    id: helpButton
                    objectName: "prefsHeaderHelp"
                    readonly property string tip: pw.host.keyOf("prefsHelp") + "  " + qsTr("Shortcuts")
                    anchors.right: parent.right
                    anchors.rightMargin: pw.px(10)
                    anchors.verticalCenter: parent.verticalCenter
                    width: pw.px(28)
                    height: pw.px(28)
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Shortcuts")
                    Txt {
                        anchors.centerIn: parent
                        text: "?"
                        font.bold: true
                        color: helpArea.containsMouse ? look.bright : look.dim
                    }
                    MouseArea {
                        id: helpArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: help.open = true
                    }
                    Loader {
                        active: helpArea.containsMouse
                        sourceComponent: ToolTip {
                            visible: true
                            delay: 600
                            y: helpButton.height + pw.px(6)
                            padding: pw.px(7)
                            contentItem: Txt {
                                text: helpButton.tip
                                color: theme.foreground
                            }
                            background: Rectangle {
                                radius: theme.radius
                                color: look.raised
                                border.width: 1
                                border.color: look.line
                            }
                        }
                    }
                }
            }
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

                ListView {
                    id: rows
                    objectName: "rows"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: pw.prefs
                    topMargin: pw.px(12)
                    bottomMargin: pw.px(12)
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    section.property: "group"
                    section.delegate: ColumnLayout {
                        id: groupHead
                        required property string section
                        // In the rows' centred column, at their titles.
                        readonly property real columnWidth: Math.max(0, Math.min(pw.px(860), width - pw.px(40)))
                        readonly property real columnX: Math.round((width - columnWidth) / 2)
                        width: ListView.view ? ListView.view.width : 0
                        spacing: 0
                        // The heading at the column's edge, small dim
                        // capitals, the rows' titles indented under it.
                        RowLayout {
                            Layout.leftMargin: groupHead.columnX
                            Layout.rightMargin: groupHead.columnX + pw.px(12)
                            Layout.topMargin: pw.px(26)
                            Layout.bottomMargin: pw.px(6)
                            Layout.fillWidth: true
                            spacing: pw.px(10)
                            Txt {
                                objectName: "groupHeading"
                                text: section
                                color: look.dim
                                font.bold: true
                                font.pixelSize: pw.px(11)
                                font.letterSpacing: 1.5
                                font.capitalization: Font.AllUppercase
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                            }
                            // An account's kind after its name (the
                            // Calendar page: the group's header suffix).
                            Txt {
                                objectName: "groupBadge"
                                readonly property string badge: pw.prefs ? pw.prefs.groupBadge(section) : ""
                                visible: badge !== ""
                                text: badge
                                color: look.dim
                                font.pixelSize: pw.px(10)
                                font.letterSpacing: 1
                            }
                        }
                        // The group's description under its title (GTK's
                        // AdwPreferencesGroup description: About You's,
                        // why the triage cannot run now).
                        Txt {
                            objectName: "groupDescription"
                            readonly property string line: pw.prefs ? pw.prefs.groupDescription(section) : ""
                            visible: line !== ""
                            text: line
                            color: Qt.alpha(theme.foreground, 0.55)
                            font.pixelSize: pw.px(11)
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                            Layout.leftMargin: groupHead.columnX
                            Layout.rightMargin: groupHead.columnX + pw.px(12)
                            Layout.bottomMargin: pw.px(6)
                        }
                    }
                    delegate: PreferenceRow {
                        width: ListView.view ? ListView.view.width : 0
                        current: rowId === pw.currentId
                        dayIndex: pw.dayIndex
                        activateKeys: pw.host.keyOf("prefsActivate")
                        removeKeys: pw.host.keyOf("prefsRemove")
                        onClicked: pw.currentId = rowId
                        onSwitched: {
                            pw.currentId = rowId
                            if (kind === "account")
                                pw.host.toggleEnabled(rowId)
                            else
                                pw.toggle()
                        }
                        onDayToggled: function (index) {
                            pw.currentId = rowId
                            pw.dayIndex = index
                            pw.prefs.toggleDay(rowId, index)
                        }
                        onStepped: function (delta) {
                            pw.currentId = rowId
                            pw.prefs.step(rowId, delta)
                        }
                        // The buttons of a row of Integrations in the
                        // mouse's look: Add…, Edit… (Enter) and Remove (Del);
                        // a text row's Edit… opens its field.
                        onActivated: {
                            pw.currentId = rowId
                            pw.activateRow(rowId)
                        }
                        onRemoved: {
                            pw.currentId = rowId
                            pw.host.removeRow(rowId)
                        }
                    }
                }

            // The foot: the keys on a raised band under a hairline, at
            // the right end.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: prefsKeys.implicitHeight + pw.px(20)
                color: look.raised
                Rule {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                }
            Flow {
                id: prefsKeys
                objectName: "prefsKeys"
                // The mouse's look: one row of buttons at the right end.
                readonly property real oneLine: {
                    let w = 0, n = 0
                    for (let i = 0; i < children.length; ++i) {
                        if (children[i].visible) {
                            w += children[i].implicitWidth
                            ++n
                        }
                    }
                    return w + Math.max(0, n - 1) * spacing
                }
                // One line at the right end while it fits, wrapped
                // in the band's width otherwise.
                anchors.right: parent.right
                anchors.rightMargin: pw.px(24)
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: 1
                width: Math.min(Math.ceil(oneLine) + 1, parent.width - pw.px(48))
                spacing: pw.px(22)
                // Follows the rows: a value that changed changes the hints.
                readonly property var row: rows.count >= 0 && pw.current >= 0 && pw.prefs ? pw.prefs.rowData(pw.currentId) : ({})
                readonly property string kind: row.kind || ""
                // The mouse's look: what the row's own buttons do, the
                // foot does not repeat.
                readonly property var rowButtons: actionStyle.icons && actionStyle.iconFamily !== ""
                                                  ? (row.buttons || []) : []
                KeyHint {
                    action: "prefsToggle"
                    visible: (parent.kind === "toggle" || parent.kind === "calendar" || parent.kind === "days"
                              || parent.kind === "rule") && !actionStyle.icons
                    keys: pw.host.keyOf("prefsToggle")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("On or off")
                    onActivated: pw.toggle()
                }
                KeyHint {
                    action: "prefsStep"
                    visible: (parent.kind === "choice" || parent.kind === "number") && !actionStyle.icons
                    keys: pw.host.keyOf("prefsStep")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Change")
                    onActivated: pw.prefs.step(pw.currentId, 1)
                }
                KeyHint {
                    action: "prefsStep"
                    visible: parent.kind === "days" && !actionStyle.icons
                    keys: pw.host.keyOf("prefsStep")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Another day")
                    onActivated: pw.step(1)
                }
                KeyHint {
                    button: true
                    action: "prefsActivate"
                    objectName: "activateHint"
                    visible: parent.rowButtons.filter(b => b !== "remove").length === 0
                             && (parent.kind === "action" || parent.kind === "account" || parent.kind === "text"
                                 || parent.kind === "proposal" || parent.kind === "rule"
                                 || (parent.kind === "key" && (parent.row.actionLabel || "") !== "")
                                 || (parent.kind === "info" && (parent.row.actionLabel || "") !== ""))
                    keys: pw.host.keyOf("prefsActivate")
                    label: translator.plain(parent.row.actionLabel || "")
                    destructive: parent.row.destructive === true
                    onActivated: pw.activateRow(pw.currentId)
                }
                // A proposal's Edit… and Dismiss (Enter is its Save).
                KeyHint {
                    button: true
                    action: "prefsEditProposal"
                    objectName: "editProposalHint"
                    visible: parent.kind === "proposal"
                    keys: pw.host.keyOf("prefsEditProposal")
                    label: translator.plain(String((parent.row.labels || {}).edit || ""))
                    onActivated: pw.editProposal()
                }
                KeyHint {
                    button: true
                    action: "prefsRemove"
                    objectName: "dismissHint"
                    visible: parent.kind === "proposal"
                    keys: pw.host.keyOf("prefsRemove")
                    label: translator.plain(String((parent.row.labels || {}).dismiss || ""))
                    onActivated: pw.host.removeRow(pw.currentId)
                }
                KeyHint {
                    button: true
                    action: "prefsEnable"
                    visible: parent.kind === "account" && parent.row.offersSwitch !== false && !actionStyle.icons
                    keys: pw.host.keyOf("prefsEnable")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Pause or resume")
                    onActivated: pw.host.toggleEnabled(pw.currentId)
                }
                KeyHint {
                    action: "prefsMove"
                    visible: parent.kind === "account"
                    keys: pw.host.keyOf("prefsMove")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Move", "account")
                    onActivated: pw.host.moveRow(pw.currentId, -1)
                }
                KeyHint {
                    action: "prefsMove"
                    objectName: "ruleMoveHint"
                    visible: parent.kind === "rule" && (parent.row.canMoveUp === true || parent.row.canMoveDown === true)
                    keys: pw.host.keyOf("prefsMove")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Move", "rule")
                    onActivated: pw.host.moveRow(pw.currentId, parent.row.canMoveUp === true ? -1 : 1)
                }
                KeyHint {
                    button: true
                    action: "prefsRemove"
                    objectName: "removeHint"
                    // An OpenPGP key's Remove Key… too (signed mail asks),
                    // and ChatGPT's Disconnect on Integrations (the
                    // window's question first).
                    visible: parent.rowButtons.indexOf("remove") < 0
                             && (parent.kind === "account" || parent.kind === "rule"
                                 || ((parent.kind === "key" || parent.kind === "action") && (parent.row.removeLabel || "") !== ""))
                    keys: pw.host.keyOf("prefsRemove")
                    label: (parent.row.removeLabel || "") !== "" ? translator.plain(parent.row.removeLabel)
                                                                 : translator.plain(qsTr("Remove"))
                    onActivated: pw.host.removeRow(pw.currentId)
                }
                KeyHint {
                    action: "prefsPage"
                    // The mouse has the list of pages.
                    visible: !actionStyle.icons
                    keys: pw.host.keyOf("prefsPage")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Pages")
                    onActivated: pw.stepPage(1)
                }
                KeyHint {
                    action: "prefsHelp"
                    // The mouse has the head's ?.
                    visible: !actionStyle.icons
                    keys: pw.host.keyOf("prefsHelp")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Shortcuts")
                    onActivated: help.open = true
                }
                KeyHint {
                    button: true
                    action: "prefsClose"
                    keys: pw.host.keyOf("prefsClose")
                    label: qsTr("Close")
                    onActivated: pw.close()
                }
            }
            }
        }

        // Removing an account: the question, and its check box that a key
        // switches.
        Item {
            anchors.fill: parent
            visible: pw.asking
            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onClicked: pw.host.cancelRemove()
                    onWheel: function (wheel) { wheel.accepted = true }
                }
            }
            Rectangle {
                objectName: "removeQuestion"
                anchors.centerIn: parent
                width: Math.min(parent.width - pw.px(48), pw.px(500))
                height: removeColumn.implicitHeight + pw.px(44)
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
                MouseArea { anchors.fill: parent }
                ColumnLayout {
                    id: removeColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: pw.px(22)
                    spacing: pw.px(12)
                    Txt {
                        objectName: "removeHeading"
                        text: pw.host.removeHeading
                        color: look.bright
                        font.bold: true
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: text !== ""
                        objectName: "removeBody"
                        text: pw.host.removeBody
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    KeyHint {
                        action: pw.host.removeData ? "checked" : "unchecked"
                        tip: translator.plain(pw.host.removeCheck)
                        // As an icon the check's box and what it is about.
                        value: tip
                        checkable: true
                        checked: pw.host.removeData
                        objectName: "removeCheck"
                        visible: pw.host.removeCheck !== ""
                        Layout.fillWidth: true
                        keys: pw.host.keyOf("prefsRemoveData")
                        label: (pw.host.removeData ? "[x] " : "[ ] ") + translator.plain(pw.host.removeCheck)
                        onActivated: pw.host.toggleRemoveData()
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.topMargin: pw.px(6)
                        spacing: pw.px(24)
                        layoutDirection: Qt.RightToLeft
                        KeyHint {
                            button: true
                            action: "prefsRemoveConfirm"
                            objectName: "removeConfirm"
                            keys: pw.host.keyOf("prefsRemoveConfirm")
                            label: translator.plain(pw.host.removeConfirm)
                            onActivated: pw.host.confirmRemove()
                        }
                        KeyHint {
                            button: true
                            primary: true
                            action: "cancel"
                            keys: "Esc"
                            label: translator.plain(qsTr("_Cancel"))
                            onActivated: pw.host.cancelRemove()
                        }
                    }
                }
            }
        }

        // The calendar's questions of this window (owner "prefs"), in the
        // look of the question above: Enter gives the default (Cancel),
        // Ctrl+Enter the yes, d the check box.
        CalendarQuestion {
            id: prefsQuestion
            objectName: "prefsQuestion"
            anchors.fill: parent
            confirmKeys: pw.host.keyOf("prefsRemoveConfirm")
            checkKeys: pw.host.keyOf("prefsRemoveData")
        }
        // The main window's question (mailAsking above).
        Question {
            objectName: "prefsMailQuestion"
            anchors.fill: parent
        }

        // Replace Password… (preferences_calendar.go replacePassword): one
        // password field; its yes only with text. The texts are the
        // bridge's (passwordRequested); the password goes to the bridge
        // and is not kept here.
        Item {
            id: passwordPrompt
            objectName: "passwordPrompt"
            property var request: null
            readonly property bool open: request !== null
            anchors.fill: parent
            visible: open

            function show(r) {
                passwordField.field.text = ""
                passwordPrompt.request = r
                passwordField.take()
            }
            function cancel() {
                passwordField.field.text = ""
                passwordPrompt.request = null
                sink.forceActiveFocus()
            }
            function confirm() {
                const typed = passwordField.field.text
                if (!passwordPrompt.request || typed === "")
                    return
                const id = passwordPrompt.request.accountId
                passwordPrompt.cancel()
                calendar.action("prefsReplacePassword", { accountId: id, password: typed })
            }

            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onClicked: passwordPrompt.cancel()
                    onWheel: function (wheel) { wheel.accepted = true }
                }
            }
            Rectangle {
                anchors.centerIn: parent
                width: Math.min(parent.width - pw.px(48), pw.px(460))
                height: passwordColumn.implicitHeight + pw.px(44)
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
                MouseArea { anchors.fill: parent }
                ColumnLayout {
                    id: passwordColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: pw.px(22)
                    spacing: pw.px(12)
                    Txt {
                        objectName: "passwordHeading"
                        text: passwordPrompt.request ? passwordPrompt.request.title || "" : ""
                        color: look.bright
                        font.bold: true
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: text !== ""
                        text: passwordPrompt.request ? passwordPrompt.request.body || "" : ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    FormField {
                        id: passwordField
                        objectName: "passwordField"
                        Layout.fillWidth: true
                        title: passwordPrompt.request ? translator.plain(passwordPrompt.request.label || "") : ""
                        password: true
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.topMargin: pw.px(6)
                        spacing: pw.px(24)
                        layoutDirection: Qt.RightToLeft
                        KeyHint {
                            button: true
                            primary: true
                            action: "prefsActivate"
                            objectName: "passwordConfirm"
                            keys: "Enter"
                            label: passwordPrompt.request ? translator.plain(passwordPrompt.request.confirm || "") : ""
                            enabled_: passwordField.field.text !== ""
                            onActivated: passwordPrompt.confirm()
                        }
                        KeyHint {
                            button: true
                            action: "cancel"
                            keys: "Esc"
                            label: passwordPrompt.request ? translator.plain(passwordPrompt.request.cancel || "") : ""
                            onActivated: passwordPrompt.cancel()
                        }
                    }
                }
            }
        }

        // About You's field and a proposal's Edit… (TextSheet.qml).
        TextSheet {
            id: textSheet
            anchors.fill: parent
            prefs: pw.prefs
            onClosed: sink.forceActiveFocus()
        }
        // Security → Import Key… (preferences_security.go importKey).
        KeyImportSheet {
            id: keyImport
            anchors.fill: parent
            onClosed: sink.forceActiveFocus()
        }
        // The sheets of Sync (ui/internal/syncctl).
        SyncSheet {
            id: syncSheet
            anchors.fill: parent
            onClosed: sink.forceActiveFocus()
        }

        Toast {
            source: pw.host
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: pw.px(52)
        }
        HelpSheet {
            id: help
            anchors.fill: parent
            sections: help.open ? pw.host.helpSections() : []
        }
    }
}
