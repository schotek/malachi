// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The date popover of the event editor (the GTK client's Gtk.Calendar
// under a date button): a month of days, ‹ › to step it, the day chosen
// lit and today ringed. A click on a day, or Enter on the day the arrows
// moved to, picks it ("YYYY-MM-DD"); Escape or a click beside it closes.
Popup {
    id: root
    // "YYYY-MM-DD"
    property string date: ""
    signal picked(string date)

    function px(n) { return Math.round(n * look.scale) }
    function iso(d) {
        const m = d.getMonth() + 1, day = d.getDate()
        return d.getFullYear() + "-" + (m < 10 ? "0" : "") + m + "-" + (day < 10 ? "0" : "") + day
    }
    function parse(s) {
        const p = s.split("-")
        return p.length === 3 ? new Date(parseInt(p[0], 10), parseInt(p[1], 10) - 1, parseInt(p[2], 10)) : new Date()
    }

    // The month on show and the day the keys rest on.
    property var month: new Date()
    property string cursor: ""
    onAboutToShow: {
        const d = parse(root.date)
        root.month = new Date(d.getFullYear(), d.getMonth(), 1)
        root.cursor = iso(d)
    }
    onOpened: grid.forceActiveFocus()
    function stepMonth(delta) { root.month = new Date(root.month.getFullYear(), root.month.getMonth() + delta, 1) }
    function moveCursor(days) {
        const d = parse(root.cursor)
        d.setDate(d.getDate() + days)
        root.cursor = iso(d)
        if (d.getMonth() !== root.month.getMonth() || d.getFullYear() !== root.month.getFullYear())
            root.month = new Date(d.getFullYear(), d.getMonth(), 1)
    }
    function pick(s) {
        root.close()
        root.picked(s)
    }

    readonly property int firstDay: Qt.locale().firstDayOfWeek
    readonly property var days: {
        const first = new Date(root.month.getFullYear(), root.month.getMonth(), 1)
        const back = (first.getDay() - root.firstDay + 7) % 7
        const out = []
        const today = iso(new Date())
        for (let i = 0; i < 42; ++i) {
            const d = new Date(first.getFullYear(), first.getMonth(), 1 - back + i)
            const s = iso(d)
            out.push({ date: s, number: d.getDate(), inMonth: d.getMonth() === first.getMonth(), today: s === today,
                       label: d.toLocaleDateString(Qt.locale(), Locale.LongFormat) })
        }
        return out
    }

    padding: px(10)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
    }

    contentItem: ColumnLayout {
        spacing: root.px(4)
        RowLayout {
            Layout.fillWidth: true
            Txt {
                Layout.fillWidth: true
                Layout.leftMargin: root.px(4)
                text: Qt.locale().standaloneMonthName(root.month.getMonth(), Locale.LongFormat) + " " + root.month.getFullYear()
                color: look.bright
                font.bold: true
                elide: Text.ElideRight
            }
            Repeater {
                model: [-1, 1]
                delegate: PushButton {
                    required property int modelData
                    objectName: modelData < 0 ? "eventDatePrevious" : "eventDateNext"
                    text: modelData < 0 ? "‹" : "›"
                    square: true
                    frameless: true
                    implicitHeight: root.px(26)
                    onClicked: root.stepMonth(modelData)
                }
            }
        }
        GridLayout {
            id: grid
            columns: 7
            rowSpacing: 0
            columnSpacing: 0
            focus: true
            Keys.onPressed: function (event) {
                if (event.key === Qt.Key_Left)
                    root.moveCursor(-1)
                else if (event.key === Qt.Key_Right)
                    root.moveCursor(1)
                else if (event.key === Qt.Key_Up)
                    root.moveCursor(-7)
                else if (event.key === Qt.Key_Down)
                    root.moveCursor(7)
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    root.pick(root.cursor)
                else
                    return
                event.accepted = true
            }
            Repeater {
                model: 7
                delegate: Txt {
                    required property int index
                    Layout.preferredWidth: root.px(32)
                    Layout.preferredHeight: root.px(20)
                    text: Qt.locale().dayName((root.firstDay + index) % 7, Locale.NarrowFormat)
                    color: look.dim
                    font.pixelSize: root.px(10)
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Repeater {
                model: root.days
                delegate: Item {
                    id: day
                    required property var modelData
                    readonly property bool chosen: modelData.date === root.date
                    readonly property bool atCursor: modelData.date === root.cursor
                    objectName: "eventDateDay"
                    Layout.preferredWidth: root.px(32)
                    Layout.preferredHeight: root.px(28)
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.label
                    Accessible.onPressAction: root.pick(modelData.date)
                    Rectangle {
                        anchors.centerIn: parent
                        width: root.px(26)
                        height: root.px(26)
                        radius: width / 2
                        color: day.chosen ? theme.accent : dayArea.containsMouse ? look.selection : "transparent"
                        border.width: day.modelData.today || (day.atCursor && !day.chosen) ? 1 : 0
                        border.color: day.atCursor ? look.bright : theme.accent
                        Txt {
                            anchors.centerIn: parent
                            text: day.modelData.number
                            color: day.chosen ? theme.accentForeground : theme.foreground
                            font.bold: day.chosen || day.modelData.today
                            font.pixelSize: root.px(12)
                            opacity: day.modelData.inMonth || day.chosen ? 1 : 0.4
                        }
                    }
                    MouseArea {
                        id: dayArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.pick(day.modelData.date)
                    }
                }
            }
        }
    }
}
