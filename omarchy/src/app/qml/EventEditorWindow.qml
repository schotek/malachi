// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The New Event / Edit Event window (event_editor.go, event_editor.blp,
// 760×800, not modal): made while `calendar.editor` is open and drawn
// from it (app/calendarbridge.h has its contract). Every rule is the GTK
// client's Go code behind the bridge: what is typed and chosen goes back
// as actions, and the editor's state comes back. The title, the place and
// the notes are written into their fields only when the editor's serial
// changes (a new editor), the attendee field whenever attendeePending
// differs from what it shows.
//
// The rows are the GTK form's: the title; Calendar and All Day; Start and
// End (date, hour:minute, the zone); Repeat (Custom…) and Except; Location
// and the video call; Attendees, their availability and Next Free Slot;
// Alert; Notes; the attachments. The foot: the errors (with Reload Event
// after a conflict), Delete, what the foot says, Cancel and Save.
//
// The keys: Ctrl+Enter saves, Ctrl+S saves when the editor allows it,
// Enter in the title saves, Escape closes (with the question on unsaved
// changes); a menu (the calendars, Repeat, Alert, the video call) is the
// window's picker: j k or the arrows, Enter, Escape. The editor's
// questions are asked over it.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: ew
    objectName: "eventEditorWindow"
    // A window of its own, not the main window's transient child: the main
    // window's Shortcuts (Escape, Return, the letters) also match in its
    // transient windows (Qt 6.8+), and would take these keys away.
    transientParent: null
    readonly property var ed: calendar.editor
    readonly property var texts: ed.texts || ({})
    readonly property var labels: ed.labels || ({})
    readonly property var metrics: ed.metrics || ({})
    readonly property int labelWidth: px(metrics.labelWidth || 110)
    readonly property bool saving: !!ed.saving
    // The keys as the hints show them (Ctrl+Enter as the yes of every
    // window of this client; Ctrl+S the GTK editor's).
    readonly property var keyNames: ({ save: "Ctrl+Enter", saveKey: "Ctrl+S", close: "Esc" })

    width: px(760)
    height: px(800)
    minimumWidth: px(560)
    minimumHeight: px(420)
    visible: true
    title: ed.windowTitle || ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    // The window's close button is Cancel: the editor decides (it may ask).
    onClosing: function (close) {
        close.accepted = false
        calendar.action("editorClose")
    }

    // --- what the host calls -------------------------------------------------

    function bringUp() {
        ew.show()
        ew.raise()
        ew.requestActivate()
    }
    function ask(question) {
        editorQuestion.show(question)
        sink.forceActiveFocus()
    }
    function withdraw(id) { editorQuestion.withdraw(id) }

    // --- the editor's state into the fields ------------------------------------

    property int shownSerial: -1
    property bool writing: false
    function sync() {
        if (!ed.open)
            return
        writing = true
        if (ed.serial !== shownSerial) {
            shownSerial = ed.serial
            titleEntry.text = ed.title || ""
            locationEntry.text = ed.location || ""
            notes.text = ed.notes || ""
            titleEntry.input.forceActiveFocus()
        }
        const pending = ed.attendeePending || ""
        if (attendeeInput.text !== pending)
            attendeeInput.text = pending
        writing = false
    }
    Connections {
        target: calendar
        function onEditorChanged() { ew.sync() }
    }
    Component.onCompleted: {
        sync()
        bringUp()
    }

    // A problem of the last Save on its row.
    function problem(kinds) {
        const list = ed.problems || []
        for (let i = 0; i < list.length; ++i)
            if (kinds.indexOf(list[i].kind) >= 0)
                return true
        return false
    }

    // --- the menus: the window's picker --------------------------------------

    // The menu's cursor starts on what is chosen.
    function showPicker(purpose, title, items, chosen) {
        if (!picker.show(purpose, title, items))
            return
        for (let i = 0; i < items.length; ++i)
            if (items[i].id === chosen)
                picker.current = i
        sink.forceActiveFocus()
    }
    function chooseCalendar() {
        const items = (ed.calendars || []).map(c => ({ id: c.id, label: c.title, enabled: true, section: false }))
        showPicker("calendar", labels.calendar || "", items, ed.calendar)
    }
    function chooseRepeat() {
        const items = (ed.repeats || []).map(r => ({ id: r.id, label: r.title, enabled: true, section: r.id === "custom" }))
        showPicker("repeat", labels.repeat || "", items, ed.repeat)
    }
    function chooseAlert() {
        const items = (ed.alerts || []).map(a => ({ id: String(a.minutes), label: a.title, enabled: true, section: false }))
        showPicker("alert", labels.alert || "", items, String(ed.alert))
    }
    function chooseVideo() {
        const v = ed.video || {}
        const items = (v.providers || []).map(p => ({ id: "provider:" + p.id, label: p.title, enabled: true, section: false }))
        items.push({ id: "paste", label: texts.pasteLink || "", enabled: true, section: items.length > 0 })
        if (v.mode && v.mode !== "none")
            items.push({ id: "remove", label: texts.remove || "", enabled: true, section: true })
        showPicker("video", texts.addVideoCall || "", items)
    }
    function picked(purpose, id) {
        switch (purpose) {
        case "calendar":
            calendar.action("editorSetCalendar", { calendar: id })
            break
        case "repeat":
            calendar.action("editorSetRepeat", { repeat: id })
            break
        case "alert":
            calendar.action("editorSetAlert", { minutes: parseInt(id, 10) })
            break
        case "video":
            if (id === "paste")
                Qt.callLater(ew.askLink)
            else if (id === "remove")
                calendar.action("editorSetVideoCall", { mode: "none" })
            else if (id.indexOf("provider:") === 0)
                calendar.action("editorSetVideoCall", { mode: "create", provider: id.substring(9) })
            break
        }
    }
    function askLink() {
        linkInput.text = (ed.video && ed.video.mode === "link") ? (ed.video.url || "") : ""
        linkPopup.refused = false
        linkPopup.open()
    }

    // --- the actions of the foot and the keys -------------------------------

    function save() {
        if (!editorQuestion.open && !ew.saving)
            calendar.action("editorSave")
    }
    function pressEscape() {
        if (editorQuestion.open)
            editorQuestion.cancel()
        else if (picker.open)
            picker.close()
        else
            calendar.action("editorClose")
    }

    // Files to attach: the desktop's dialog, made with the first use.
    function attach() {
        files.active = true
        files.item.dialog.open()
    }
    Loader {
        id: files
        active: false
        sourceComponent: Item {
            property alias dialog: dialog
            FileDialog {
                id: dialog
                fileMode: FileDialog.OpenFiles
                onAccepted: {
                    for (let i = 0; i < selectedFiles.length; ++i) {
                        const url = selectedFiles[i].toString()
                        if (url.indexOf("file://") === 0)
                            calendar.action("editorAttach", { path: decodeURIComponent(url.substring(7)) })
                    }
                }
            }
        }
    }

    // --- pieces of the form ----------------------------------------------------

    // A label of a row: right-aligned in the labels' width.
    component RowLabel: Txt {
        property bool error: false
        Layout.preferredWidth: Math.round(((calendar.editor.metrics || {}).labelWidth || 110) * look.scale)
        Layout.alignment: Qt.AlignRight | Qt.AlignTop
        Layout.topMargin: Math.round(6 * look.scale)
        horizontalAlignment: Text.AlignRight
        color: error ? look.danger : look.dim
        elide: Text.ElideRight
    }
    // A field of one line.
    component LineEntry: Rectangle {
        id: entry
        property alias input: field
        property alias text: field.text
        property string placeholder: ""
        property bool error: false
        signal edited(string text)
        Layout.fillWidth: true
        Layout.preferredHeight: Math.round(30 * look.scale)
        radius: theme.radius
        color: "transparent"
        border.width: field.activeFocus || error ? 2 : 1
        border.color: error ? look.danger : field.activeFocus ? theme.accent : look.line
        TextInput {
            id: field
            anchors.fill: parent
            anchors.leftMargin: Math.round(10 * look.scale)
            anchors.rightMargin: Math.round(10 * look.scale)
            verticalAlignment: TextInput.AlignVCenter
            font.family: "monospace"
            font.pixelSize: Math.round(13 * look.scale)
            color: look.bright
            selectionColor: look.selection
            selectedTextColor: look.bright
            clip: true
            selectByMouse: true
            activeFocusOnTab: true
            onTextEdited: entry.edited(text)
            Txt {
                visible: field.text === "" && entry.placeholder !== ""
                anchors.fill: parent
                verticalAlignment: Text.AlignVCenter
                text: entry.placeholder
                color: look.dim
                font: field.font
                elide: Text.ElideRight
            }
        }
    }
    // A button that opens a menu or a popover: what is chosen, and ▾.
    component DropButton: Rectangle {
        id: drop
        property string text: ""
        property string swatch: ""
        property bool error: false
        property bool editable: true
        property bool arrow: true
        signal clicked()
        implicitWidth: Math.max(Math.round(120 * look.scale), dropLine.implicitWidth + Math.round(20 * look.scale))
        implicitHeight: Math.round(30 * look.scale)
        radius: theme.radius
        color: dropArea.containsMouse && editable ? look.raised : "transparent"
        border.width: activeFocus || error ? 2 : 1
        border.color: error ? look.danger : activeFocus ? theme.accent : dropArea.containsMouse && editable ? look.dim : look.line
        opacity: editable ? 1 : 0.55
        activeFocusOnTab: editable
        Accessible.role: Accessible.ComboBox
        Accessible.name: text
        Accessible.onPressAction: if (drop.editable) drop.clicked()
        Keys.onSpacePressed: if (drop.editable) drop.clicked()
        RowLayout {
            id: dropLine
            anchors.fill: parent
            anchors.leftMargin: Math.round(10 * look.scale)
            anchors.rightMargin: Math.round(10 * look.scale)
            spacing: Math.round(8 * look.scale)
            Rectangle {
                visible: drop.swatch !== ""
                Layout.preferredWidth: Math.round(10 * look.scale)
                Layout.preferredHeight: Math.round(10 * look.scale)
                radius: width / 2
                color: drop.swatch !== "" ? drop.swatch : "transparent"
            }
            Txt {
                Layout.fillWidth: true
                text: drop.text
                color: look.bright
                elide: Text.ElideRight
            }
            Txt {
                visible: drop.arrow
                text: "▾"
                color: look.dim
            }
        }
        MouseArea {
            id: dropArea
            anchors.fill: parent
            hoverEnabled: true
            enabled: drop.editable
            cursorShape: Qt.PointingHandCursor
            onClicked: {
                drop.forceActiveFocus()
                drop.clicked()
            }
        }
    }
    // A capsule with ×: an attendee, a day left out of the series.
    component Capsule: Rectangle {
        id: capsule
        property string text: ""
        property string tip: ""
        property bool valid: true
        property string removeTip: ""
        signal removed()
        implicitWidth: Math.min(Math.round(320 * look.scale), capsuleLine.implicitWidth + Math.round(16 * look.scale))
        implicitHeight: Math.round(24 * look.scale)
        radius: Math.min(Math.round(12 * look.scale), theme.radius + 2)
        color: valid ? look.raised : Qt.alpha(look.danger, 0.16)
        border.width: 1
        border.color: valid ? look.line : look.danger
        TipArea {
            anchors.fill: parent
            tip: capsule.tip
        }
        RowLayout {
            id: capsuleLine
            anchors.fill: parent
            anchors.leftMargin: Math.round(8 * look.scale)
            anchors.rightMargin: Math.round(8 * look.scale)
            spacing: Math.round(6 * look.scale)
            Txt {
                Layout.fillWidth: true
                text: capsule.text
                color: capsule.valid ? theme.foreground : look.danger
                elide: Text.ElideMiddle
            }
            Txt {
                text: "×"
                color: removeArea.containsMouse ? look.bright : look.dim
                Accessible.role: Accessible.Button
                Accessible.name: capsule.removeTip
                Accessible.onPressAction: capsule.removed()
                MouseArea {
                    id: removeArea
                    anchors.fill: parent
                    anchors.margins: -Math.round(5 * look.scale)
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: capsule.removed()
                }
            }
        }
    }

    // --- the window ------------------------------------------------------------

    Item {
        id: keysRoot
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        // The keys every field leaves: the window's.
        Keys.onPressed: function (event) {
            const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
            if (editorQuestion.open) {
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    editorQuestion.accept()
                else if (event.key === Qt.Key_Escape)
                    editorQuestion.cancel()
                event.accepted = true
                return
            }
            if (picker.open) {
                if (event.key === Qt.Key_Down || event.key === Qt.Key_J)
                    picker.move(1)
                else if (event.key === Qt.Key_Up || event.key === Qt.Key_K)
                    picker.move(-1)
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    picker.accept()
                else if (event.key === Qt.Key_Escape)
                    picker.close()
                event.accepted = true
                return
            }
            if (event.key === Qt.Key_Escape) {
                ew.pressEscape()
                event.accepted = true
            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (ctrl || titleEntry.input.activeFocus)) {
                // Ctrl+Enter anywhere, Enter in the title (the primary).
                ew.save()
                event.accepted = true
            } else if (ctrl && event.key === Qt.Key_S) {
                calendar.action("editorSaveKey")
                event.accepted = true
            }
        }

        // Where the keyboard rests while a question or a menu is up.
        Item {
            id: sink
            focus: true
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The header: the window's title, ✦ Find Free Slot, Attach.
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: ew.px(48)
                Layout.leftMargin: ew.px(24)
                Layout.rightMargin: ew.px(24)
                spacing: ew.px(actionStyle.icons ? 10 : 20)
                Txt {
                    objectName: "eventEditorHeading"
                    Layout.fillWidth: true
                    text: ew.ed.windowTitle || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: ew.px(15)
                    elide: Text.ElideRight
                }
                KeyHint {
                    objectName: "eventEditorFindSlot"
                    visible: label !== ""
                    action: "calFindSlot"
                    keys: ""
                    label: ew.texts.nextFreeSlot || ""
                    enabled_: !!ew.ed.findFreeSlot && !ew.saving
                    onActivated: calendar.action("editorNextFreeSlot")
                }
                KeyHint {
                    objectName: "eventEditorAttach"
                    visible: label !== ""
                    action: "calAttach"
                    keys: ""
                    label: ew.texts.attach || ""
                    enabled_: !!ew.ed.canAttach && !ew.saving
                    onActivated: ew.attach()
                }
            }
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

            Flickable {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: form.implicitHeight + ew.px(36)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                GridLayout {
                    id: form
                    x: ew.px(24)
                    y: ew.px(18)
                    width: scroller.width - ew.px(48)
                    columns: 2
                    columnSpacing: ew.px(12)
                    rowSpacing: ew.px(10)

                    // The title, across the form.
                    LineEntry {
                        id: titleEntry
                        objectName: "eventEditorTitle"
                        Layout.row: 0
                        Layout.column: 0
                        Layout.columnSpan: 2
                        Layout.preferredHeight: ew.px(36)
                        placeholder: ew.texts.titlePlaceholder || ""
                        error: ew.problem(["titleTooLong"])
                        onEdited: function (t) { calendar.action("editorSetTitle", { text: t }) }
                    }

                    // Calendar, and All Day beside it.
                    RowLabel {
                        Layout.row: 1
                        Layout.column: 0
                        text: ew.labels.calendar || ""
                        error: ew.problem(["noCalendar"])
                    }
                    RowLayout {
                        Layout.row: 1
                        Layout.column: 1
                        Layout.fillWidth: true
                        spacing: ew.px(12)
                        DropButton {
                            objectName: "eventEditorCalendar"
                            Layout.fillWidth: true
                            Layout.maximumWidth: ew.px(360)
                            readonly property var chosen: {
                                const list = ew.ed.calendars || []
                                for (let i = 0; i < list.length; ++i)
                                    if (list[i].id === ew.ed.calendar)
                                        return list[i]
                                return null
                            }
                            text: chosen ? chosen.title : ""
                            swatch: chosen && chosen.color ? chosen.color : ""
                            error: ew.problem(["noCalendar"])
                            editable: !!ew.ed.calendarEnabled
                            arrow: !!ew.ed.calendarEnabled
                            onClicked: ew.chooseCalendar()
                        }
                        Item { Layout.fillWidth: true }
                        Txt {
                            text: ew.labels.allDay || ""
                            color: look.dim
                        }
                        // The switch in the mouse's look, [x] in the text.
                        Item {
                            objectName: "eventEditorAllDay"
                            implicitWidth: actionStyle.icons ? allDaySwitch.implicitWidth : allDayText.implicitWidth
                            implicitHeight: Math.max(allDaySwitch.implicitHeight, allDayText.implicitHeight)
                            activeFocusOnTab: true
                            Accessible.role: Accessible.CheckBox
                            Accessible.name: ew.labels.allDay || ""
                            Accessible.checkable: true
                            Accessible.checked: !!ew.ed.allDay
                            Accessible.onToggleAction: calendar.action("editorSetAllDay", { on: !ew.ed.allDay })
                            Keys.onSpacePressed: calendar.action("editorSetAllDay", { on: !ew.ed.allDay })
                            Rectangle {
                                visible: parent.activeFocus
                                anchors.fill: parent
                                anchors.margins: -ew.px(3)
                                radius: theme.radius
                                color: "transparent"
                                border.width: 1
                                border.color: theme.accent
                            }
                            ToggleSwitch {
                                id: allDaySwitch
                                visible: actionStyle.icons
                                anchors.verticalCenter: parent.verticalCenter
                                checked: !!ew.ed.allDay
                                onToggled: calendar.action("editorSetAllDay", { on: !ew.ed.allDay })
                            }
                            Txt {
                                id: allDayText
                                visible: !actionStyle.icons
                                anchors.verticalCenter: parent.verticalCenter
                                text: ew.ed.allDay ? "[x]" : "[ ]"
                                color: theme.accent
                                font.bold: true
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: calendar.action("editorSetAllDay", { on: !ew.ed.allDay })
                                }
                            }
                        }
                    }

                    // Start and End: the date, the hour and minute, the zone.
                    Repeater {
                        model: ["start", "end"]
                        delegate: RowLabel {
                            required property string modelData
                            required property int index
                            Layout.row: 2 + index
                            Layout.column: 0
                            text: ew.labels[modelData] || ""
                            error: modelData === "end" && ew.problem(["endBeforeStart"])
                        }
                    }
                    Repeater {
                        model: ["start", "end"]
                        delegate: RowLayout {
                            id: when
                            required property string modelData
                            required property int index
                            readonly property var at: ew.ed[modelData] || ({})
                            readonly property string setTime: modelData === "start" ? "editorSetStartTime" : "editorSetEndTime"
                            readonly property string setDate: modelData === "start" ? "editorSetStartDate" : "editorSetEndDate"
                            Layout.row: 2 + index
                            Layout.column: 1
                            Layout.fillWidth: true
                            spacing: ew.px(8)
                            DropButton {
                                id: dateButton
                                objectName: when.modelData === "start" ? "eventEditorStartDate" : "eventEditorEndDate"
                                text: when.at.dateText || ""
                                error: when.modelData === "end" && ew.problem(["endBeforeStart"])
                                onClicked: {
                                    datePopup.which = when.setDate
                                    datePopup.date = when.at.date || ""
                                    datePopup.parent = dateButton
                                    datePopup.y = dateButton.height + ew.px(4)
                                    datePopup.open()
                                }
                            }
                            EventNumberField {
                                objectName: when.modelData === "start" ? "eventEditorStartHour" : "eventEditorEndHour"
                                visible: !!ew.ed.showTimes
                                value: when.at.hour || 0
                                from: 0
                                to: 23
                                step: ew.metrics.hourStep || 1
                                error: when.modelData === "end" && ew.problem(["endBeforeStart"])
                                onChosen: function (v) { calendar.action(when.setTime, { hour: v, minute: when.at.minute || 0 }) }
                            }
                            Txt {
                                visible: !!ew.ed.showTimes
                                text: ":"
                                color: look.dim
                            }
                            EventNumberField {
                                objectName: when.modelData === "start" ? "eventEditorStartMinute" : "eventEditorEndMinute"
                                visible: !!ew.ed.showTimes
                                value: when.at.minute || 0
                                from: 0
                                to: 59
                                step: ew.metrics.minuteStep || 5
                                page: ew.metrics.minutePage || 15
                                error: when.modelData === "end" && ew.problem(["endBeforeStart"])
                                onChosen: function (v) { calendar.action(when.setTime, { hour: when.at.hour || 0, minute: v }) }
                            }
                            // The zone: a link that opens its popover.
                            Txt {
                                id: zoneLink
                                objectName: "eventEditorZone"
                                visible: when.modelData === "start" && !!ew.ed.showTimes && text !== ""
                                Layout.leftMargin: ew.px(8)
                                Layout.fillWidth: true
                                text: ew.ed.zoneLink || ""
                                color: theme.accent
                                font.underline: zoneArea.containsMouse
                                elide: Text.ElideRight
                                Accessible.role: Accessible.Link
                                Accessible.name: text
                                Accessible.onPressAction: openZone()
                                function openZone() {
                                    zonePopup.parent = zoneLink
                                    zonePopup.y = zoneLink.height + ew.px(4)
                                    zonePopup.open()
                                }
                                MouseArea {
                                    id: zoneArea
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: zoneLink.openZone()
                                }
                            }
                            Item { Layout.fillWidth: true; visible: !zoneLink.visible }
                        }
                    }

                    // Repeat (Custom… opens its popover under it).
                    RowLabel {
                        Layout.row: 4
                        Layout.column: 0
                        text: ew.labels.repeat || ""
                    }
                    DropButton {
                        id: repeatButton
                        objectName: "eventEditorRepeat"
                        Layout.row: 4
                        Layout.column: 1
                        Layout.maximumWidth: ew.px(360)
                        Layout.fillWidth: true
                        readonly property string chosen: {
                            const list = ew.ed.repeats || []
                            for (let i = 0; i < list.length; ++i)
                                if (list[i].id === ew.ed.repeat)
                                    return list[i].title
                            return ""
                        }
                        text: chosen
                        onClicked: ew.chooseRepeat()
                        EventRepeatPopup {
                            y: repeatButton.height + ew.px(4)
                            custom: ew.ed.customRepeat || null
                        }
                    }

                    // Except: the days left out of the series.
                    RowLabel {
                        Layout.row: 5
                        Layout.column: 0
                        visible: (ew.ed.excluded || []).length > 0
                        text: ew.texts.excludedLabel || ""
                    }
                    Flow {
                        objectName: "eventEditorExcluded"
                        Layout.row: 5
                        Layout.column: 1
                        Layout.fillWidth: true
                        visible: (ew.ed.excluded || []).length > 0
                        spacing: ew.px(6)
                        Repeater {
                            model: ew.ed.excluded || []
                            delegate: Capsule {
                                required property var modelData
                                text: modelData.title
                                removeTip: ew.texts.remove || ""
                                onRemoved: calendar.action("editorRemoveExcludedDate", { date: modelData.date })
                            }
                        }
                    }

                    // Location, and the video call beside it.
                    RowLabel {
                        Layout.row: 6
                        Layout.column: 0
                        text: ew.labels.location || ""
                        error: ew.problem(["locationTooLong"])
                    }
                    RowLayout {
                        Layout.row: 6
                        Layout.column: 1
                        Layout.fillWidth: true
                        spacing: ew.px(8)
                        LineEntry {
                            id: locationEntry
                            objectName: "eventEditorLocation"
                            error: ew.problem(["locationTooLong"])
                            onEdited: function (t) { calendar.action("editorSetLocation", { text: t }) }
                        }
                        DropButton {
                            objectName: "eventEditorVideo"
                            Layout.maximumWidth: ew.px(240)
                            readonly property var video: ew.ed.video || ({})
                            text: video.title || ""
                            onClicked: ew.chooseVideo()
                            TipArea {
                                anchors.fill: parent
                                tip: parent.video.tooltip || ""
                            }
                        }
                    }

                    // Attendees: the capsules and the text after them.
                    RowLabel {
                        Layout.row: 7
                        Layout.column: 0
                        text: ew.labels.attendees || ""
                        error: ew.problem(["tooManyAttendees", "invalidAttendee"])
                    }
                    Rectangle {
                        id: attendeeFrame
                        objectName: "eventEditorAttendees"
                        Layout.row: 7
                        Layout.column: 1
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(ew.px(30), attendeeFlow.implicitHeight + ew.px(8))
                        radius: theme.radius
                        color: "transparent"
                        readonly property bool error: ew.problem(["tooManyAttendees", "invalidAttendee"])
                        border.width: attendeeInput.activeFocus || error ? 2 : 1
                        border.color: error ? look.danger : attendeeInput.activeFocus ? theme.accent : look.line
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.IBeamCursor
                            onClicked: attendeeInput.forceActiveFocus()
                        }
                        Flow {
                            id: attendeeFlow
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: ew.px(4)
                            anchors.leftMargin: ew.px(6)
                            spacing: ew.px(6)
                            Repeater {
                                model: ew.ed.attendees || []
                                delegate: Capsule {
                                    required property var modelData
                                    objectName: "eventEditorAttendee"
                                    text: modelData.label
                                    tip: modelData.tooltip || ""
                                    valid: modelData.valid !== false
                                    removeTip: ew.texts.remove || ""
                                    onRemoved: calendar.action("editorRemoveAttendee", { index: modelData.index })
                                }
                            }
                            TextInput {
                                id: attendeeInput
                                objectName: "eventEditorAttendeeInput"
                                width: Math.max(ew.px(160), Math.min(attendeeFlow.width, contentWidth + ew.px(24)))
                                height: ew.px(24)
                                verticalAlignment: TextInput.AlignVCenter
                                font.family: "monospace"
                                font.pixelSize: ew.px(13)
                                color: look.bright
                                selectionColor: look.selection
                                selectedTextColor: look.bright
                                clip: true
                                selectByMouse: true
                                activeFocusOnTab: true
                                inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                onTextEdited: calendar.action("editorAttendeeText", { text: text })
                                // Leaving the field makes badges of what was typed.
                                onActiveFocusChanged: if (!activeFocus && !ew.writing && text.trim() !== "") calendar.action("editorCommitAttendees")
                                Keys.onPressed: function (event) {
                                    if (event.matches(StandardKey.Paste)) {
                                        pasteBuffer.text = ""
                                        pasteBuffer.paste()
                                        calendar.action("editorPasteAttendees", { text: pasteBuffer.text })
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Backspace && attendeeInput.text === "" && (ew.ed.attendees || []).length > 0) {
                                        const list = ew.ed.attendees
                                        calendar.action("editorRemoveAttendee", { index: list[list.length - 1].index })
                                        event.accepted = true
                                    } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ControlModifier)) {
                                        calendar.action("editorCommitAttendees")
                                        event.accepted = true
                                    }
                                }
                            }
                        }
                        // The clipboard's text, read through a paste.
                        TextEdit {
                            id: pasteBuffer
                            visible: false
                            textFormat: TextEdit.PlainText
                        }
                    }

                    // Availability: who is busy when, from 8:00 to 18:00.
                    RowLabel {
                        Layout.row: 8
                        Layout.column: 0
                        visible: !!ew.ed.availability
                        text: ew.labels.availability || ""
                    }
                    ColumnLayout {
                        id: availability
                        objectName: "eventEditorAvailability"
                        Layout.row: 8
                        Layout.column: 1
                        Layout.fillWidth: true
                        visible: !!ew.ed.availability
                        spacing: ew.px(4)
                        readonly property var av: ew.ed.availability || ({})
                        readonly property int nameWidth: ew.px(ew.metrics.availabilityNameWidth || 120)
                        readonly property int rowHeight: ew.px(ew.metrics.availabilityRowHeight || 20)

                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: availability.av.label || ""
                            color: theme.foreground
                            elide: Text.ElideRight
                        }
                        Repeater {
                            model: availability.av.rows || []
                            delegate: RowLayout {
                                id: avRow
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: ew.px(8)
                                Txt {
                                    Layout.preferredWidth: availability.nameWidth
                                    text: avRow.modelData.label
                                    color: theme.foreground
                                    elide: Text.ElideRight
                                    TipArea {
                                        anchors.fill: parent
                                        tip: avRow.modelData.address || ""
                                    }
                                }
                                Rectangle {
                                    id: avBar
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: availability.rowHeight
                                    radius: Math.min(theme.radius, ew.px(3))
                                    color: Qt.alpha(theme.foreground, 0.05)
                                    clip: true
                                    // The event's span: a green band with its edges.
                                    Rectangle {
                                        x: (availability.av.from || 0) * avBar.width
                                        width: Math.max(1, ((availability.av.to || 0) - (availability.av.from || 0)) * avBar.width)
                                        height: avBar.height
                                        color: Qt.alpha(theme.colors.green || theme.accent, 0.18)
                                        border.width: 1
                                        border.color: theme.colors.green || theme.accent
                                    }
                                    Repeater {
                                        model: avRow.modelData.busy || []
                                        delegate: Rectangle {
                                            required property var modelData
                                            x: modelData.from * avBar.width
                                            width: Math.max(1, (modelData.to - modelData.from) * avBar.width)
                                            height: avBar.height
                                            color: Qt.alpha(theme.accent, modelData.tentative ? 0.3 : 0.65)
                                        }
                                    }
                                    Repeater {
                                        model: availability.av.hours || []
                                        delegate: Rectangle {
                                            required property var modelData
                                            x: Math.round(modelData.at * avBar.width)
                                            width: 1
                                            height: avBar.height
                                            color: look.line
                                        }
                                    }
                                    Txt {
                                        visible: !avRow.modelData.known
                                        anchors.centerIn: parent
                                        text: ew.texts.unknown || ""
                                        color: look.dim
                                        font.pixelSize: ew.px(10)
                                    }
                                }
                            }
                        }
                        // The hours under the bars.
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredHeight: ew.px(ew.metrics.availabilityAxisHeight || 16)
                            Item {
                                id: axis
                                x: availability.nameWidth + ew.px(8)
                                width: parent.width - x
                                height: parent.height
                                Repeater {
                                    model: availability.av.hours || []
                                    delegate: Txt {
                                        required property var modelData
                                        visible: modelData.text !== ""
                                        x: Math.round(modelData.at * axis.width - implicitWidth / 2)
                                        text: modelData.text
                                        color: look.dim
                                        font.pixelSize: ew.px(10)
                                    }
                                }
                            }
                        }
                        Repeater {
                            model: availability.av.summary || []
                            delegate: Txt {
                                required property var modelData
                                Layout.fillWidth: true
                                text: modelData
                                color: look.dim
                                wrapMode: Text.Wrap
                            }
                        }
                        Txt {
                            visible: !!availability.av.pending
                            text: "…"
                            color: look.dim
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: ew.px(10)
                            KeyHint {
                                objectName: "eventEditorNextSlot"
                                button: true
                                action: "calFindSlot"
                                keys: ""
                                label: ew.texts.nextFreeSlot || ""
                                enabled_: !!ew.ed.findFreeSlot && !ew.saving
                                onActivated: calendar.action("editorNextFreeSlot")
                            }
                            Txt {
                                objectName: "eventEditorFreeSlot"
                                Layout.fillWidth: true
                                visible: text !== ""
                                text: ew.ed.freeSlot || ""
                                color: theme.foreground
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    // Alert.
                    RowLabel {
                        Layout.row: 9
                        Layout.column: 0
                        text: ew.labels.alert || ""
                        error: ew.problem(["tooManyAlerts"])
                    }
                    DropButton {
                        objectName: "eventEditorAlert"
                        Layout.row: 9
                        Layout.column: 1
                        Layout.fillWidth: true
                        Layout.maximumWidth: ew.px(360)
                        readonly property string chosen: {
                            const list = ew.ed.alerts || []
                            for (let i = 0; i < list.length; ++i)
                                if (list[i].minutes === ew.ed.alert)
                                    return list[i].title
                            return ""
                        }
                        text: chosen
                        error: ew.problem(["tooManyAlerts"])
                        onClicked: ew.chooseAlert()
                    }

                    // Notes.
                    RowLabel {
                        Layout.row: 10
                        Layout.column: 0
                        text: ew.labels.notes || ""
                        error: ew.problem(["notesTooLong"])
                    }
                    Rectangle {
                        Layout.row: 10
                        Layout.column: 1
                        Layout.fillWidth: true
                        Layout.preferredHeight: ew.px(140)
                        radius: theme.radius
                        color: "transparent"
                        readonly property bool error: ew.problem(["notesTooLong"])
                        border.width: notes.activeFocus || error ? 2 : 1
                        border.color: error ? look.danger : notes.activeFocus ? theme.accent : look.line
                        Flickable {
                            id: notesFlick
                            anchors.fill: parent
                            anchors.margins: ew.px(8)
                            contentWidth: width
                            contentHeight: notes.contentHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            TextEdit {
                                id: notes
                                objectName: "eventEditorNotes"
                                width: notesFlick.width
                                height: Math.max(contentHeight, notesFlick.height)
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                font.family: "monospace"
                                font.pixelSize: ew.px(13)
                                color: look.bright
                                selectionColor: look.selection
                                selectedTextColor: look.bright
                                selectByMouse: true
                                activeFocusOnTab: true
                                onTextChanged: if (!ew.writing) calendar.action("editorSetNotes", { text: text })
                                onCursorRectangleChanged: {
                                    if (cursorRectangle.y < notesFlick.contentY)
                                        notesFlick.contentY = cursorRectangle.y
                                    else if (cursorRectangle.y + cursorRectangle.height > notesFlick.contentY + notesFlick.height)
                                        notesFlick.contentY = cursorRectangle.y + cursorRectangle.height - notesFlick.height
                                }
                                // Ctrl+Enter saves here too (a plain Enter
                                // is a new line).
                                Keys.onPressed: function (event) {
                                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                                        ew.save()
                                        event.accepted = true
                                    }
                                }
                            }
                        }
                    }

                    // The attachments: a tile each, with ×.
                    Item {
                        Layout.row: 11
                        Layout.column: 0
                        visible: (ew.ed.attachments || []).length > 0
                        Layout.preferredWidth: ew.labelWidth
                    }
                    Flow {
                        objectName: "eventEditorAttachments"
                        Layout.row: 11
                        Layout.column: 1
                        Layout.fillWidth: true
                        visible: (ew.ed.attachments || []).length > 0
                        spacing: ew.px(6)
                        Repeater {
                            model: ew.ed.attachments || []
                            delegate: Capsule {
                                required property var modelData
                                text: "  " + modelData.filename + "  " + Qt.locale().formattedDataSize(modelData.size || 0)
                                tip: modelData.contentType || ""
                                removeTip: ew.texts.remove || ""
                                onRemoved: calendar.action("editorRemoveAttachment", { attachment: modelData.id })
                            }
                        }
                    }
                }
            }

            // The errors: the problems of the last Save and the write's
            // own, with Reload Event after a conflict.
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            RowLayout {
                objectName: "eventEditorErrors"
                visible: (ew.ed.errors || []).length > 0
                Layout.fillWidth: true
                Layout.leftMargin: ew.px(24)
                Layout.rightMargin: ew.px(24)
                Layout.topMargin: ew.px(10)
                spacing: ew.px(12)
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: ew.px(2)
                    Repeater {
                        model: ew.ed.errors || []
                        delegate: Txt {
                            required property var modelData
                            objectName: "eventEditorError"
                            Layout.fillWidth: true
                            text: modelData
                            color: look.danger
                            wrapMode: Text.Wrap
                        }
                    }
                }
                KeyHint {
                    objectName: "eventEditorReload"
                    visible: !!ew.ed.showReload
                    button: true
                    action: "calReload"
                    keys: ""
                    label: ew.texts.reload || ""
                    onActivated: calendar.action("editorReload")
                }
            }
            // The foot: Delete at the left, what the foot says, Cancel and
            // the primary.
            RowLayout {
                objectName: "eventEditorFoot"
                Layout.fillWidth: true
                Layout.leftMargin: ew.px(24)
                Layout.rightMargin: ew.px(24)
                Layout.topMargin: ew.px(10)
                Layout.bottomMargin: ew.px(12)
                spacing: ew.px(actionStyle.icons ? 10 : 22)
                KeyHint {
                    objectName: "eventEditorDelete"
                    visible: label !== ""
                    button: true
                    destructive: true
                    action: "calDelete"
                    keys: ""
                    label: ew.ed.deleteTitle || ""
                    enabled_: !ew.saving
                    onActivated: calendar.action("editorDelete")
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: ew.px(2)
                    Repeater {
                        model: ew.ed.footer || []
                        delegate: Txt {
                            required property var modelData
                            Layout.fillWidth: true
                            text: modelData
                            color: look.dim
                            font.pixelSize: ew.px(11)
                            wrapMode: Text.Wrap
                        }
                    }
                }
                KeyHint {
                    objectName: "eventEditorCancel"
                    button: true
                    action: "cancel"
                    keys: ew.keyNames.close
                    label: translator.plain(ew.texts.cancel || "")
                    onActivated: calendar.action("editorClose")
                }
                KeyHint {
                    objectName: "eventEditorSave"
                    button: true
                    primary: true
                    action: "calSave"
                    keys: ew.keyNames.save
                    label: ew.ed.primaryLabel || ""
                    enabled_: !ew.saving
                    onActivated: ew.save()
                }
            }
        }

        // The date, the zone and a pasted link: popovers.
        EventDatePopup {
            id: datePopup
            property string which: ""
            onPicked: function (date) { calendar.action(datePopup.which, { date: date }) }
        }
        EventZonePopup {
            id: zonePopup
            zone: ew.ed.zone || ""
            placeholder: ew.texts.zoneSearch || ""
            onPicked: function (zone) { calendar.action("editorSetZone", { zone: zone }) }
        }
        // Paste Link…: the link of a video call (https only; the editor
        // refuses anything else and the dialog stays).
        Popup {
            id: linkPopup
            property bool refused: false
            parent: Overlay.overlay
            anchors.centerIn: parent
            width: Math.min(ew.width - ew.px(48), ew.px(440))
            modal: true
            focus: true
            padding: ew.px(22)
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
            onOpened: linkInput.forceActiveFocus()
            function done() {
                if (calendar.action("editorSetVideoCall", { mode: "link", url: linkInput.text.trim() }))
                    linkPopup.close()
                else
                    linkPopup.refused = true
            }
            background: Rectangle {
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
            }
            contentItem: ColumnLayout {
                spacing: ew.px(12)
                Txt {
                    Layout.fillWidth: true
                    text: ew.texts.addVideoCall || ""
                    color: look.bright
                    font.bold: true
                    wrapMode: Text.Wrap
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: ew.px(30)
                    radius: theme.radius
                    color: "transparent"
                    border.width: linkInput.activeFocus || linkPopup.refused ? 2 : 1
                    border.color: linkPopup.refused ? look.danger : linkInput.activeFocus ? theme.accent : look.line
                    TextInput {
                        id: linkInput
                        objectName: "eventEditorLinkInput"
                        anchors.fill: parent
                        anchors.leftMargin: ew.px(10)
                        anchors.rightMargin: ew.px(10)
                        verticalAlignment: TextInput.AlignVCenter
                        font.family: "monospace"
                        font.pixelSize: ew.px(13)
                        color: look.bright
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        clip: true
                        selectByMouse: true
                        inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                        onTextEdited: linkPopup.refused = false
                        Keys.onPressed: function (event) {
                            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                linkPopup.done()
                                event.accepted = true
                            }
                        }
                        Txt {
                            visible: linkInput.text === ""
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            // The scheme the link must have; not a sentence.
                            text: "https://"
                            color: look.dim
                            font: linkInput.font
                        }
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: ew.px(actionStyle.icons ? 10 : 24)
                    layoutDirection: Qt.RightToLeft
                    KeyHint {
                        button: true
                        primary: true
                        action: "choose"
                        keys: "Enter"
                        label: ew.texts.done || ""
                        onActivated: linkPopup.done()
                    }
                    KeyHint {
                        button: true
                        action: "cancel"
                        keys: "Esc"
                        label: translator.plain(ew.texts.cancel || "")
                        onActivated: linkPopup.close()
                    }
                }
            }
        }

        Picker {
            id: picker
            anchors.fill: parent
            onPicked: function (purpose, id, subject) { ew.picked(purpose, id) }
        }
        CalendarQuestion {
            id: editorQuestion
            objectName: "eventEditorQuestion"
            anchors.fill: parent
        }
    }
}
