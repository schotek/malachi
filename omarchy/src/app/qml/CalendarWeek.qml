// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Week and the Day (ui/internal/window/calendar_week.go,
// calendar_allday.go): the day header row, the all-day row, and the whole
// day as a grid that scrolls, its hour axis on the left, its blocks where
// the state puts them (calendar.LayoutDay, done in Go) and the now line.
// The state's metrics are the GTK views' px; they are drawn times the
// window's scale, and what goes back to Go (a minute of a double click)
// is in the state's units again.
Item {
    id: root
    // state.week or state.day
    property var grid: null
    property var metrics: ({})
    property bool dayView: false

    function px(n) { return Math.round(n * look.scale) }

    readonly property real unit: look.scale
    readonly property real hourHeight: (metrics.hourHeight || 60) * unit
    readonly property real axisWidth: (metrics.axisWidth || 60) * unit
    readonly property var days: grid && grid.days ? grid.days : []
    readonly property int dayCount: Math.max(1, days.length)
    readonly property real columnWidth: (width - axisWidth) / dayCount
    readonly property int allDayLanes: grid && grid.allDay ? grid.allDay.lanes : 0
    // A lane is an 18 px bar with a pixel of air above and below; 2 px
    // above the first; never lower than 36 px (cal-allday-cell).
    // The days' lines of tasks (W2), a lane under the bars.
    readonly property var taskLines: grid && grid.allDay && grid.allDay.tasks ? grid.allDay.tasks : []
    readonly property int taskLanes: taskLines.length > 0 ? 1 : 0
    readonly property real allDayHeight: Math.max(36, 2 + (allDayLanes + taskLanes) * 20) * unit

    // The first scroll (calendar_week.go applyScroll): the grid scrolls to
    // scrollMinute (minus scrollAbove) on its first show for these days
    // and while its height changes, until the user scrolls.
    property bool autoScroll: true
    property bool applying: false
    property real appliedHeight: -1
    readonly property string daysKey: days.map(d => d.date).join(",")
    readonly property int scrollMinute: grid ? grid.scrollMinute : 0
    onDaysKeyChanged: {
        autoScroll = true
        Qt.callLater(applyScroll)
    }
    onScrollMinuteChanged: Qt.callLater(applyScroll)
    function applyScroll() {
        if (!autoScroll || !grid || flick.height <= 0)
            return
        const target = Math.max(0, scrollMinute * hourHeight / 60 - (metrics.scrollAbove || 10) * unit)
        applying = true
        flick.contentY = Math.min(target, Math.max(0, flick.contentHeight - flick.height))
        appliedHeight = flick.height
        applying = false
    }

    // The selection moved (the arrows): its block comes into sight.
    readonly property string selection: calendar.state.selection || ""
    onSelectionChanged: Qt.callLater(showSelection)
    function showSelection() {
        if (!grid || selection === "")
            return
        const blocks = grid.blocks || []
        for (let i = 0; i < blocks.length; ++i) {
            if (blocks[i].key !== selection)
                continue
            const top = blocks[i].top * hourHeight / 60, bottom = blocks[i].bottom * hourHeight / 60
            if (top < flick.contentY)
                flick.contentY = Math.max(0, top - px(8))
            else if (bottom > flick.contentY + flick.height)
                flick.contentY = Math.max(0, Math.min(top - px(8), flick.contentHeight - flick.height))
            return
        }
    }

    function weekdayColor(day) { return day.weekend ? Qt.alpha(look.dim, 0.75) : look.dim }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The day header row: the weekday and the day's number, today's
        // in a filled circle, weekends grey.
        Item {
            objectName: "calendarDayHeader"
            Layout.fillWidth: true
            Layout.preferredHeight: (root.metrics.dayHeaderHeight || 40) * root.unit
            Repeater {
                model: root.days
                delegate: Column {
                    required property var modelData
                    required property int index
                    x: root.axisWidth + index * root.columnWidth
                    width: root.columnWidth
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: root.px(1)
                    Txt {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData.weekday
                        color: root.weekdayColor(modelData)
                        font.pixelSize: root.px(11)
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.max(root.px(24), number.implicitWidth + root.px(8))
                        height: root.px(24)
                        radius: height / 2
                        color: modelData.today ? theme.accent : "transparent"
                        Txt {
                            id: number
                            anchors.centerIn: parent
                            text: modelData.number
                            color: modelData.today ? theme.accentForeground
                                                   : modelData.weekend ? Qt.alpha(theme.foreground, 0.5) : theme.foreground
                            font.bold: modelData.today
                        }
                    }
                }
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        // The all-day row: its caption, a separator at each day's start,
        // weekends shaded, and the bars in their lanes. A double click on
        // its empty part is New Event on that day.
        Item {
            id: allDay
            objectName: "calendarAllDay"
            Layout.fillWidth: true
            Layout.preferredHeight: root.allDayHeight
            Txt {
                x: 0
                y: root.px(4)
                width: root.axisWidth - root.px(8)
                height: parent.height - root.px(4)
                text: root.grid && root.grid.allDay ? root.grid.allDay.caption : ""
                color: look.dim
                font.pixelSize: root.px(10)
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Repeater {
                model: root.days
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    x: root.axisWidth + index * root.columnWidth
                    width: root.columnWidth
                    height: allDay.height
                    color: modelData.weekend ? Qt.alpha(theme.foreground, 0.03) : "transparent"
                    Rule { width: 1; height: parent.height }
                }
            }
            MouseArea {
                x: root.axisWidth
                width: parent.width - root.axisWidth
                height: parent.height
                onDoubleClicked: function (mouse) {
                    const i = Math.floor(mouse.x / root.columnWidth)
                    if (i >= 0 && i < root.days.length)
                        calendar.action("newEventAt", { date: root.days[i].date, origin: "allDay" })
                }
            }
            Repeater {
                model: root.grid && root.grid.allDay ? root.grid.allDay.bars : []
                delegate: CalendarItem {
                    required property var modelData
                    objectName: "calendarAllDayBar"
                    visible: modelData.lane < root.allDayLanes
                    item: modelData
                    squareLeft: modelData.continuesBefore
                    squareRight: modelData.continuesAfter
                    readonly property real startX: root.axisWidth + modelData.first * root.columnWidth
                                                 + (modelData.continuesBefore ? 0 : 2 * root.unit)
                    readonly property real endX: root.axisWidth + (modelData.last + 1) * root.columnWidth
                                                  - (modelData.continuesAfter ? 0 : 2 * root.unit)
                    x: startX
                    width: Math.max(4, endX - startX)
                    y: (2 + modelData.lane * 20 + 1) * root.unit
                    height: 18 * root.unit
                    Txt {
                        anchors.fill: parent
                        anchors.leftMargin: root.px(6)
                        anchors.rightMargin: root.px(6)
                        verticalAlignment: Text.AlignVCenter
                        text: modelData.title
                        color: theme.foreground
                        font.pixelSize: root.px(11)
                        font.bold: true
                        font.strikeout: modelData.state === "declined" || modelData.state === "cancelled"
                        opacity: modelData.state === "cancelled" ? 0.6 : 1
                        elide: Text.ElideRight
                    }
                }
            }
            Repeater {
                model: root.taskLines
                delegate: CalendarTaskLine {
                    required property var modelData
                    required property int index
                    line: modelData
                    visible: !!modelData
                    x: root.axisWidth + index * root.columnWidth + 2 * root.unit
                    width: Math.max(4, root.columnWidth - 4 * root.unit)
                    y: (2 + root.allDayLanes * 20 + 1) * root.unit
                    height: 18 * root.unit
                }
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        // The whole day.
        Flickable {
            id: flick
            objectName: "calendarGrid"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: 24 * root.hourHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            onHeightChanged: Qt.callLater(root.applyScroll)
            // A move of the user's (not ours, not one while the height
            // settles) ends the first scroll's rule until other days show.
            onContentYChanged: {
                if (!root.applying && root.autoScroll && height === root.appliedHeight)
                    root.autoScroll = false
            }
            Component.onCompleted: Qt.callLater(root.applyScroll)

            Item {
                id: day
                width: flick.width
                height: flick.contentHeight

                // Weekends shaded, today's column tinted.
                Repeater {
                    model: root.days
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        x: root.axisWidth + index * root.columnWidth
                        width: root.columnWidth
                        height: day.height
                        color: modelData.today ? Qt.alpha(theme.accent, 0.06)
                                               : modelData.weekend ? Qt.alpha(theme.foreground, 0.03) : "transparent"
                    }
                }
                // The hour lines (into the axis a little) and the half hours.
                Repeater {
                    model: 23
                    delegate: Rectangle {
                        required property int index
                        x: root.axisWidth - 4 * root.unit
                        y: Math.round((index + 1) * root.hourHeight)
                        width: day.width - x
                        height: 1
                        color: look.line
                    }
                }
                Repeater {
                    model: 24
                    delegate: Rectangle {
                        required property int index
                        x: root.axisWidth
                        y: Math.round(index * root.hourHeight + root.hourHeight / 2)
                        width: day.width - x
                        height: 1
                        color: Qt.alpha(theme.foreground, 0.06)
                    }
                }
                // The day separators.
                Repeater {
                    model: root.dayCount
                    delegate: Rectangle {
                        required property int index
                        x: Math.round(root.axisWidth + index * root.columnWidth)
                        width: 1
                        height: day.height
                        color: look.line
                    }
                }
                // A double click on empty time: New Event at that minute
                // (Go rounds it to the half hour).
                MouseArea {
                    objectName: "calendarSlots"
                    x: root.axisWidth
                    width: day.width - root.axisWidth
                    height: day.height
                    onDoubleClicked: function (mouse) {
                        if (root.days.length === 0)
                            return
                        const i = Math.min(root.days.length - 1, Math.max(0, Math.floor(mouse.x / root.columnWidth)))
                        const minute = Math.max(0, Math.min(24 * 60 - 1, Math.floor(mouse.y * 60 / root.hourHeight)))
                        calendar.action("newEventAt", { date: root.days[i].date, minute: minute, origin: "slot" })
                    }
                }
                // The hour axis: a label of 2 × labelAbove centred on its line.
                Repeater {
                    model: root.grid ? root.grid.hours : []
                    delegate: Txt {
                        required property var modelData
                        required property int index
                        readonly property real above: (root.metrics.labelAbove || 10) * root.unit
                        x: 0
                        y: (index + 1) * root.hourHeight - above
                        width: root.axisWidth - 8 * root.unit
                        height: 2 * above
                        text: modelData
                        color: look.dim
                        font.pixelSize: root.px(10)
                        horizontalAlignment: Text.AlignRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                // The blocks.
                Repeater {
                    model: root.grid ? root.grid.blocks : []
                    delegate: CalendarItem {
                        id: block
                        required property var modelData
                        objectName: "calendarBlock"
                        item: modelData
                        readonly property real share: (root.columnWidth - 4 * root.unit) / Math.max(1, modelData.columns)
                        x: Math.round(root.axisWidth + modelData.day * root.columnWidth + root.unit + modelData.column * share)
                        y: Math.round(modelData.top * root.hourHeight / 60 + root.unit)
                        width: Math.max(4, Math.round(share) - 2 * root.unit)
                        height: Math.max(4, (modelData.bottom - modelData.top) * root.hourHeight / 60 - 2 * root.unit)
                        readonly property bool struck: modelData.state === "declined" || modelData.state === "cancelled"
                        readonly property real faded: modelData.state === "cancelled" ? 0.6 : 1

                        Rectangle {
                            id: bar
                            visible: modelData.state !== "unanswered"
                            width: 3 * root.unit
                            height: parent.height
                            radius: width / 2
                            color: modelData.color !== "" ? modelData.color : theme.accent
                        }
                        Column {
                            x: bar.visible ? bar.width + 4 * root.unit : 4 * root.unit
                            y: root.unit
                            width: parent.width - x - 3 * root.unit
                            spacing: 0
                            RowLayout {
                                width: parent.width
                                spacing: root.px(2)
                                Txt {
                                    Layout.fillWidth: true
                                    text: modelData.title
                                    color: theme.foreground
                                    font.pixelSize: root.px(11)
                                    font.bold: true
                                    font.strikeout: block.struck
                                    opacity: block.faded
                                    elide: Text.ElideRight
                                }
                                // An unanswered invitation's "?" (a symbol, no msgid).
                                Rectangle {
                                    visible: modelData.state === "unanswered"
                                    Layout.alignment: Qt.AlignTop
                                    Layout.preferredWidth: root.px(13)
                                    Layout.preferredHeight: root.px(13)
                                    radius: width / 2
                                    color: theme.accent
                                    Txt {
                                        anchors.centerIn: parent
                                        text: "?"
                                        color: theme.accentForeground
                                        font.pixelSize: root.px(9)
                                        font.bold: true
                                    }
                                }
                            }
                            Txt {
                                visible: modelData.showTime
                                width: parent.width
                                text: modelData.time
                                color: Qt.alpha(theme.foreground, 0.75)
                                font.pixelSize: root.px(10)
                                font.strikeout: block.struck
                                opacity: block.faded
                                elide: Text.ElideRight
                            }
                            Txt {
                                visible: root.dayView && modelData.showPlace && modelData.place !== ""
                                width: parent.width
                                text: modelData.place
                                color: Qt.alpha(theme.foreground, 0.75)
                                font.pixelSize: root.px(10)
                                font.strikeout: block.struck
                                opacity: block.faded
                                elide: Text.ElideRight
                            }
                            // The recurring symbol, the video call (Day
                            // view) and the attendees' count.
                            Txt {
                                readonly property bool glyphs: actionStyle.iconFamily !== ""
                                visible: modelData.showSymbols && text !== ""
                                width: parent.width
                                text: [modelData.recurring ? (glyphs ? "" : "↻") : "",
                                       root.dayView && modelData.videoCall ? (glyphs ? "" : "▶") : "",
                                       modelData.attendees > 0 ? (glyphs ? " " : "") + modelData.attendees : ""]
                                      .filter(s => s !== "").join("  ")
                                color: Qt.alpha(theme.foreground, 0.75)
                                font.family: glyphs ? actionStyle.iconFamily : Qt.application.font.family
                                font.pixelSize: root.px(10)
                                opacity: block.faded
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
                // The now line: red, its dot left of today's column, over
                // every block.
                Item {
                    objectName: "calendarNowLine"
                    readonly property var now: root.grid ? root.grid.now : null
                    visible: !!(now && now.shown)
                    x: root.axisWidth + (now ? now.day : 0) * root.columnWidth - 4 * root.unit
                    y: (now ? now.minute : 0) * root.hourHeight / 60 - 4 * root.unit
                    width: root.columnWidth + 4 * root.unit
                    height: 8 * root.unit
                    Rectangle {
                        x: 4 * root.unit
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - x
                        height: Math.max(1.5, 1.5 * root.unit)
                        color: look.danger
                    }
                    Rectangle {
                        width: parent.height
                        height: parent.height
                        radius: width / 2
                        color: look.danger
                    }
                }
            }
        }
    }
}
