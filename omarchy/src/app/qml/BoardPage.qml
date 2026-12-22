// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Board, the window's second mode (ui/data/ui/board_page.blp,
// ui/internal/window/board*.go): the header (the style switch, the title,
// the account filter), and the page of the style on show: the List (the
// navigation column, the sections, the detail beside them), the Columns
// (the four states side by side, the promises under Hot) or the Today
// page (the tiles, Hot and Waiting for You, the deadlines beside them);
// or the page that says why there is none. A case selected in the Columns
// or the Today page opens the sliding panel with its detail
// (board_panel.go); a List too narrow for its detail pushes it instead.
// Everything it draws is `board.state` and `board.detail`
// (app/boardbridge.h has their contract); everything it does is an action
// of `board`. Its keys come from the window (keyPressed, pressEnter,
// pressEscape): Up and Down (j k) walk the cases, Left and Right (h l) the
// columns or, in the List, the filters, Ctrl+Shift+1–3 pick the style, a
// the account and w the Why box; on the selected case e archives, Delete
// deletes, d marks it done (or back), r opens Remind…, m or Menu its menu
// and c shows its conversation as a chat or as cards (Mail's key of the
// same setting) (board.KeyFor: only while the Board shows and no field
// has the keyboard, which is how the window hands them over). The Today
// page has the calendar's day under its greeting
// (board_today_calendar.go), and a deadline offers Add to Calendar….
Item {
    id: root
    // The Board is the mode on show.
    property bool shown: false
    // A menu for the window's picker: the accounts.
    signal pickRequested(string purpose, string title, var items)
    // The keyboard goes back to the window.
    signal keyboardReleased()

    function px(n) { return Math.round(n * look.scale) }

    readonly property var st: board.state
    // The page's own single keys as its hints name them (keyPressed takes
    // them); the case's are the table's (keytable.h, Section::Board).
    readonly property var keyNames: ({ sideways: "h l", account: "a", why: "w", chat: "c",
                                       archive: mail.keyOf("boardArchive"), trash: mail.keyOf("boardTrash"),
                                       done: mail.keyOf("boardDone"), remind: mail.keyOf("boardRemind"),
                                       menu: mail.keyOf("boardMenu") })
    readonly property var texts: st.texts || ({})
    // The header's Triage control (board_triage_button.go).
    readonly property var triage: st.triage || ({})
    // The keyboard is in a field of the detail (the suggested reply's
    // pane, Suggest Reply's): Main.qml's single keys stay off, Escape gives
    // the keyboard back. While it is in the reply's pane (composing) the
    // pane's own keys act (ComposePane.qml: Ctrl+Enter sends, Ctrl+S
    // saves) and Main.qml counts it as typing.
    readonly property bool composing: inlineDetail.composing || panelDetail.composing
    readonly property bool editing: inlineDetail.editing || panelDetail.editing
    readonly property string page: st.page || ""
    readonly property string style: st.style || "list"
    readonly property string selection: st.selection || ""
    readonly property var styles: st.styles || []
    readonly property var nav: st.nav || []
    // The page's breakpoints (board_page.blp): the navigation column folds
    // away under 900sp, the List's detail under 640sp.
    readonly property bool navCollapsed: width < px(900)
    readonly property bool listCollapsed: width < px(640)
    // The width of the cases beside the inline detail: dragged by its
    // divider and kept (Omarchy-only pane-board-list-width, 0 while never
    // dragged), else following the page; the detail keeps px(360).
    property int casesDragged: settings.value("pane-board-list-width") || 0
    // The deadlines beside the Today page (dragged, 0: the default).
    property int dueDragged: settings.value("pane-board-deadlines-width") || 0
    readonly property int dueDefault: px(320)
    readonly property int dueMin: px(240)
    readonly property int dueMax: Math.max(dueMin, width - px(480))
    readonly property int dueWidth: dueDragged > 0 ? Math.max(dueMin, Math.min(dueMax, dueDragged)) : dueDefault
    readonly property int casesMin: px(240)
    readonly property int casesMax: Math.max(casesMin, width - (navList.visible ? navList.width + 1 : 0) - 1 - px(360))
    readonly property int casesWidth: casesDragged > 0
                                      ? Math.max(casesMin, Math.min(casesMax, casesDragged))
                                      : Math.max(px(280), Math.min(px(420), width * 0.36))
    // A narrow List pushed its detail over the list.
    readonly property bool detailPushed: style === "list" && !st.inlineDetail && selection !== ""

    function styleKey(index) { return "Ctrl+Shift+" + (index + 1) }
    readonly property string styleTitle: {
        for (let i = 0; i < styles.length; ++i)
            if (styles[i].nick === style)
                return styles[i].title
        return ""
    }
    function cycleStyle() {
        for (let i = 0; i < styles.length; ++i)
            if (styles[i].nick === style) {
                board.action("setStyle", { style: styles[(i + 1) % styles.length].nick })
                return
            }
    }
    readonly property string filterTitle: {
        for (let i = 0; i < nav.length; ++i)
            if (nav[i].selected)
                return nav[i].title
        return ""
    }
    // The filter hint of a narrow List: the next filter, round.
    function cycleFilter() {
        for (let i = 0; i < nav.length; ++i)
            if (nav[i].selected) {
                board.action("setFilter", { filter: nav[(i + 1) % nav.length].filter })
                return
            }
    }
    function pickAccount() {
        const accounts = st.accounts || []
        if (accounts.length < 2)
            return
        const items = []
        for (let i = 0; i < accounts.length; ++i) {
            const a = accounts[i]
            items.push({ id: "account:" + a.id, label: (a.selected ? "● " : "") + (a.label || a.title),
                         detail: a.countText || "", enabled: true, section: false })
        }
        root.pickRequested("boardAccount", texts.accounts || "", items)
    }

    function sendNarrow() { board.action("setNarrow", { on: root.listCollapsed }) }
    onListCollapsedChanged: sendNarrow()
    onShownChanged: {
        if (shown) {
            sendNarrow()
            board.action("enter")
            root.keyboardReleased()
        } else {
            board.action("leave")
        }
    }
    Component.onCompleted: {
        sendNarrow()
        if (shown)
            board.action("enter")
    }

    // --- the keys ------------------------------------------------------------

    // Left and Right: the next column's case in the Columns, the next
    // filter in the List.
    function sideways(delta) {
        if (style === "columns")
            board.action("sideways", { delta: delta })
        else if (style === "list" && !detailPushed)
            board.action("stepFilter", { delta: delta })
    }
    // A key while the keyboard rests on the window; true when it was the
    // Board's.
    function keyPressed(event) {
        if (!st.started)
            return false
        const mods = event.modifiers
        if (mods & (Qt.AltModifier | Qt.MetaModifier))
            return false
        const ctrl = (mods & Qt.ControlModifier) !== 0
        const shift = (mods & Qt.ShiftModifier) !== 0
        // The styles by the number row's physical keys (xkb's keycodes
        // 10–12), as the Calendar's views: a Czech layout types +ěš there.
        if (ctrl && shift && event.nativeScanCode >= 10 && event.nativeScanCode < 10 + styles.length) {
            board.action("setStyle", { style: styles[event.nativeScanCode - 10].nick })
            return true
        }
        if (ctrl || shift)
            return false
        switch (event.key) {
        case Qt.Key_Down:
        case Qt.Key_J:
            board.action("move", { delta: 1 })
            return true
        case Qt.Key_Up:
        case Qt.Key_K:
            board.action("move", { delta: -1 })
            return true
        case Qt.Key_Left:
        case Qt.Key_H:
            sideways(-1)
            return true
        case Qt.Key_Right:
        case Qt.Key_L:
            sideways(1)
            return true
        case Qt.Key_A:
            pickAccount()
            return true
        case Qt.Key_W:
            board.action("toggleWhy")
            return true
        }
        // The keys of the selected case (board.BoardKeys); nothing without
        // one.
        if (selection === "")
            return false
        switch (event.key) {
        case Qt.Key_E:
            board.action("archive", { id: selection })
            return true
        case Qt.Key_Delete:
            board.action("trash", { id: selection })
            return true
        case Qt.Key_D:
            board.action("toggleDone", { id: selection })
            return true
        case Qt.Key_R:
            board.action("remindMenu", { id: selection })
            return true
        case Qt.Key_M:
        case Qt.Key_Menu:
            board.action("menu", { id: selection })
            return true
        case Qt.Key_C:
            board.action("toggleChat")
            return true
        }
        return false
    }
    // Enter: the first case when none is selected.
    function pressEnter() {
        if (!st.started)
            return false
        if (selection === "")
            board.action("move", { delta: 1 })
        return true
    }
    // Escape closes the panel, or a narrow List's pushed detail
    // (board.EscapeClosePanel); nothing on the List's own page.
    function pressEscape() {
        if (!st.started || selection === "" || (style === "list" && st.inlineDetail))
            return false
        return board.action("closePanel")
    }

    // --- the page --------------------------------------------------------------

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: !!root.st.started

        // The header.
        RowLayout {
            objectName: "boardHeader"
            Layout.fillWidth: true
            Layout.preferredHeight: root.px(48)
            Layout.leftMargin: root.px(16)
            Layout.rightMargin: root.px(16)
            spacing: root.px(actionStyle.icons ? 6 : 16)

            // The styles: a row of toggles under the pointer, each key in
            // its tooltip.
            Row {
                objectName: "boardStyles"
                visible: actionStyle.icons
                spacing: -1
                Repeater {
                    model: root.styles
                    delegate: PushButton {
                        required property var modelData
                        required property int index
                        objectName: "boardStyle_" + modelData.nick
                        text: modelData.title
                        keys: root.styleKey(index)
                        active: root.style === modelData.nick
                        implicitWidth: Math.max(Math.round(64 * look.scale), Math.ceil(contentItem.implicitWidth) + leftPadding + rightPadding)
                        leftPadding: Math.round(12 * look.scale)
                        rightPadding: Math.round(12 * look.scale)
                        onClicked: board.action("setStyle", { style: modelData.nick })
                    }
                }
            }
            // In the text look one hint: the style on show, a click the
            // next one.
            KeyHint {
                objectName: "boardStyleHint"
                visible: !actionStyle.icons && label !== ""
                keys: root.styleKey(0) + "–" + (root.styles.length || 3)
                label: root.styleTitle
                onActivated: root.cycleStyle()
            }
            // A narrow List has no navigation column: its filter here.
            KeyHint {
                objectName: "boardFilterHint"
                visible: root.navCollapsed && root.page === "list" && !root.detailPushed && label !== ""
                action: "boardFilter"
                keys: root.keyNames.sideways
                label: root.filterTitle
                value: root.filterTitle
                onActivated: root.cycleFilter()
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: root.px(10)
                spacing: 0
                Txt {
                    objectName: "boardTitle"
                    Layout.fillWidth: true
                    text: root.st.title || ""
                    color: look.bright
                    font.bold: true
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                Txt {
                    objectName: "boardSubtitle"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.st.subtitle || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
            }

            // The triage (board_triage_button.go): Triage, Stop while it
            // runs (its progress beside it), or Sign In… / Get Claude
            // Code…; the samples' only says it is not in this preview.
            Txt {
                objectName: "boardTriageProgress"
                visible: !!root.triage.shown && !!root.triage.running && text !== ""
                Layout.maximumWidth: root.px(260)
                text: root.triage.progress || ""
                color: look.dim
                font.pixelSize: root.px(11)
                elide: Text.ElideRight
            }
            KeyHint {
                objectName: "boardTriage"
                visible: !!root.triage.shown
                button: true
                // The control's nick names its action.
                action: ({ stop: "boardStop", signIn: "boardSignIn", install: "boardInstall" })[root.triage.control] || "boardTriage"
                label: root.triage.title || ""
                tip: root.triage.toolTip || root.triage.title || ""
                enabled_: !!root.triage.enabled
                onActivated: if (enabled_) board.action("triage")
            }

            // The account filter (board_account_filter).
            KeyHint {
                objectName: "boardAccount"
                visible: (root.st.accounts || []).length > 1
                action: "boardAccount"
                keys: root.keyNames.account
                label: root.st.accountTitle || ""
                tip: root.texts.accounts || ""
                value: label
                onActivated: root.pickAccount()
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        // A refresh that failed, over the lists.
        Rectangle {
            objectName: "boardNotice"
            visible: (root.st.notice || "") !== ""
            Layout.fillWidth: true
            Layout.preferredHeight: noticeText.implicitHeight + root.px(16)
            color: look.raised
            Txt {
                id: noticeText
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: root.px(20)
                anchors.rightMargin: root.px(20)
                text: root.st.notice || ""
                color: look.bright
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            StackLayout {
                anchors.fill: parent
                currentIndex: root.page === "list" ? 1 : root.page === "columns" ? 2 : root.page === "today" ? 3 : 0

                // Why there is no board: loading, off, failed…
                Item {
                    objectName: "boardEmpty"
                    ColumnLayout {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - root.px(48), root.px(460))
                        spacing: root.px(8)
                        Txt {
                            objectName: "boardEmptyTitle"
                            Layout.fillWidth: true
                            text: root.st.empty ? root.st.empty.title : ""
                            color: look.bright
                            font.bold: true
                            font.pixelSize: root.px(16)
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: root.st.empty ? root.st.empty.body : ""
                            color: look.dim
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                        }
                    }
                }

                // The List.
                RowLayout {
                    objectName: "boardList"
                    spacing: 0

                    // The navigation column: Overview, the states, Snoozed,
                    // Done, each with its count.
                    ListView {
                        id: navList
                        objectName: "boardNav"
                        visible: !root.navCollapsed && !root.detailPushed
                        Layout.preferredWidth: Math.max(root.px(180), Math.min(root.px(260), root.width * 0.18))
                        Layout.fillHeight: true
                        Layout.topMargin: root.px(8)
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        model: root.nav
                        delegate: Rectangle {
                            id: navRow
                            required property var modelData
                            objectName: "boardNav_" + modelData.filter
                            width: ListView.view ? ListView.view.width : 0
                            height: root.px(32)
                            color: modelData.selected ? look.selection : "transparent"
                            radius: theme.radius
                            Accessible.role: Accessible.ListItem
                            Accessible.name: modelData.title
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: root.px(14)
                                anchors.rightMargin: root.px(10)
                                spacing: root.px(8)
                                Rectangle {
                                    width: root.px(9)
                                    height: root.px(9)
                                    radius: width / 2
                                    opacity: navRow.modelData.dot !== "" ? 1 : 0
                                    color: navRow.modelData.dot === "hot" ? look.danger
                                           : navRow.modelData.dot === "you" ? theme.accent
                                           : navRow.modelData.dot === "them" ? (theme.colors.orange || theme.accent)
                                           : Qt.alpha(theme.foreground, 0.35)
                                }
                                Txt {
                                    Layout.fillWidth: true
                                    text: navRow.modelData.title
                                    color: navRow.modelData.selected ? look.bright : theme.foreground
                                    elide: Text.ElideRight
                                }
                                Pill {
                                    visible: navRow.modelData.countText !== ""
                                    text: navRow.modelData.countText
                                    filled: true
                                    textColor: theme.foreground
                                    fill: Qt.alpha(theme.foreground, 0.1)
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: board.action("setFilter", { filter: navRow.modelData.filter })
                            }
                        }
                    }
                    Rule { visible: !root.navCollapsed && !root.detailPushed; Layout.preferredWidth: 1; Layout.fillHeight: true }

                    // The sections with their cases.
                    ListView {
                        id: caseList
                        objectName: "boardCases"
                        visible: !root.detailPushed
                        Layout.fillWidth: !root.st.inlineDetail
                        Layout.preferredWidth: root.st.inlineDetail ? root.casesWidth : -1
                        Layout.fillHeight: true
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        model: {
                            const out = []
                            const sections = root.st.sections || []
                            for (let i = 0; i < sections.length; ++i) {
                                const s = sections[i]
                                const rows = s.rows || []
                                out.push({ kind: "heading", state: s.state || "", title: s.title, count: rows.length })
                                for (let j = 0; j < rows.length; ++j)
                                    out.push({ kind: "case", row: rows[j] })
                                if (rows.length === 0)
                                    out.push({ kind: "empty", text: root.st.sectionsEmpty || "" })
                            }
                            return out
                        }
                        delegate: BoardItem {
                            required property var modelData
                            width: ListView.view ? ListView.view.width : 0
                            entry: modelData
                        }
                        function showSelection() {
                            const items = model || []
                            for (let i = 0; i < items.length; ++i)
                                if (items[i].kind === "case" && items[i].row.id === root.selection) {
                                    positionViewAtIndex(i, ListView.Contain)
                                    return
                                }
                        }
                        Connections {
                            target: root
                            function onSelectionChanged() { caseList.showSelection() }
                        }
                    }
                    PaneDivider {
                        objectName: "boardSplit"
                        visible: !!root.st.inlineDetail && !root.detailPushed
                        size: root.casesWidth
                        minimum: root.casesMin
                        maximum: root.casesMax
                        onResized: function (size) { root.casesDragged = size }
                        onFinished: settings.setValue("pane-board-list-width", root.casesDragged)
                        onReset: {
                            root.casesDragged = 0
                            settings.setValue("pane-board-list-width", 0)
                        }
                    }

                    // The detail beside the list, or pushed over it.
                    ColumnLayout {
                        visible: !!root.st.inlineDetail || root.detailPushed
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 0
                        RowLayout {
                            visible: root.detailPushed
                            Layout.fillWidth: true
                            Layout.preferredHeight: root.px(40)
                            Layout.leftMargin: root.px(12)
                            Layout.rightMargin: root.px(12)
                            Item { Layout.fillWidth: true }
                            KeyHint {
                                objectName: "boardBack"
                                action: "boardClose"
                                keys: "Esc"
                                label: root.texts.close || ""
                                onActivated: board.action("closePanel")
                            }
                        }
                        Rule { visible: root.detailPushed; Layout.fillWidth: true; Layout.preferredHeight: 1 }
                        BoardDetail {
                            id: inlineDetail
                            objectName: "boardInlineDetail"
                            keyNames: root.keyNames
                            visible: !!root.st.inlineDetail || root.detailPushed
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                        }
                    }
                }

                // The Columns: the four states side by side on the board's
                // surface; sideways when they do not fit.
                Flickable {
                    id: columnsView
                    objectName: "boardColumns"
                    clip: true
                    contentWidth: columnsRow.width
                    contentHeight: height
                    flickableDirection: Flickable.HorizontalFlick
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
                    Rectangle {
                        width: Math.max(columnsView.width, columnsRow.width)
                        height: columnsView.height
                        color: Qt.alpha(theme.foreground, 0.02)
                    }
                    Row {
                        id: columnsRow
                        readonly property int count: (root.st.columns || []).length
                        readonly property real columnWidth: Math.max(root.px(260), count > 0 ? (columnsView.width - (count - 1)) / count : 0)
                        height: columnsView.height
                        spacing: 0
                        Repeater {
                            model: root.st.columns || []
                            delegate: Row {
                                id: column
                                required property var modelData
                                required property int index
                                height: columnsRow.height
                                Rule {
                                    visible: column.index > 0
                                    width: 1
                                    height: parent.height
                                }
                                ColumnLayout {
                                    objectName: "boardColumn_" + column.modelData.state
                                    width: columnsRow.columnWidth
                                    height: parent.height
                                    spacing: 0
                                    BoardItem {
                                        Layout.fillWidth: true
                                        entry: ({ kind: "heading", state: column.modelData.state, title: column.modelData.title,
                                                  count: column.modelData.count })
                                    }
                                    ListView {
                                        id: columnList
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        boundsBehavior: Flickable.StopAtBounds
                                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                                        model: column.modelData.items || []
                                        delegate: BoardItem {
                                            required property var modelData
                                            width: ListView.view ? ListView.view.width : 0
                                            entry: modelData
                                            card: true
                                            hot: column.modelData.state === "hot"
                                        }
                                        function showSelection() {
                                            const items = model || []
                                            for (let i = 0; i < items.length; ++i)
                                                if (items[i].kind === "case" && items[i].row.id === root.selection) {
                                                    positionViewAtIndex(i, ListView.Contain)
                                                    return
                                                }
                                        }
                                        Connections {
                                            target: root
                                            function onSelectionChanged() { columnList.showSelection() }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // The Today page: its title and phrase, the tiles, Hot and
                // Waiting for You, the promises; the deadlines beside them
                // (under them below 900sp).
                GridLayout {
                    objectName: "boardToday"
                    readonly property var today: root.st.today || ({})
                    id: todayPage
                    columns: root.navCollapsed ? 1 : 3
                    rowSpacing: 0
                    columnSpacing: 0

                    ListView {
                        id: todayList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        header: ColumnLayout {
                            width: todayList.width
                            spacing: root.px(6)
                            Txt {
                                objectName: "boardTodayTitle"
                                Layout.fillWidth: true
                                Layout.topMargin: root.px(20)
                                Layout.leftMargin: root.px(20)
                                Layout.rightMargin: root.px(20)
                                text: todayPage.today.title || ""
                                color: look.bright
                                font.bold: true
                                font.pixelSize: root.px(20)
                                wrapMode: Text.Wrap
                            }
                            Txt {
                                visible: text !== ""
                                Layout.fillWidth: true
                                Layout.leftMargin: root.px(20)
                                Layout.rightMargin: root.px(20)
                                text: todayPage.today.phrase || ""
                                color: look.dim
                                wrapMode: Text.Wrap
                            }
                            // Today in Calendar (board_today_calendar.go):
                            // today's events, a row opens the Calendar on
                            // its event, Respond an invitation's message.
                            ColumnLayout {
                                id: todayCalendar
                                objectName: "boardTodayCalendar"
                                readonly property var cal: todayPage.today.calendar || ({})
                                visible: !!cal.shown
                                Layout.fillWidth: true
                                Layout.topMargin: root.px(12)
                                Layout.leftMargin: root.px(20)
                                Layout.rightMargin: root.px(20)
                                spacing: root.px(4)
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: root.px(8)
                                    Txt {
                                        Layout.fillWidth: true
                                        text: todayCalendar.cal.heading || ""
                                        color: look.dim
                                        font.pixelSize: root.px(11)
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    KeyHint {
                                        objectName: "boardOpenCalendar"
                                        action: "boardOpenCalendar"
                                        label: todayCalendar.cal.open || ""
                                        onActivated: board.action("openCalendar", { key: "" })
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: calRows.implicitHeight + root.px(8)
                                    radius: theme.radius
                                    color: "transparent"
                                    border.width: 1
                                    border.color: Qt.alpha(theme.foreground, 0.12)
                                    ColumnLayout {
                                        id: calRows
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 0
                                        Txt {
                                            objectName: "boardTodayCalendarEmpty"
                                            visible: (todayCalendar.cal.rows || []).length === 0
                                            Layout.fillWidth: true
                                            Layout.margins: root.px(8)
                                            text: todayCalendar.cal.empty || ""
                                            color: look.dim
                                            wrapMode: Text.Wrap
                                        }
                                        Repeater {
                                            model: todayCalendar.cal.rows || []
                                            delegate: Item {
                                                id: calRow
                                                required property var modelData
                                                required property int index
                                                objectName: "boardCalendarRow" + index
                                                Layout.fillWidth: true
                                                implicitHeight: calLine.implicitHeight + root.px(8)
                                                Rectangle {
                                                    anchors.fill: parent
                                                    anchors.margins: 1
                                                    radius: theme.radius
                                                    color: calMouse.containsMouse ? Qt.alpha(theme.foreground, 0.06) : "transparent"
                                                }
                                                MouseArea {
                                                    id: calMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: board.action("openCalendar", { key: calRow.modelData.key })
                                                }
                                                RowLayout {
                                                    id: calLine
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    anchors.leftMargin: root.px(10)
                                                    anchors.rightMargin: root.px(10)
                                                    spacing: root.px(8)
                                                    Txt {
                                                        Layout.preferredWidth: root.px(110)
                                                        text: calRow.modelData.time || ""
                                                        color: calRow.modelData.tookPlace ? look.dim : theme.foreground
                                                        elide: Text.ElideRight
                                                    }
                                                    Rectangle {
                                                        readonly property color tint: calRow.modelData.color || theme.accent
                                                        Layout.preferredWidth: root.px(8)
                                                        Layout.preferredHeight: root.px(8)
                                                        radius: width / 2
                                                        color: calRow.modelData.unanswered ? "transparent" : tint
                                                        border.width: calRow.modelData.unanswered ? 1 : 0
                                                        border.color: tint
                                                    }
                                                    Txt {
                                                        Layout.fillWidth: true
                                                        text: calRow.modelData.title || ""
                                                        color: calRow.modelData.tookPlace ? look.dim : theme.foreground
                                                        elide: Text.ElideRight
                                                    }
                                                    Txt {
                                                        visible: text !== ""
                                                        Layout.maximumWidth: root.px(180)
                                                        text: calRow.modelData.trailing || ""
                                                        color: look.dim
                                                        font.pixelSize: root.px(12)
                                                        elide: Text.ElideRight
                                                    }
                                                    KeyHint {
                                                        objectName: "boardRespond" + calRow.index
                                                        visible: (calRow.modelData.respond || "") !== ""
                                                        button: true
                                                        action: "boardRespond"
                                                        label: calRow.modelData.respond || ""
                                                        onActivated: board.action("respondToday", { key: calRow.modelData.key })
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            // Today's tasks under the calendar's (board_tasks.go):
                            // a row for every overdue task and every task of
                            // today in a frame like the calendar's; a row
                            // opens the Tasks view on its task, "+N" and the
                            // heading's button the Today group.
                            ColumnLayout {
                                id: todayTasks
                                objectName: "boardTodayTasks"
                                readonly property var line: todayPage.today.tasks || ({})
                                visible: !!line.shown
                                Layout.fillWidth: true
                                Layout.topMargin: root.px(12)
                                Layout.leftMargin: root.px(20)
                                Layout.rightMargin: root.px(20)
                                spacing: root.px(4)
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: root.px(8)
                                    Txt {
                                        Layout.fillWidth: true
                                        text: todayTasks.line.heading || ""
                                        color: look.dim
                                        font.pixelSize: root.px(11)
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        objectName: "boardTasksMore"
                                        visible: text !== ""
                                        text: todayTasks.line.more || ""
                                        color: look.dim
                                        font.pixelSize: root.px(12)
                                    }
                                    KeyHint {
                                        objectName: "boardTasksOpen"
                                        action: "boardOpenTasks"
                                        label: todayTasks.line.open || ""
                                        onActivated: board.action("openTodayTasks", { task: "" })
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: taskRows.implicitHeight + root.px(8)
                                    radius: theme.radius
                                    color: "transparent"
                                    border.width: 1
                                    border.color: Qt.alpha(theme.foreground, 0.12)
                                    ColumnLayout {
                                        id: taskRows
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 0
                                        Repeater {
                                            model: todayTasks.line.rows || []
                                            delegate: Item {
                                                id: taskRow
                                                required property var modelData
                                                required property int index
                                                objectName: "boardTaskRow" + index
                                                Layout.fillWidth: true
                                                implicitHeight: taskLine.implicitHeight + root.px(8)
                                                Rectangle {
                                                    anchors.fill: parent
                                                    anchors.margins: 1
                                                    radius: theme.radius
                                                    color: taskMouse.containsMouse ? Qt.alpha(theme.foreground, 0.06) : "transparent"
                                                }
                                                Accessible.role: Accessible.Button
                                                Accessible.name: modelData.title || ""
                                                Accessible.onPressAction: board.action("openTodayTasks", { task: modelData.id })
                                                MouseArea {
                                                    id: taskMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: board.action("openTodayTasks", { task: taskRow.modelData.id })
                                                }
                                                RowLayout {
                                                    id: taskLine
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    anchors.leftMargin: root.px(10)
                                                    anchors.rightMargin: root.px(10)
                                                    spacing: root.px(8)
                                                    Rectangle {
                                                        readonly property color tint: taskRow.modelData.color || theme.accent
                                                        Layout.preferredWidth: root.px(8)
                                                        Layout.preferredHeight: root.px(8)
                                                        radius: width / 2
                                                        color: tint
                                                    }
                                                    Txt {
                                                        objectName: "boardTaskTitle" + taskRow.index
                                                        Layout.fillWidth: true
                                                        text: taskRow.modelData.title || ""
                                                        color: theme.foreground
                                                        elide: Text.ElideRight
                                                    }
                                                    Pill {
                                                        visible: (taskRow.modelData.list || "") !== ""
                                                        text: taskRow.modelData.list || ""
                                                        Layout.maximumWidth: root.px(160)
                                                    }
                                                    Txt {
                                                        objectName: "boardTaskDue" + taskRow.index
                                                        visible: text !== ""
                                                        text: taskRow.modelData.due || ""
                                                        color: taskRow.modelData.overdue ? look.danger : look.dim
                                                        font.pixelSize: root.px(12)
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            Flow {
                                Layout.fillWidth: true
                                Layout.margins: root.px(20)
                                spacing: root.px(10)
                                Repeater {
                                    model: todayPage.today.tiles || []
                                    delegate: Rectangle {
                                        id: tile
                                        required property var modelData
                                        objectName: "boardTile_" + (modelData.state || modelData.kind)
                                        width: root.px(132)
                                        height: tileLines.implicitHeight + root.px(20)
                                        radius: theme.radius
                                        color: modelData.hot ? Qt.alpha(look.danger, 0.06) : "transparent"
                                        border.width: 1
                                        border.color: Qt.alpha(theme.foreground, 0.12)
                                        ColumnLayout {
                                            id: tileLines
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            anchors.leftMargin: root.px(10)
                                            anchors.rightMargin: root.px(10)
                                            spacing: 0
                                            Txt {
                                                text: String(tile.modelData.count || 0)
                                                color: look.bright
                                                font.bold: true
                                                font.pixelSize: root.px(22)
                                            }
                                            Txt {
                                                Layout.fillWidth: true
                                                text: tile.modelData.title || ""
                                                color: look.dim
                                                elide: Text.ElideRight
                                            }
                                        }
                                        TipArea {
                                            anchors.fill: parent
                                            tip: tile.modelData.toolTip || ""
                                        }
                                    }
                                }
                            }
                        }
                        model: todayPage.today.items || []
                        delegate: BoardItem {
                            required property var modelData
                            width: ListView.view ? ListView.view.width : 0
                            entry: modelData
                        }
                        function showSelection() {
                            const items = model || []
                            for (let i = 0; i < items.length; ++i)
                                if (items[i].kind === "case" && items[i].row.id === root.selection) {
                                    positionViewAtIndex(i, ListView.Contain)
                                    return
                                }
                        }
                        Connections {
                            target: root
                            function onSelectionChanged() { todayList.showSelection() }
                        }
                    }

                    // Between the cases and the deadlines: dragged, kept.
                    PaneDivider {
                        objectName: "boardDueSplit"
                        visible: !root.navCollapsed
                        sizesAfter: true
                        size: root.dueWidth
                        minimum: root.dueMin
                        maximum: root.dueMax
                        onResized: function (size) { root.dueDragged = size }
                        onFinished: settings.setValue("pane-board-deadlines-width", root.dueDragged)
                        onReset: {
                            root.dueDragged = 0
                            settings.setValue("pane-board-deadlines-width", 0)
                        }
                    }

                    // The deadlines.
                    Flickable {
                        objectName: "boardDeadlines"
                        Layout.preferredWidth: root.navCollapsed ? -1 : root.dueWidth
                        Layout.fillWidth: root.navCollapsed
                        Layout.fillHeight: !root.navCollapsed
                        Layout.preferredHeight: root.navCollapsed ? Math.min(dueCard.implicitHeight + root.px(40), todayPage.height / 2) : -1
                        clip: true
                        contentWidth: width
                        contentHeight: dueCard.implicitHeight + root.px(40)
                        boundsBehavior: Flickable.StopAtBounds
                        Rectangle {
                            id: dueCard
                            x: root.px(14)
                            y: root.px(20)
                            width: parent.width - root.px(34)
                            implicitHeight: dueLines.implicitHeight + root.px(24)
                            height: implicitHeight
                            radius: theme.radius
                            color: "transparent"
                            border.width: 1
                            border.color: Qt.alpha(theme.foreground, 0.12)
                            ColumnLayout {
                                id: dueLines
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: root.px(12)
                                spacing: root.px(8)
                                Heading {
                                    text: root.texts.deadlines || ""
                                }
                                Txt {
                                    visible: (todayPage.today.dueGroups || []).length === 0
                                    Layout.fillWidth: true
                                    text: todayPage.today.dueEmpty || ""
                                    color: look.dim
                                    wrapMode: Text.Wrap
                                }
                                Repeater {
                                    model: todayPage.today.dueGroups || []
                                    delegate: ColumnLayout {
                                        id: group
                                        required property var modelData
                                        Layout.fillWidth: true
                                        spacing: root.px(4)
                                        Txt {
                                            text: group.modelData.title || ""
                                            color: group.modelData.overdue ? look.danger : look.dim
                                            font.pixelSize: root.px(11)
                                            font.bold: true
                                        }
                                        Repeater {
                                            model: group.modelData.items || []
                                            delegate: Rectangle {
                                                id: due
                                                required property var modelData
                                                objectName: "boardDue_" + modelData.caseId
                                                Layout.fillWidth: true
                                                implicitHeight: dueItem.implicitHeight + root.px(12)
                                                radius: theme.radius
                                                color: dueMouse.containsMouse || dueAdd.hovered || modelData.caseId === root.selection
                                                       ? Qt.alpha(theme.foreground, 0.06) : "transparent"
                                                ColumnLayout {
                                                    id: dueItem
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    anchors.leftMargin: root.px(8)
                                                    anchors.rightMargin: root.px(8) + dueCalendar.width
                                                    spacing: root.px(2)
                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        spacing: root.px(6)
                                                        Pill {
                                                            text: due.modelData.label || ""
                                                            tint: group.modelData.overdue ? look.danger : theme.accent
                                                            filled: true
                                                        }
                                                        Txt {
                                                            Layout.fillWidth: true
                                                            text: due.modelData.title || ""
                                                            color: theme.foreground
                                                            elide: Text.ElideRight
                                                        }
                                                    }
                                                    Txt {
                                                        visible: text !== ""
                                                        Layout.fillWidth: true
                                                        text: due.modelData.quote || ""
                                                        color: look.dim
                                                        font.italic: true
                                                        font.pixelSize: root.px(12)
                                                        wrapMode: Text.Wrap
                                                    }
                                                    Txt {
                                                        visible: text !== ""
                                                        text: due.modelData.person || ""
                                                        color: look.dim
                                                        font.pixelSize: root.px(11)
                                                    }
                                                }
                                                MouseArea {
                                                    id: dueMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: board.action("select", { id: due.modelData.caseId })
                                                }
                                                // Beside the deadline (board_deadline.go
                                                // dueRow): Add to Calendar… under the
                                                // pointer or on the selected case, In
                                                // Calendar (Show in Calendar) always.
                                                Row {
                                                    id: dueCalendar
                                                    anchors.right: parent.right
                                                    anchors.top: parent.top
                                                    anchors.margins: root.px(4)
                                                    KeyHint {
                                                        objectName: "boardDueAdd_" + due.modelData.caseId
                                                        visible: !!due.modelData.offered
                                                        id: dueAdd
                                                        opacity: dueMouse.containsMouse || dueAdd.hovered || due.modelData.caseId === root.selection ? 1 : 0
                                                        action: "boardAddToCalendar"
                                                        label: root.texts.addToCalendar || ""
                                                        onActivated: board.action("addToCalendar", { id: due.modelData.caseId })
                                                    }
                                                    KeyHint {
                                                        objectName: "boardDueEvent_" + due.modelData.caseId
                                                        visible: !!due.modelData.inCalendar
                                                        action: "boardShowInCalendar"
                                                        label: root.texts.inCalendar || ""
                                                        tip: (root.texts.inCalendar || "") + " · " + (root.texts.showInCalendar || "")
                                                        onActivated: board.action("showDeadlineEvent", { id: due.modelData.caseId })
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // The sliding panel of the Columns and the Today page
            // (board_panel_split: over the page, 42 % of it, 360–640).
            Rectangle {
                id: panel
                objectName: "boardPanel"
                visible: !!root.st.panelOpen
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: Math.min(parent.width, Math.max(root.px(360), Math.min(root.px(640), parent.width * 0.42)))
                color: theme.background
                Rule {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    width: 1
                }
                // The page under it takes no click through it.
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onWheel: function (wheel) { wheel.accepted = true }
                }
                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 1
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: root.px(40)
                        Layout.leftMargin: root.px(12)
                        Layout.rightMargin: root.px(12)
                        Item { Layout.fillWidth: true }
                        KeyHint {
                            objectName: "boardPanelClose"
                            action: "boardClose"
                            keys: "Esc"
                            label: root.texts.close || ""
                            onActivated: board.action("closePanel")
                        }
                    }
                    Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
                    BoardDetail {
                        id: panelDetail
                        objectName: "boardPanelDetail"
                        keyNames: root.keyNames
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                    }
                }
            }
        }
    }
}
