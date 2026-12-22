// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A day's line of tasks in the Week, the Day and the Month (W2,
// ui/internal/tasks/calendar_rows.go): the check, the task's title or the
// count, "+N" for the rest; its tooltip names the task, its due text and
// list. The check marks the task done, a click on the line opens its
// detail (the count line opens the Tasks view). Plain text, the bridge's.
Rectangle {
    id: root
    objectName: "calendarTaskLine"
    // a TaskLine of calendar.state (gobridge/tasks.go)
    property var line: null

    function px(n) { return Math.round(n * look.scale) }

    readonly property color tint: line && line.color !== "" ? line.color : theme.accent
    radius: Math.round(3 * look.scale)
    color: area.containsMouse ? Qt.alpha(tint, 0.22) : Qt.alpha(tint, 0.12)
    border.width: 1
    border.color: Qt.alpha(tint, 0.5)
    Accessible.role: Accessible.Button
    Accessible.name: line ? (line.tooltip !== "" ? line.tooltip : line.text) : ""
    Accessible.onPressAction: root.open()

    function open() {
        if (!line)
            return
        if (line.id !== "")
            calendar.action("taskOpenFromCalendar", { task: line.id })
        else
            calendar.action("tasksShow", {})
    }

    TipArea {
        anchors.fill: parent
        tip: root.line ? root.line.tooltip : ""
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.open()
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: root.px(4)
        anchors.rightMargin: root.px(4)
        spacing: root.px(4)
        Txt {
            objectName: "calendarTaskLineCheck"
            visible: !!root.line && root.line.id !== ""
            text: root.line && root.line.checked ? "[x]" : "[ ]"
            color: root.line && root.line.overdue ? look.danger : theme.foreground
            font.pixelSize: root.px(10)
            opacity: root.line && root.line.canToggle ? 1 : 0.5
            MouseArea {
                anchors.fill: parent
                enabled: !!root.line && root.line.canToggle
                cursorShape: Qt.PointingHandCursor
                onClicked: calendar.action("taskToggle", { task: root.line.id })
            }
        }
        Txt {
            Layout.fillWidth: true
            text: root.line ? root.line.text : ""
            color: root.line && root.line.overdue ? look.danger : theme.foreground
            font.pixelSize: root.px(11)
            font.strikeout: !!root.line && root.line.checked
            elide: Text.ElideRight
        }
        Txt {
            visible: text !== ""
            text: root.line ? root.line.more : ""
            color: look.dim
            font.pixelSize: root.px(10)
        }
    }
}
