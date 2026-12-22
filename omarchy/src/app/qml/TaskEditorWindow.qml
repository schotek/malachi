// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The New Task / Edit Task window (W3, ui/internal/tasks/editor.go): made
// while `calendar.taskEditor` is open and drawn from it
// (gobridge/tasks_detail.go). Every rule is the Go controller's behind the
// bridge; what is typed and chosen goes back as actions. The title and the
// notes are written into their fields only when the editor's serial
// changes (a new editor, the task arrived, Reload after a conflict).
//
// The rows: the title; List; Due (the date, its time, No Due Date);
// Remind; Repeat (as the server has it, read only); Importance; Notes; the
// message it is made from. The foot: the problems (with Reload after a
// conflict), Cancel and Save.
//
// The keys: Ctrl+Enter saves, Enter in the title saves, Escape closes
// (with the question on unsaved changes, whose Enter cancels: the
// destructive answer is Ctrl+Enter); a menu is the window's picker.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: tw
    objectName: "taskEditorWindow"
    // A window of its own (as the event editor): the main window's
    // Shortcuts would match in its transient windows.
    transientParent: null
    readonly property var ed: calendar.taskEditor
    readonly property var texts: ed.texts || ({})
    readonly property var labels: ed.labels || ({})
    readonly property bool saving: !!ed.saving
    readonly property var keyNames: ({ save: "Ctrl+Enter", close: "Esc" })

    width: px(620)
    height: px(620)
    minimumWidth: px(480)
    minimumHeight: px(400)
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

    onClosing: function (close) {
        close.accepted = false
        calendar.action("taskEditorClose")
    }

    // --- what the host calls -------------------------------------------------

    function bringUp() {
        tw.show()
        tw.raise()
        tw.requestActivate()
    }
    function ask(question) {
        editorQuestion.show(question)
        sink.forceActiveFocus()
    }
    function withdraw(id) { editorQuestion.withdraw(id) }

    // --- the editor's state into the fields ------------------------------------

    property int shownSerial: -1
    function sync() {
        if (!ed.open || ed.serial === shownSerial)
            return
        shownSerial = ed.serial
        titleField.text = ed.title || ""
        notesField.text = ed.notes || ""
        if (ed.focus === "due") {
            timeField.forceActiveFocus()
        } else {
            titleField.forceActiveFocus()
            if (ed.selectTitle)
                titleField.selectAll()
        }
    }
    Connections {
        target: calendar
        function onTaskEditorChanged() { tw.sync() }
    }
    Component.onCompleted: {
        sync()
        bringUp()
    }

    function choice(list, id) {
        for (let i = 0; i < (list || []).length; ++i)
            if (list[i].id === id)
                return list[i]
        return null
    }

    // --- the menus: the window's picker --------------------------------------

    function showPicker(purpose, title, list, chosen) {
        const items = (list || []).map(c => ({ id: c.id, label: c.title, enabled: true, section: false }))
        if (!picker.show(purpose, title, items))
            return
        for (let i = 0; i < items.length; ++i)
            if (items[i].id === chosen)
                picker.current = i
        sink.forceActiveFocus()
    }
    function picked(purpose, id) {
        if (purpose === "list")
            calendar.action("taskEditorList", { list: id })
        else if (purpose === "remind")
            calendar.action("taskEditorReminder", { text: id })
        else if (purpose === "importance")
            calendar.action("taskEditorImportance", { text: id })
    }

    function save() {
        if (!editorQuestion.open && !tw.saving)
            calendar.action("taskEditorSave")
    }
    function pressEscape() {
        if (editorQuestion.open)
            editorQuestion.cancel()
        else if (picker.open)
            picker.close()
        else if (datePopup.opened)
            datePopup.close()
        else
            calendar.action("taskEditorClose")
    }

    // --- pieces of the form ----------------------------------------------------

    component RowLabel: Txt {
        Layout.preferredWidth: Math.round(110 * look.scale)
        Layout.alignment: Qt.AlignRight | Qt.AlignTop
        Layout.topMargin: Math.round(6 * look.scale)
        horizontalAlignment: Text.AlignRight
        color: look.dim
        elide: Text.ElideRight
    }
    component FieldFrame: Rectangle {
        property bool focused: false
        Layout.preferredHeight: Math.round(30 * look.scale)
        radius: theme.radius
        color: "transparent"
        border.width: focused ? 2 : 1
        border.color: focused ? theme.accent : look.line
    }
    // A button that opens a menu or a popover: what is chosen, and ▾.
    component DropButton: Rectangle {
        id: drop
        property string text: ""
        property string swatch: ""
        signal clicked()
        implicitWidth: Math.max(Math.round(140 * look.scale), dropLine.implicitWidth + Math.round(20 * look.scale))
        implicitHeight: Math.round(30 * look.scale)
        radius: theme.radius
        color: dropArea.containsMouse ? look.raised : "transparent"
        border.width: activeFocus ? 2 : 1
        border.color: activeFocus ? theme.accent : dropArea.containsMouse ? look.dim : look.line
        activeFocusOnTab: true
        Accessible.role: Accessible.ComboBox
        Accessible.name: text
        Accessible.onPressAction: drop.clicked()
        Keys.onSpacePressed: drop.clicked()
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
                text: "▾"
                color: look.dim
            }
        }
        MouseArea {
            id: dropArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: {
                drop.forceActiveFocus()
                drop.clicked()
            }
        }
    }

    // --- the window ------------------------------------------------------------

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        Keys.onPressed: function (event) {
            const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
            const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter
            if (editorQuestion.open) {
                // Enter gives the default (Cancel of a destructive
                // question), Ctrl+Enter its action.
                if (enter && ctrl)
                    editorQuestion.answer("confirm")
                else if (enter)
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
                else if (enter)
                    picker.accept()
                else if (event.key === Qt.Key_Escape)
                    picker.close()
                event.accepted = true
                return
            }
            if (event.key === Qt.Key_Escape) {
                tw.pressEscape()
                event.accepted = true
            } else if (enter && (ctrl || titleField.activeFocus)) {
                tw.save()
                event.accepted = true
            }
        }

        Item {
            id: sink
            focus: true
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: tw.px(48)
                Layout.leftMargin: tw.px(24)
                Layout.rightMargin: tw.px(24)
                Txt {
                    objectName: "taskEditorHeading"
                    Layout.fillWidth: true
                    text: tw.ed.windowTitle || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: tw.px(15)
                    elide: Text.ElideRight
                }
            }
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

            Flickable {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: form.implicitHeight + tw.px(36)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                GridLayout {
                    id: form
                    x: tw.px(24)
                    y: tw.px(18)
                    width: scroller.width - tw.px(48)
                    columns: 2
                    columnSpacing: tw.px(12)
                    rowSpacing: tw.px(10)
                    enabled: !!tw.ed.ready && !tw.saving

                    Txt {
                        objectName: "taskEditorLoadFailed"
                        visible: text !== ""
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        text: tw.ed.loadFailed || ""
                        color: look.danger
                        wrapMode: Text.Wrap
                    }

                    // The title, across the form.
                    FieldFrame {
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        Layout.preferredHeight: tw.px(36)
                        focused: titleField.activeFocus
                        TextInput {
                            id: titleField
                            objectName: "taskEditorTitle"
                            anchors.fill: parent
                            anchors.leftMargin: tw.px(10)
                            anchors.rightMargin: tw.px(10)
                            verticalAlignment: TextInput.AlignVCenter
                            font.family: "monospace"
                            font.pixelSize: tw.px(14)
                            color: look.bright
                            selectionColor: look.selection
                            selectedTextColor: look.bright
                            clip: true
                            selectByMouse: true
                            activeFocusOnTab: true
                            onTextEdited: calendar.action("taskEditorTitle", { text: text })
                            Txt {
                                visible: titleField.text === ""
                                anchors.fill: parent
                                verticalAlignment: Text.AlignVCenter
                                text: tw.labels.title || ""
                                color: look.dim
                                font: titleField.font
                            }
                        }
                    }

                    RowLabel { text: tw.labels.list || "" }
                    DropButton {
                        objectName: "taskEditorList"
                        Layout.fillWidth: true
                        Layout.maximumWidth: tw.px(360)
                        readonly property var chosen: tw.choice(tw.ed.lists, tw.ed.list)
                        text: chosen ? chosen.title : ""
                        swatch: chosen && chosen.color ? chosen.color : ""
                        onClicked: tw.showPicker("list", tw.labels.list || "", tw.ed.lists, tw.ed.list)
                    }

                    // Due: the date (a popover), its time, No Due Date.
                    RowLabel { text: tw.labels.due || "" }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: tw.px(10)
                        DropButton {
                            id: dateButton
                            objectName: "taskEditorDueDate"
                            text: tw.ed.dueDate ? tw.ed.dueText || tw.ed.dueDate : tw.texts.noDue || ""
                            onClicked: {
                                datePopup.date = tw.ed.dueDate || ""
                                datePopup.parent = dateButton
                                datePopup.y = dateButton.height + tw.px(4)
                                datePopup.open()
                            }
                        }
                        FieldFrame {
                            visible: !!tw.ed.dueDate
                            Layout.preferredWidth: tw.px(80)
                            focused: timeField.activeFocus
                            TextInput {
                                id: timeField
                                objectName: "taskEditorDueTime"
                                anchors.fill: parent
                                anchors.leftMargin: tw.px(8)
                                anchors.rightMargin: tw.px(8)
                                verticalAlignment: TextInput.AlignVCenter
                                font.family: "monospace"
                                font.pixelSize: tw.px(13)
                                color: look.bright
                                selectionColor: look.selection
                                clip: true
                                selectByMouse: true
                                activeFocusOnTab: true
                                text: tw.ed.dueTime || ""
                                validator: RegularExpressionValidator { regularExpression: /^([01]?[0-9]|2[0-3])?(:[0-5]?[0-9]?)?$/ }
                                function commit() {
                                    const t = text.trim()
                                    const m = /^([01]?[0-9]|2[0-3]):([0-5][0-9])$/.exec(t)
                                    if (t === "")
                                        calendar.action("taskEditorDueTime", { text: "" })
                                    else if (m)
                                        calendar.action("taskEditorDueTime", { text: (m[1].length === 1 ? "0" : "") + m[1] + ":" + m[2] })
                                    else
                                        text = tw.ed.dueTime || ""
                                }
                                onEditingFinished: commit()
                            }
                        }
                        KeyHint {
                            objectName: "taskEditorNoDue"
                            visible: !!tw.ed.dueDate
                            keys: ""
                            label: tw.texts.remove || ""
                            onActivated: calendar.action("taskEditorDueDate", { date: "" })
                        }
                        Item { Layout.fillWidth: true }
                    }

                    RowLabel { text: tw.labels.remind || "" }
                    DropButton {
                        objectName: "taskEditorRemind"
                        Layout.maximumWidth: tw.px(360)
                        readonly property var chosen: tw.choice(tw.ed.reminders, tw.ed.reminder)
                        text: chosen ? chosen.title : ""
                        onClicked: tw.showPicker("remind", tw.labels.remind || "", tw.ed.reminders, tw.ed.reminder)
                    }

                    RowLabel {
                        visible: (tw.ed.repeat || "") !== ""
                        text: tw.labels.repeat || ""
                    }
                    ColumnLayout {
                        visible: (tw.ed.repeat || "") !== ""
                        Layout.fillWidth: true
                        spacing: tw.px(2)
                        Txt {
                            objectName: "taskEditorRepeat"
                            Layout.fillWidth: true
                            Layout.topMargin: tw.px(6)
                            text: tw.ed.repeat || ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: tw.ed.repeatNote || ""
                            color: look.dim
                            font.pixelSize: tw.px(11)
                            wrapMode: Text.Wrap
                        }
                    }

                    RowLabel { text: tw.labels.importance || "" }
                    DropButton {
                        objectName: "taskEditorImportance"
                        Layout.maximumWidth: tw.px(240)
                        readonly property var chosen: tw.choice(tw.ed.importances, tw.ed.importance)
                        text: chosen ? chosen.title : ""
                        onClicked: tw.showPicker("importance", tw.labels.importance || "", tw.ed.importances, tw.ed.importance)
                    }

                    RowLabel { text: tw.labels.notes || "" }
                    FieldFrame {
                        Layout.fillWidth: true
                        Layout.preferredHeight: tw.px(160)
                        focused: notesField.activeFocus
                        Flickable {
                            id: notesFlick
                            anchors.fill: parent
                            anchors.margins: tw.px(8)
                            contentWidth: width
                            contentHeight: notesField.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            TextEdit {
                                id: notesField
                                objectName: "taskEditorNotes"
                                width: notesFlick.width
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                selectByMouse: true
                                activeFocusOnTab: true
                                color: look.bright
                                selectionColor: look.selection
                                selectedTextColor: look.bright
                                font.family: "monospace"
                                font.pixelSize: tw.px(13)
                                onTextChanged: if (activeFocus) calendar.action("taskEditorNotes", { text: text })
                                onCursorRectangleChanged: {
                                    const r = cursorRectangle
                                    if (r.y < notesFlick.contentY)
                                        notesFlick.contentY = r.y
                                    else if (r.y + r.height > notesFlick.contentY + notesFlick.height)
                                        notesFlick.contentY = r.y + r.height - notesFlick.height
                                }
                            }
                        }
                    }

                    // The message the task is made from (× unlinks it).
                    RowLabel {
                        visible: (tw.ed.message || "") !== ""
                        text: tw.labels.message || ""
                    }
                    RowLayout {
                        visible: (tw.ed.message || "") !== ""
                        Layout.fillWidth: true
                        spacing: tw.px(10)
                        Txt {
                            objectName: "taskEditorMessage"
                            Layout.fillWidth: true
                            Layout.topMargin: tw.px(6)
                            text: tw.ed.message || ""
                            color: theme.foreground
                            elide: Text.ElideRight
                        }
                        KeyHint {
                            keys: ""
                            label: tw.texts.remove || ""
                            onActivated: calendar.action("taskEditorRemoveMessage")
                        }
                    }
                }
            }

            // The foot: the problems, Reload after a conflict, Cancel, Save.
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: tw.px(24)
                Layout.rightMargin: tw.px(24)
                Layout.topMargin: tw.px(10)
                Layout.bottomMargin: tw.px(10)
                spacing: tw.px(actionStyle.icons ? 10 : 22)
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: tw.px(2)
                    Repeater {
                        model: tw.ed.problems || []
                        delegate: Txt {
                            required property var modelData
                            objectName: "taskEditorProblem"
                            Layout.fillWidth: true
                            text: modelData
                            color: look.danger
                            wrapMode: Text.Wrap
                        }
                    }
                    Txt {
                        visible: text !== ""
                        Layout.fillWidth: true
                        text: tw.ed.conflictText || ""
                        color: look.danger
                        wrapMode: Text.Wrap
                    }
                }
                KeyHint {
                    objectName: "taskEditorReload"
                    visible: !!tw.ed.conflict
                    button: true
                    action: "calReload"
                    keys: ""
                    label: tw.texts.reload || ""
                    onActivated: calendar.action("taskEditorReload")
                }
                KeyHint {
                    objectName: "taskEditorCancel"
                    button: true
                    action: "cancel"
                    keys: tw.keyNames.close
                    label: translator.plain(tw.texts.cancel || "")
                    onActivated: calendar.action("taskEditorClose")
                }
                KeyHint {
                    objectName: "taskEditorSave"
                    button: true
                    primary: true
                    action: "calSave"
                    keys: tw.keyNames.save
                    label: tw.texts.save || ""
                    enabled_: !!tw.ed.canSave && !tw.saving
                    onActivated: tw.save()
                }
            }
        }

        EventDatePopup {
            id: datePopup
            onPicked: function (date) { calendar.action("taskEditorDueDate", { date: date }) }
        }
        Picker {
            id: picker
            anchors.fill: parent
            onPicked: function (purpose, id, subject) { tw.picked(purpose, id) }
        }
        CalendarQuestion {
            id: editorQuestion
            objectName: "taskEditorQuestion"
            anchors.fill: parent
            confirmKeys: "Ctrl+Enter"
        }
    }
}
