// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The Month (ui/internal/window/calendar_month.go): the weekday header,
// then six week rows of the same height, each its week number at the left
// and seven cells: the day's number, the bars that span days in their
// lanes under the numbers, and the pills Go chose for the row's height,
// "+N more" for the rest. The row's height goes to Go (monthRowHeight, in
// the state's px); until it has, the rows hold no pills.
Item {
    id: root
    // state.month
    property var month: null
    property var metrics: ({})
    // "+N more": every pill of the day (the window's picker lists them).
    signal moreRequested(string heading, var items)

    function px(n) { return Math.round(n * look.scale) }

    readonly property real unit: look.scale
    readonly property real numberLine: (metrics.monthNumberLine || 22) * unit
    readonly property real pillHeight: (metrics.monthPillHeight || 17) * unit
    readonly property real pillLine: (metrics.monthPillLine || 18) * unit
    readonly property real weekWidth: (metrics.monthWeekWidth || 28) * unit
    readonly property var rows: month && month.rows ? month.rows : []

    // The height of a row in the state's px, reported when it is known
    // and whenever it changes.
    function reportRowHeight() {
        if (!month || rowsBox.rowHeight <= 0)
            return
        calendar.action("monthRowHeight", { height: Math.floor(rowsBox.rowHeight / unit) })
    }
    Component.onCompleted: Qt.callLater(reportRowHeight)
    onMonthChanged: if (month && month.rowHeight !== Math.floor(rowsBox.rowHeight / unit)) Qt.callLater(reportRowHeight)

    function pillText(p) { return (p.time !== "" ? p.time + "  " : "") + p.title }
    function showMore(cell) {
        const all = cell.all || []
        root.moreRequested(cell.heading, all.map(p => ({ id: p.key, label: root.pillText(p), detail: "", enabled: true, section: false })))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The weekdays.
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: root.px(24)
            spacing: 0
            Item { Layout.preferredWidth: root.weekWidth }
            Repeater {
                model: root.month ? root.month.headers : []
                delegate: Txt {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: modelData
                    color: look.dim
                    font.pixelSize: root.px(11)
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        Item {
            id: rowsBox
            Layout.fillWidth: true
            Layout.fillHeight: true
            readonly property real rowHeight: Math.floor(height / 6)
            onRowHeightChanged: Qt.callLater(root.reportRowHeight)

            Repeater {
                model: root.rows
                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index
                    objectName: "calendarMonthRow"
                    y: index * rowsBox.rowHeight
                    width: rowsBox.width
                    height: rowsBox.rowHeight
                    readonly property real cellsWidth: width - root.weekWidth
                    readonly property real cw: cellsWidth / 7

                    Txt {
                        width: root.weekWidth
                        y: root.px(4)
                        text: row.modelData.week
                        color: Qt.alpha(look.dim, 0.75)
                        font.pixelSize: root.px(10)
                        horizontalAlignment: Text.AlignHCenter
                        Accessible.name: row.modelData.weekLabel
                    }

                    Item {
                        id: cells
                        x: root.weekWidth
                        width: row.cellsWidth
                        height: row.height
                        clip: true

                        // The cells' paper and lines; a double click on a
                        // cell's empty space is New Event that day.
                        Repeater {
                            model: row.modelData.cells
                            delegate: Rectangle {
                                required property var modelData
                                required property int index
                                x: index * row.cw
                                width: row.cw
                                height: cells.height
                                color: modelData.weekend || !modelData.inMonth ? Qt.alpha(theme.foreground, 0.03) : "transparent"
                                Rule { width: 1; height: parent.height }
                                Rule { y: parent.height - 1; width: parent.width; height: 1 }
                                MouseArea {
                                    anchors.fill: parent
                                    onDoubleClicked: calendar.action("newEventAt", { date: modelData.date, origin: "monthCell" })
                                }
                                // The day's number, today's in a filled circle.
                                Rectangle {
                                    objectName: "calendarMonthDay"
                                    anchors.right: parent.right
                                    anchors.rightMargin: root.px(4)
                                    y: (root.numberLine - height) / 2
                                    width: Math.max(root.px(20), dayNumber.implicitWidth + root.px(6))
                                    height: root.px(20)
                                    radius: height / 2
                                    color: modelData.today ? theme.accent : "transparent"
                                    Accessible.name: modelData.label
                                    Txt {
                                        id: dayNumber
                                        anchors.centerIn: parent
                                        text: modelData.number
                                        color: modelData.today ? theme.accentForeground : theme.foreground
                                        opacity: modelData.today || modelData.inMonth ? 1 : 0.4
                                        font.bold: modelData.today
                                        font.pixelSize: root.px(11)
                                    }
                                }
                                // The pills Go chose for the row's height,
                                // under the bars' lanes, and "+N more".
                                Column {
                                    x: 0
                                    y: root.numberLine + row.modelData.lanes * root.pillLine
                                    width: parent.width
                                    spacing: root.pillLine - root.pillHeight
                                    Repeater {
                                        model: modelData.pills
                                        delegate: CalendarItem {
                                            id: pill
                                            required property var modelData
                                            objectName: "calendarMonthPill"
                                            x: 3 * root.unit
                                            width: parent.width - 6 * root.unit
                                            height: root.pillHeight
                                            item: modelData
                                            filled: modelData.filled
                                            radius: 3 * root.unit
                                            selectionWidth: 1
                                            opacity: modelData.state === "cancelled" ? 0.55 : 1
                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 3 * root.unit
                                                anchors.rightMargin: 4 * root.unit
                                                spacing: 3 * root.unit
                                                Rectangle {
                                                    visible: !pill.modelData.allDay
                                                    Layout.alignment: Qt.AlignVCenter
                                                    Layout.preferredWidth: 6 * root.unit
                                                    Layout.preferredHeight: 6 * root.unit
                                                    radius: width / 2
                                                    color: pill.modelData.color !== "" ? pill.modelData.color : theme.accent
                                                }
                                                Txt {
                                                    visible: pill.modelData.time !== ""
                                                    Layout.alignment: Qt.AlignVCenter
                                                    text: pill.modelData.time
                                                    color: Qt.alpha(theme.foreground, 0.7)
                                                    font.pixelSize: root.px(10)
                                                }
                                                Txt {
                                                    Layout.fillWidth: true
                                                    Layout.alignment: Qt.AlignVCenter
                                                    text: pill.modelData.title
                                                    color: theme.foreground
                                                    font.pixelSize: root.px(10)
                                                    font.strikeout: pill.modelData.state === "declined"
                                                                    || pill.modelData.state === "cancelled"
                                                    elide: Text.ElideRight
                                                }
                                            }
                                        }
                                    }
                                    Txt {
                                        objectName: "calendarMonthMore"
                                        visible: modelData.more > 0
                                        x: 6 * root.unit
                                        width: parent.width - 9 * root.unit
                                        height: root.pillHeight
                                        verticalAlignment: Text.AlignVCenter
                                        text: modelData.moreText
                                        color: moreArea.containsMouse ? look.bright : Qt.alpha(theme.foreground, 0.7)
                                        font.pixelSize: root.px(10)
                                        elide: Text.ElideRight
                                        Accessible.role: Accessible.Button
                                        Accessible.name: text
                                        Accessible.onPressAction: root.showMore(modelData)
                                        MouseArea {
                                            id: moreArea
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.showMore(modelData)
                                        }
                                    }
                                    // The day's line of tasks (W2).
                                    CalendarTaskLine {
                                        line: modelData.task || null
                                        visible: !!modelData.task
                                        x: 3 * root.unit
                                        width: parent.width - 6 * root.unit
                                        height: root.pillHeight
                                    }
                                }
                            }
                        }

                        // The bars that span days, in their lanes.
                        Repeater {
                            model: row.modelData.bars
                            delegate: CalendarItem {
                                id: monthBar
                                required property var modelData
                                objectName: "calendarMonthBar"
                                visible: modelData.visible
                                item: modelData
                                squareLeft: modelData.continuesBefore
                                squareRight: modelData.continuesAfter
                                radius: 3 * root.unit
                                selectionWidth: 1
                                opacity: modelData.state === "cancelled" ? 0.55 : 1
                                readonly property real startX: modelData.startCol * row.cw + (modelData.continuesBefore ? 0 : 3 * root.unit)
                                readonly property real endX: (modelData.endCol + 1) * row.cw - (modelData.continuesAfter ? 0 : 3 * root.unit)
                                x: startX
                                width: Math.max(4, endX - startX)
                                y: root.numberLine + modelData.lane * root.pillLine
                                height: root.pillHeight
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: monthBar.modelData.continuesBefore ? 4 * root.unit : 0
                                    anchors.rightMargin: 4 * root.unit
                                    spacing: 4 * root.unit
                                    Rectangle {
                                        visible: !monthBar.modelData.continuesBefore && monthBar.modelData.state !== "unanswered"
                                        Layout.preferredWidth: 3 * root.unit
                                        Layout.fillHeight: true
                                        radius: width / 2
                                        color: monthBar.modelData.color !== "" ? monthBar.modelData.color : theme.accent
                                    }
                                    Txt {
                                        Layout.fillWidth: true
                                        Layout.alignment: Qt.AlignVCenter
                                        text: monthBar.modelData.title
                                        color: theme.foreground
                                        font.pixelSize: root.px(10)
                                        font.strikeout: monthBar.modelData.state === "declined"
                                                        || monthBar.modelData.state === "cancelled"
                                        elide: Text.ElideRight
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
