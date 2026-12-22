// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Calendar's Tasks view (ui/internal/tasks, gobridge/tasks.go): the
// scope's heading, the accounts' banners (Allow Tasks…), the sections with
// their rows — the check, the title, the chips, the list's colour and the
// due text —, the empty state, the quick-add row and the key hints.
// Everything is `calendar.tasks` (plain text, the bridge's); a click
// selects a row, a double click or Enter opens it, the check marks it done.
Item {
    id: root
    // calendar.tasks
    property var tasks: ({})
    // The keyboard goes back to the window (out of the quick-add field).
    signal keyboardReleased()
    // A row's context menu for the window's picker (the row's menu).
    signal menuRequested(var row)

    function px(n) { return Math.round(n * look.scale) }

    readonly property var sections: tasks.sections || []
    readonly property string selected: tasks.selected || ""
    readonly property var quick: tasks.quickAdd || ({})

    // The selected row comes into sight.
    onSelectedChanged: Qt.callLater(reveal)
    function reveal() {
        const row = find(column, selected)
        if (!row)
            return
        const at = row.mapToItem(column, 0, 0)
        if (at.y < flick.contentY)
            flick.contentY = Math.max(0, at.y - px(8))
        else if (at.y + row.height > flick.contentY + flick.height)
            flick.contentY = at.y + row.height - flick.height + px(8)
    }
    function find(item, id) {
        for (let i = 0; i < item.children.length; ++i) {
            const c = item.children[i]
            if (c.objectName === "taskRow" && c.modelData && c.modelData.id === id)
                return c
            const found = find(c, id)
            if (found)
                return found
        }
        return null
    }

    // The quick-add field empties when a task was made of it.
    readonly property int quickSerial: quick.serial || 0
    onQuickSerialChanged: quickField.text = ""

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Txt {
            objectName: "tasksHeading"
            visible: text !== ""
            Layout.fillWidth: true
            Layout.leftMargin: root.px(20)
            Layout.rightMargin: root.px(20)
            Layout.topMargin: root.px(14)
            Layout.bottomMargin: root.px(6)
            text: root.tasks.title || ""
            color: look.bright
            font.bold: true
            font.pixelSize: root.px(18)
            elide: Text.ElideRight
        }

        // An account whose sign-in does not allow tasks: Allow Tasks….
        Repeater {
            model: root.tasks.consents || []
            delegate: Rectangle {
                id: consent
                required property var modelData
                objectName: "tasksConsent"
                Layout.fillWidth: true
                Layout.preferredHeight: consentLine.implicitHeight + root.px(16)
                color: look.raised
                RowLayout {
                    id: consentLine
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: root.px(20)
                    anchors.rightMargin: root.px(20)
                    spacing: root.px(12)
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: root.px(2)
                        Txt {
                            Layout.fillWidth: true
                            text: consent.modelData.text
                            color: look.bright
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: consent.modelData.advice
                            color: look.dim
                            font.pixelSize: root.px(11)
                            wrapMode: Text.Wrap
                        }
                    }
                    KeyHint {
                        objectName: "tasksConsentButton"
                        visible: consent.modelData.signIn && label !== ""
                        button: true
                        keys: ""
                        label: consent.modelData.button
                        onActivated: calendar.action("tasksSignIn", { account: consent.modelData.account })
                    }
                }
            }
        }

        Txt {
            objectName: "tasksFailed"
            visible: text !== ""
            Layout.fillWidth: true
            Layout.leftMargin: root.px(20)
            Layout.rightMargin: root.px(20)
            text: root.tasks.failed || ""
            color: look.danger
            wrapMode: Text.Wrap
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Flickable {
                id: flick
                anchors.fill: parent
                visible: !root.tasks.empty
                clip: true
                contentWidth: width
                contentHeight: column.implicitHeight + root.px(16)
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                ColumnLayout {
                    id: column
                    x: root.px(12)
                    width: flick.width - root.px(24)
                    spacing: 0

                    Repeater {
                        model: root.sections
                        delegate: ColumnLayout {
                            id: section
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 0
                            Heading {
                                objectName: "tasksSection"
                                visible: text !== ""
                                Layout.fillWidth: true
                                Layout.topMargin: root.px(12)
                                Layout.bottomMargin: root.px(4)
                                Layout.leftMargin: root.px(8)
                                text: section.modelData.title
                                elide: Text.ElideRight
                            }
                            Repeater {
                                model: section.modelData.rows
                                delegate: TaskRowItem {}
                            }
                        }
                    }
                }
            }

            // Why there is no row (an empty list, a search without a match).
            ColumnLayout {
                objectName: "tasksEmpty"
                visible: !!root.tasks.empty
                anchors.centerIn: parent
                width: Math.min(parent.width - root.px(48), root.px(460))
                spacing: root.px(10)
                Txt {
                    objectName: "tasksEmptyTitle"
                    Layout.fillWidth: true
                    // The search's empty state is this client's own line.
                    text: !root.tasks.empty ? "" : root.tasks.empty.kind < 0 ? qsTr("No tasks match the search.")
                                                                             : root.tasks.empty.title
                    color: look.bright
                    font.bold: true
                    font.pixelSize: root.px(16)
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.tasks.empty ? root.tasks.empty.body || "" : ""
                    color: look.dim
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        // The quick-add row: a title and Enter make a task in the scope's list.
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        RowLayout {
            objectName: "tasksQuickAdd"
            visible: root.quick.enabled === true
            Layout.fillWidth: true
            Layout.preferredHeight: root.px(40)
            Layout.leftMargin: root.px(20)
            Layout.rightMargin: root.px(20)
            spacing: root.px(10)
            Txt {
                text: "+"
                color: theme.accent
                font.bold: true
            }
            Item {
                Layout.fillWidth: true
                implicitHeight: root.px(26)
                TextInput {
                    id: quickField
                    objectName: "tasksQuickAddField"
                    anchors.fill: parent
                    verticalAlignment: TextInput.AlignVCenter
                    clip: true
                    selectByMouse: true
                    readOnly: root.quick.busy === true
                    color: look.bright
                    selectionColor: theme.accent
                    selectedTextColor: theme.accentForeground
                    font.family: "monospace"
                    font.pixelSize: root.px(13)
                    Keys.onPressed: function (event) {
                        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            if (text.trim() === "")
                                root.keyboardReleased()
                            else
                                calendar.action("tasksQuickAdd", { text: text })
                            event.accepted = true
                        } else if (event.key === Qt.Key_Escape) {
                            text = ""
                            root.keyboardReleased()
                            event.accepted = true
                        }
                    }
                }
                Txt {
                    visible: quickField.text === ""
                    anchors.fill: parent
                    verticalAlignment: Text.AlignVCenter
                    text: root.quick.placeholder || ""
                    color: look.dim
                    elide: Text.ElideRight
                }
            }
            Txt {
                visible: root.quick.busy === true
                text: "…"
                color: look.dim
            }
        }

        // The keys of tasks.KeyFor in the view: the text look only, the
        // look with icons names no keys.
        Rule { visible: !actionStyle.icons; Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "tasksKeys"
            visible: !actionStyle.icons
            Layout.fillWidth: true
            Layout.leftMargin: root.px(20)
            Layout.rightMargin: root.px(20)
            Layout.topMargin: root.px(6)
            Layout.bottomMargin: root.px(6)
            spacing: root.px(16)
            Repeater {
                model: root.tasks.keys || []
                delegate: KeyHint {
                    required property var modelData
                    keys: modelData.key
                    label: modelData.text
                    clickable: false
                    display: "text"
                }
            }
        }
    }

    // A task's row: the check, the title with its chips, the list's dot and
    // the due text.
    component TaskRowItem: Rectangle {
        id: row
        required property var modelData
        objectName: "taskRow"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(root.px(34), line.implicitHeight + root.px(10))
        radius: theme.radius
        readonly property bool current: modelData.id === root.selected
        color: current ? look.selection : rowArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"
        Accessible.role: Accessible.ListItem
        Accessible.name: modelData.title
        Accessible.selected: current
        MouseArea {
            id: rowArea
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            // The right button selects the task and opens its menu.
            onClicked: function (mouse) {
                calendar.action("tasksSelect", { task: row.modelData.id })
                if (mouse.button === Qt.RightButton)
                    root.menuRequested(row.modelData)
            }
            onDoubleClicked: function (mouse) {
                if (mouse.button === Qt.LeftButton)
                    calendar.action("taskOpen", { task: row.modelData.id })
            }
        }
        RowLayout {
            id: line
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: root.px(8)
            anchors.rightMargin: root.px(10)
            spacing: root.px(10)
            // The check: [x] in the text look, a drawn box in the icons'.
            Item {
                objectName: "taskCheck"
                readonly property string mark: row.modelData.cancelled ? "-" : row.modelData.checked ? "x" : " "
                implicitWidth: actionStyle.icons ? box.width : checkText.implicitWidth
                implicitHeight: actionStyle.icons ? box.height : checkText.implicitHeight
                opacity: row.modelData.canToggle ? 1 : 0.5
                Accessible.role: Accessible.CheckBox
                Accessible.checkable: true
                Accessible.checked: row.modelData.checked
                Accessible.name: row.modelData.title
                Accessible.onToggleAction: if (row.modelData.canToggle) calendar.action("taskToggle", { task: row.modelData.id })
                Txt {
                    id: checkText
                    objectName: "taskCheckText"
                    visible: !actionStyle.icons
                    text: "[" + parent.mark + "]"
                    color: row.modelData.checked ? theme.accent : row.modelData.canToggle ? theme.foreground : look.dim
                }
                Rectangle {
                    id: box
                    objectName: "taskCheckBox"
                    visible: actionStyle.icons
                    width: root.px(16)
                    height: root.px(16)
                    radius: root.px(4)
                    color: row.modelData.checked ? theme.accent : "transparent"
                    border.width: Math.max(1, root.px(1.5))
                    border.color: row.modelData.checked ? theme.accent
                                  : checkArea.containsMouse && row.modelData.canToggle ? theme.accent : look.dim
                    // The tick, or the dash of a cancelled task.
                    Canvas {
                        anchors.fill: parent
                        visible: row.modelData.checked || row.modelData.cancelled
                        readonly property bool dash: row.modelData.cancelled
                        readonly property color ink: row.modelData.cancelled ? look.dim : theme.background
                        onDashChanged: requestPaint()
                        onInkChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onPaint: {
                            const c = getContext("2d")
                            c.reset()
                            c.strokeStyle = ink
                            c.lineWidth = Math.max(1.5, width / 8)
                            c.lineCap = "round"
                            c.lineJoin = "round"
                            c.beginPath()
                            if (dash) {
                                c.moveTo(width * 0.28, height * 0.5)
                                c.lineTo(width * 0.72, height * 0.5)
                            } else {
                                c.moveTo(width * 0.24, height * 0.52)
                                c.lineTo(width * 0.43, height * 0.70)
                                c.lineTo(width * 0.76, height * 0.32)
                            }
                            c.stroke()
                        }
                    }
                }
                TipArea {
                    anchors.fill: parent
                    tip: row.modelData.toggleNote || ""
                }
                MouseArea {
                    id: checkArea
                    anchors.fill: parent
                    anchors.margins: -root.px(4)
                    enabled: row.modelData.canToggle
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: calendar.action("taskToggle", { task: row.modelData.id })
                }
            }
            Txt {
                visible: row.modelData.important
                text: "!"
                color: look.danger
                font.bold: true
            }
            Txt {
                objectName: "taskTitle"
                Layout.fillWidth: true
                text: row.modelData.title
                color: row.modelData.checked || row.modelData.cancelled ? look.dim : row.current ? look.bright : theme.foreground
                font.strikeout: row.modelData.checked || row.modelData.cancelled
                elide: Text.ElideRight
            }
            Repeater {
                model: row.modelData.chips || []
                delegate: Pill {
                    required property var modelData
                    objectName: "taskChip"
                    text: modelData
                    Layout.maximumWidth: root.px(140)
                }
            }
            Txt {
                visible: row.modelData.subtasks !== ""
                text: row.modelData.subtasks
                color: look.dim
                font.pixelSize: root.px(11)
            }
            // Which list the task is of, where the view mixes lists.
            Pill {
                objectName: "taskListBadge"
                visible: !!row.modelData.badge
                text: row.modelData.badge || ""
                Layout.maximumWidth: root.px(160)
            }
            Rectangle {
                visible: row.modelData.color !== ""
                Layout.preferredWidth: root.px(8)
                Layout.preferredHeight: root.px(8)
                radius: width / 2
                color: row.modelData.color !== "" ? row.modelData.color : "transparent"
                TipArea {
                    anchors.fill: parent
                    tip: row.modelData.listName || ""
                }
            }
            Txt {
                objectName: "taskDue"
                visible: text !== ""
                text: row.modelData.due
                color: row.modelData.overdue ? look.danger : look.dim
                font.pixelSize: root.px(12)
            }
        }
    }
}
