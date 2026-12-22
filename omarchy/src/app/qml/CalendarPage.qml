// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The Calendar, the window's third mode (ui/data/ui/calendar_page.blp,
// ui/internal/window/calendar.go): the header (Today, ‹ ›, the views, the
// title, the search and New Event), the sidebar, the banner, and the view
// on show or the page that says why there is none. Everything it draws is
// `calendar.state` (app/calendarbridge.h has its contract); everything it
// does is an action of `calendar`. Its keys go to calendar.KeyFor through
// the action "key" (calendar_keys.go): the window hands them over
// (keyPressed, enter, escape).
Item {
    id: root
    // The Calendar is the mode on show.
    property bool shown: false
    // A popover of the Calendar is open: the event's or the task's detail.
    readonly property bool popoverOpen: detailOpen || taskDetailOpen
    // A menu for the window's picker: Add Calendar…, "+N more".
    signal pickRequested(string purpose, string title, var items)
    // The keyboard goes back to the window (out of the search field).
    signal keyboardReleased()
    // ✦: the Assistant's panel beside the Calendar, or folded
    // (calendar_assistant.go revealCalendarAssistant); open while it shows.
    signal assistantPanelRequested()
    property bool assistantPanelOpen: false

    function px(n) { return Math.round(n * look.scale) }

    // A task's context menu in the picker: an item's id is its action and
    // the task ("taskEdit:<id>"), a done task's Done is marked.
    function openTaskMenu(row) {
        const items = []
        const menu = row.menu || []
        for (let i = 0; i < menu.length; i++) {
            const it = menu[i]
            items.push({ id: it.id + ":" + row.id, label: (it.checked ? "● " : "") + it.label, detail: "",
                         enabled: it.enabled, section: it.section, depth: 0 })
        }
        if (items.length > 0)
            root.pickRequested("taskMenu", row.title, items)
    }

    readonly property var st: calendar.state
    readonly property var texts: st.texts || ({})
    readonly property var metrics: st.metrics || ({})
    readonly property string page: st.page || ""
    readonly property bool narrow: width < px(720)
    // The sidebar's divider drags (PaneDivider.qml), in the Calendar and
    // in Tasks alike: the width the user gave is kept (Omarchy-only
    // setting pane-calendar-sidebar-width, 0 while never dragged) and held
    // within the page so that the view keeps sidebarRest; a double click
    // goes back to the width of its own.
    property int sidebarDragged: settings.value("pane-calendar-sidebar-width") || 0
    readonly property int sidebarOwn: px(240)
    readonly property int sidebarMin: px(160)
    readonly property int sidebarRest: px(400)
    readonly property int sidebarMax: Math.max(sidebarMin, Math.min(px(480), width - 1 - sidebarRest))
    readonly property int sidebarWidth: Math.max(sidebarMin, Math.min(sidebarMax, sidebarDragged > 0 ? sidebarDragged : sidebarOwn))
    // The Tasks view (calendar.tasks): no range to step through, its own
    // search, no type-to-search (its letters are keys of tasks.KeyFor).
    readonly property bool tasksView: page === "tasks"

    // The keys of calendar.KeyFor (ui/internal/calendar/keys.go,
    // CalendarKeys) as the hints show them. They are the Go table's, not
    // app/keytable's: the Calendar has no section there (nor in the sheet
    // under "?") yet.
    readonly property var keyNames: ({ today: "Ctrl+T", previous: "Ctrl+←", next: "Ctrl+→", newEvent: "Ctrl+Shift+N",
                                       search: "Ctrl+F" })
    function viewKey(index) { return "Ctrl+Shift+" + (index + 1) }
    readonly property var views: st.views || []
    readonly property string viewTitle: {
        for (let i = 0; i < views.length; ++i)
            if (views[i].nick === st.view)
                return views[i].title
        return ""
    }
    function cycleView() {
        for (let i = 0; i < views.length; ++i)
            if (views[i].nick === st.view) {
                calendar.action("setView", { view: views[(i + 1) % views.length].nick })
                return
            }
    }

    onShownChanged: {
        if (shown) {
            calendar.action("enter")
            root.keyboardReleased()
        } else {
            calendar.action("leave")
        }
    }
    Component.onCompleted: if (shown) calendar.action("enter")

    // --- the keys ------------------------------------------------------------

    // A key as calendar.KeyFor reads it on Linux (calendarPress): Ctrl and
    // Shift, never a key with Alt or Super; the digits by their physical
    // key on the number row (a Czech layout types +ěšč there).
    function keyArgs(event, inText) {
        const mods = event.modifiers
        if (mods & (Qt.AltModifier | Qt.MetaModifier))
            return null
        const a = { ctrl: (mods & Qt.ControlModifier) !== 0, shift: (mods & Qt.ShiftModifier) !== 0,
                    inText: inText, popoverOpen: root.popoverOpen }
        switch (event.key) {
        case Qt.Key_Left: a.special = "left"; return a
        case Qt.Key_Right: a.special = "right"; return a
        case Qt.Key_Up: a.special = "up"; return a
        case Qt.Key_Down: a.special = "down"; return a
        case Qt.Key_Return:
        case Qt.Key_Enter: a.special = "return"; return a
        case Qt.Key_Delete:
        case Qt.Key_Backspace: a.special = "delete"; return a
        case Qt.Key_Escape: a.special = "escape"; return a
        case Qt.Key_Space: a.special = "space"; return a
        }
        // xkb's keycodes 10–18 are the number row's 1–9.
        if (a.ctrl && event.nativeScanCode >= 10 && event.nativeScanCode <= 18)
            a.char = String(event.nativeScanCode - 9)
        else if (event.key >= Qt.Key_A && event.key <= Qt.Key_Z)
            a.char = String.fromCharCode(event.key).toLowerCase()
        else if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9)
            a.char = String.fromCharCode(event.key)
        else if (event.text.length === 1 && event.text.charCodeAt(0) > 32)
            a.char = event.text.toLowerCase()
        else
            return null
        return a
    }
    function sendKey(event, inText) {
        const a = keyArgs(event, inText)
        return a !== null && calendar.action("key", a)
    }
    // A key while the keyboard rests on the window: the calendar's, or
    // else a character starts the search with it (the search bar's key
    // capture of the GTK client).
    function keyPressed(event) {
        if (sendKey(event, false))
            return true
        const plain = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) === 0
        if (plain && !root.tasksView && event.text.length === 1 && event.text.trim() !== "" && event.text.charCodeAt(0) > 32) {
            startSearch(event.text)
            return true
        }
        return false
    }
    // Enter and Escape come through the window's own keys.
    function pressEnter() {
        return calendar.action("key", { special: "return", ctrl: false, shift: false, inText: false, popoverOpen: root.popoverOpen })
    }
    function pressEscape() {
        if (calendar.action("key", { special: "escape", ctrl: false, shift: false, inText: false, popoverOpen: root.popoverOpen }))
            return true
        // An empty search line that was opened goes again.
        if (searchOpen && field.text === "") {
            closeSearch()
            return true
        }
        return false
    }

    // --- the search ----------------------------------------------------------

    property bool searchOpen: false
    function startSearch(initial) {
        searchOpen = true
        if (initial !== undefined && initial !== "") {
            field.text = field.text + initial
            calendar.action("search", { text: field.text })
        }
        field.forceActiveFocus()
        if (initial === undefined)
            field.selectAll()
    }
    function closeSearch() {
        searchOpen = false
        if (field.text !== "") {
            field.text = ""
            calendar.action("clearSearch")
        }
        root.keyboardReleased()
    }
    // Escape or a view ended the search: the field empties.
    readonly property string searchText: st.search ? st.search.text : ""
    onSearchTextChanged: {
        if (searchText === "" && field.text !== "") {
            field.text = ""
            searchOpen = false
            if (field.activeFocus)
                root.keyboardReleased()
        }
    }

    function runEmptyAction() {
        const e = st.empty || {}
        if (e.action === "turnOnSync")
            calendar.action("turnOnSync", { account: e.account })
        else if (e.action === "openPreferences")
            mail.openPreferences()
    }
    function addCalendar() {
        const s = st.sidebar || {}
        root.pickRequested("calendarAdd", s.addCalendar || "", [
            { id: "caldav", label: s.addCalDAV || "", detail: "", enabled: true, section: false },
            { id: "microsoft", label: s.syncMicrosoft || "", detail: "", enabled: true, section: false }
        ])
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: !!root.st.started

        // The header.
        RowLayout {
            objectName: "calendarHeader"
            Layout.fillWidth: true
            Layout.preferredHeight: root.px(48)
            Layout.leftMargin: root.px(16)
            Layout.rightMargin: root.px(16)
            spacing: root.px(actionStyle.icons ? 6 : 16)

            KeyHint {
                objectName: "calendarToday"
                visible: !root.tasksView
                action: "calToday"
                keys: root.keyNames.today
                label: root.texts.today || ""
                enabled_: !root.tasksView
                onActivated: calendar.action("today")
            }
            KeyHint {
                objectName: "calendarPrevious"
                visible: !root.tasksView
                action: "calPrevious"
                keys: root.keyNames.previous
                label: root.texts.previous || ""
                enabled_: !root.tasksView
                onActivated: calendar.action("previous")
            }
            KeyHint {
                objectName: "calendarNext"
                visible: !root.tasksView
                action: "calNext"
                keys: root.keyNames.next
                label: root.texts.next || ""
                enabled_: !root.tasksView
                onActivated: calendar.action("next")
            }

            // The views: a row of toggles under the pointer, each key in
            // its tooltip.
            Row {
                objectName: "calendarViews"
                visible: actionStyle.icons && !root.tasksView
                Layout.leftMargin: root.px(10)
                spacing: -1
                Repeater {
                    model: root.views
                    delegate: PushButton {
                        required property var modelData
                        required property int index
                        objectName: "calendarView_" + modelData.nick
                        text: modelData.title
                        keys: root.viewKey(index)
                        active: root.st.view === modelData.nick
                        implicitWidth: Math.max(Math.round(64 * look.scale), Math.ceil(contentItem.implicitWidth) + leftPadding + rightPadding)
                        leftPadding: Math.round(12 * look.scale)
                        rightPadding: Math.round(12 * look.scale)
                        onClicked: calendar.action("setView", { view: modelData.nick })
                    }
                }
            }
            // In the text look one hint: the view on show, a click the
            // next one (as Mail's filter hint cycles).
            KeyHint {
                objectName: "calendarViewHint"
                visible: !actionStyle.icons && label !== "" && !root.tasksView
                keys: root.viewKey(0) + "–" + (root.views.length || 4)
                label: root.viewTitle
                onActivated: root.cycleView()
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: root.px(10)
                spacing: 0
                Txt {
                    objectName: "calendarTitle"
                    Layout.fillWidth: true
                    text: root.st.title || ""
                    color: look.bright
                    font.bold: true
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                Txt {
                    objectName: "calendarSubtitle"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.st.subtitle || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
            }

            KeyHint {
                objectName: "calendarSearch"
                action: "search"
                keys: root.keyNames.search
                label: root.tasksView ? qsTr("Search Tasks") : root.texts.searchEvents || ""
                onActivated: root.searchOpen && field.activeFocus ? root.closeSearch() : root.startSearch()
            }
            KeyHint {
                objectName: "calendarNewEvent"
                visible: !root.tasksView
                action: "calNewEvent"
                keys: root.keyNames.newEvent
                label: root.texts.newEvent || ""
                onActivated: calendar.action("newEvent")
            }
            KeyHint {
                objectName: "tasksNewTask"
                visible: root.tasksView
                action: "calNewEvent"
                keys: root.keyNames.newEvent
                label: root.tasksState.texts ? root.tasksState.texts.newTask || "" : ""
                onActivated: calendar.action("tasksNew")
            }
            // ✦ (calendar_page.blp calendar_assistant_button): shown while
            // the Assistant's panel may be shown; Alt+A as in Mail.
            KeyHint {
                objectName: "calendarAssistant"
                visible: assistant.panel.shown === true
                action: "assistantPanel"
                keys: mail.keyOf("assistantPanel")
                label: root.assistantPanelOpen ? assistant.panel.hide || "" : assistant.panel.show || ""
                onActivated: root.assistantPanelRequested()
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            CalendarSidebar {
                objectName: "calendarSidebar"
                visible: !root.narrow
                Layout.preferredWidth: root.sidebarWidth
                Layout.fillHeight: true
                model: root.st.sidebar || ({})
                texts: root.texts
                tasks: root.tasksState.sidebar || ({})
                tasksShown: root.tasksView
                onAddCalendarRequested: root.addCalendar()
            }
            PaneDivider {
                objectName: "calendarSidebarSplit"
                visible: !root.narrow
                size: root.sidebarWidth
                minimum: root.sidebarMin
                maximum: root.sidebarMax
                onResized: function (size) { root.sidebarDragged = size }
                onFinished: settings.setValue("pane-calendar-sidebar-width", root.sidebarDragged)
                onReset: {
                    root.sidebarDragged = 0
                    settings.setValue("pane-calendar-sidebar-width", 0)
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // The search: a line to type on, as Mail's.
                RowLayout {
                    visible: root.searchOpen || root.searchText !== ""
                    Layout.fillWidth: true
                    Layout.leftMargin: root.px(16)
                    Layout.rightMargin: root.px(16)
                    Layout.topMargin: root.px(6)
                    Layout.bottomMargin: root.px(6)
                    spacing: root.px(10)
                    Txt {
                        visible: actionStyle.iconFamily !== ""
                        text: ""
                        font.family: actionStyle.iconFamily
                        color: look.dim
                    }
                    Item {
                        Layout.fillWidth: true
                        implicitHeight: root.px(26)
                        TextInput {
                            id: field
                            objectName: "calendarSearchField"
                            anchors.fill: parent
                            verticalAlignment: TextInput.AlignVCenter
                            clip: true
                            selectByMouse: true
                            color: look.bright
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            font.family: "monospace"
                            font.pixelSize: root.px(13)
                            onTextEdited: calendar.action("search", { text: text })
                            // The calendar's keys first (Ctrl+T, Escape
                            // that ends the search…), as the text's.
                            Keys.onPressed: function (event) {
                                // Escape ends the search (clearSearch) and
                                // leaves the field.
                                if (event.key === Qt.Key_Escape) {
                                    root.closeSearch()
                                    event.accepted = true
                                    return
                                }
                                if (root.sendKey(event, true)) {
                                    event.accepted = true
                                    return
                                }
                                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                                        || event.key === Qt.Key_Down) {
                                    root.keyboardReleased()
                                    event.accepted = true
                                }
                            }
                        }
                        Txt {
                            objectName: "calendarSearchPlaceholder"
                            visible: field.text === ""
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            text: root.tasksView ? qsTr("Search Tasks") : root.texts.searchEvents || ""
                            color: look.dim
                            elide: Text.ElideRight
                        }
                        Rule {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: field.activeFocus ? theme.accent : look.line
                        }
                    }
                    Txt {
                        visible: !!(root.st.search && root.st.search.pending)
                        text: "…"
                        color: look.dim
                    }
                }
                Rule {
                    visible: root.searchOpen || root.searchText !== ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                }

                // The banner: the calendars cannot be reached.
                Rectangle {
                    objectName: "calendarBanner"
                    visible: !!(root.st.banner && root.st.banner.shown)
                    Layout.fillWidth: true
                    Layout.preferredHeight: bannerText.implicitHeight + root.px(16)
                    color: look.raised
                    Txt {
                        id: bannerText
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: root.px(20)
                        anchors.rightMargin: root.px(20)
                        text: root.st.banner ? root.st.banner.text : ""
                        color: look.bright
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                }
                Rule {
                    visible: !!(root.st.banner && root.st.banner.shown)
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                }

                // The view on show.
                Item {
                    id: viewArea
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Loader {
                        anchors.fill: parent
                        active: root.page === "week"
                        sourceComponent: CalendarWeek {
                            objectName: "calendarWeek"
                            grid: root.st.week
                            metrics: root.metrics
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: root.page === "day"
                        sourceComponent: CalendarWeek {
                            objectName: "calendarDay"
                            grid: root.st.day
                            metrics: root.metrics
                            dayView: true
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: root.page === "month"
                        sourceComponent: CalendarMonth {
                            objectName: "calendarMonth"
                            month: root.st.month
                            metrics: root.metrics
                            onMoreRequested: function (heading, items) { root.pickRequested("calendarMore", heading, items) }
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: root.page === "agenda"
                        sourceComponent: CalendarAgenda {
                            objectName: "calendarAgenda"
                            list: root.st.agenda
                            metrics: root.metrics
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: root.tasksView
                        sourceComponent: CalendarTasks {
                            objectName: "calendarTasks"
                            tasks: root.tasksState
                            onKeyboardReleased: root.keyboardReleased()
                            onMenuRequested: function (row) { root.openTaskMenu(row) }
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: root.page === "search"
                        sourceComponent: CalendarAgenda {
                            objectName: "calendarResults"
                            list: root.st.results
                            metrics: root.metrics
                        }
                    }

                    // Why there is no view: no account, no daemon, the
                    // calendars loading, the sync turned off.
                    Item {
                        objectName: "calendarEmpty"
                        visible: root.page === "empty"
                        anchors.fill: parent
                        ColumnLayout {
                            anchors.centerIn: parent
                            width: Math.min(parent.width - root.px(48), root.px(460))
                            spacing: root.px(12)
                            Txt {
                                objectName: "calendarEmptyTitle"
                                text: root.st.empty ? root.st.empty.title : ""
                                color: look.bright
                                font.bold: true
                                font.pixelSize: root.px(18)
                                wrapMode: Text.Wrap
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                            }
                            Txt {
                                objectName: "calendarEmptyBody"
                                visible: text !== ""
                                text: root.st.empty ? root.st.empty.body : ""
                                color: look.dim
                                wrapMode: Text.Wrap
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                            }
                            KeyHint {
                                objectName: "calendarEmptyButton"
                                visible: label !== ""
                                button: true
                                primary: true
                                keys: ""
                                label: root.st.empty ? root.st.empty.button : ""
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: root.px(8)
                                onActivated: root.runEmptyAction()
                            }
                        }
                    }
                }
            }
        }
    }
    // --- the task's detail -------------------------------------------------------

    // calendar.tasks and calendar.taskDetail (gobridge/tasks.go): the
    // detail stands beside the task's row or line, else in the upper third.
    readonly property var tasksState: calendar.tasks || ({})
    readonly property var taskDetail: calendar.taskDetail || ({})
    readonly property bool taskDetailOpen: !!taskDetail.open && shown
    property rect taskAnchor: Qt.rect(0, 0, 0, 0)
    property bool taskAnchored: false
    function findTask(item, id) {
        for (let i = 0; i < item.children.length; ++i) {
            const c = item.children[i]
            if (!c.visible)
                continue
            if (c.objectName === "taskRow" && c.modelData && c.modelData.id === id)
                return c
            if (c.objectName === "calendarTaskLine" && c.line && c.line.id === id)
                return c
            const found = findTask(c, id)
            if (found)
                return found
        }
        return null
    }
    function placeTaskDetail() {
        if (!taskDetailOpen)
            return
        const found = taskDetail.id ? findTask(viewArea, taskDetail.id) : null
        if (found) {
            const at = found.mapToItem(viewArea, 0, 0)
            if (at.y + found.height > 0 && at.y < viewArea.height) {
                const r = found.mapToItem(root, 0, 0)
                taskAnchor = Qt.rect(r.x, r.y, found.width, found.height)
                taskAnchored = true
                return
            }
        }
        taskAnchored = false
    }
    onTaskDetailOpenChanged: Qt.callLater(placeTaskDetail)
    MouseArea {
        objectName: "taskDetailBeside"
        anchors.fill: parent
        z: 10
        visible: taskCard.visible
        onPressed: function (mouse) {
            calendar.action("taskDetailClose")
            mouse.accepted = false
        }
    }
    TaskDetail {
        id: taskCard
        objectName: "taskDetail"
        z: 11
        visible: root.taskDetailOpen
        detail: root.taskDetail
        width: implicitWidth
        height: implicitHeight
        maxHeight: root.height - 2 * root.px(8)
        readonly property real margin: root.px(8)
        function clampX(v) { return Math.max(margin, Math.min(root.width - width - margin, v)) }
        function clampY(v) { return Math.max(margin, Math.min(root.height - height - margin, v)) }
        readonly property bool beside: root.taskAnchor.x + root.taskAnchor.width + margin + width <= root.width - margin
        x: {
            const r = root.taskAnchor
            if (!root.taskAnchored) {
                const p = viewArea.mapToItem(root, 0, 0)
                return clampX(p.x + (viewArea.width - width) / 2)
            }
            return beside ? r.x + r.width + margin : clampX(r.x + r.width - width)
        }
        y: {
            const r = root.taskAnchor
            if (!root.taskAnchored) {
                const p = viewArea.mapToItem(root, 0, 0)
                return clampY(p.y + viewArea.height / 3 - height / 3)
            }
            if (beside)
                return clampY(r.y)
            if (r.y + r.height + margin + height <= root.height - margin)
                return r.y + r.height + margin
            return clampY(r.y - margin - height)
        }
    }

    // --- the detail ------------------------------------------------------------

    // calendar.detail: one at a time, beside the occurrence it points at
    // (the block, bar, pill or row with its key), else in the content's
    // upper third, as the GTK client's popover.
    readonly property var detail: calendar.detail || ({})
    readonly property bool detailOpen: !!detail.open && shown
    property rect detailAnchor: Qt.rect(0, 0, 0, 0)
    property bool detailAnchored: false

    readonly property var occurrenceNames: ["calendarBlock", "calendarAllDayBar", "calendarMonthPill", "calendarMonthBar",
                                            "calendarListRow"]
    function findOccurrence(item, key) {
        for (let i = 0; i < item.children.length; ++i) {
            const c = item.children[i]
            if (!c.visible)
                continue
            if (occurrenceNames.indexOf(c.objectName) >= 0 && c.modelData && c.modelData.key === key)
                return c
            const found = findOccurrence(c, key)
            if (found)
                return found
        }
        return null
    }
    function placeDetail() {
        if (!detailOpen)
            return
        const found = detail.key ? findOccurrence(viewArea, detail.key) : null
        if (found) {
            const at = found.mapToItem(viewArea, 0, 0)
            // Out of the viewport (scrolled away): the upper third.
            if (at.y + found.height > 0 && at.y < viewArea.height && at.x + found.width > 0 && at.x < viewArea.width) {
                const r = found.mapToItem(root, 0, 0)
                const top = Math.max(r.y, viewArea.mapToItem(root, 0, 0).y)
                detailAnchor = Qt.rect(r.x, top, found.width, Math.max(1, Math.min(found.height, r.y + found.height - top)))
                detailAnchored = true
                return
            }
        }
        detailAnchored = false
    }
    onDetailOpenChanged: Qt.callLater(placeDetail)
    onWidthChanged: Qt.callLater(placeDetail)
    onHeightChanged: Qt.callLater(placeDetail)
    Connections {
        target: calendar
        // Another occurrence's detail, or the views drawn anew.
        function onDetailChanged() { Qt.callLater(root.placeDetail) }
        function onTaskDetailChanged() { Qt.callLater(root.placeTaskDetail) }
    }

    // A click beside the card closes it; the click goes on to what is
    // under it (another occurrence opens its own).
    MouseArea {
        objectName: "calendarDetailBeside"
        anchors.fill: parent
        z: 10
        visible: detailCard.visible
        onPressed: function (mouse) {
            calendar.action("closeDetail")
            mouse.accepted = false
        }
    }
    CalendarDetail {
        id: detailCard
        objectName: "calendarDetail"
        z: 11
        // Down while one of its questions is up (detail.asking).
        visible: root.detailOpen && !root.detail.asking
        detail: root.detail
        width: implicitWidth
        height: implicitHeight
        maxHeight: root.height - 2 * root.px(8)
        readonly property real margin: root.px(8)
        readonly property real gap: root.px(6)
        readonly property rect room: {
            const p = viewArea.mapToItem(root, 0, 0)
            return Qt.rect(p.x, p.y, viewArea.width, viewArea.height)
        }
        function clampX(v) { return Math.max(margin, Math.min(root.width - width - margin, v)) }
        function clampY(v) { return Math.max(margin, Math.min(root.height - height - margin, v)) }
        x: {
            const r = root.detailAnchor
            if (!root.detailAnchored)
                return clampX(room.x + (room.width - width) / 2)
            if (r.x + r.width + gap + width <= root.width - margin)
                return r.x + r.width + gap
            if (r.x - gap - width >= margin)
                return r.x - gap - width
            return clampX(r.x + (r.width - width) / 2)
        }
        y: {
            const r = root.detailAnchor
            if (!root.detailAnchored)
                return clampY(room.y + room.height / 3 - height / 3)
            const beside = r.x + r.width + gap + width <= root.width - margin || r.x - gap - width >= margin
            // Beside it: level with its top; else under it, or over it.
            if (beside)
                return clampY(r.y)
            if (r.y + r.height + gap + height <= root.height - margin)
                return r.y + r.height + gap
            return clampY(r.y - gap - height)
        }
    }
}
