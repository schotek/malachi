// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The sidebar's month (calendar_sidebar.go buildMiniMonth): its title and
// ‹ › that step it, the weekdays, and six weeks of days; the days on show
// lie on a band with rounded ends, today's number in a filled circle,
// other months' days grey. A click on a day goes there.
ColumnLayout {
    id: root
    // state.sidebar.miniMonth
    property var mini: null
    property var texts: ({})

    function px(n) { return Math.round(n * look.scale) }

    spacing: root.px(2)

    RowLayout {
        Layout.fillWidth: true
        spacing: root.px(2)
        Txt {
            objectName: "miniMonthTitle"
            Layout.fillWidth: true
            Layout.leftMargin: root.px(4)
            text: root.mini ? root.mini.title : ""
            color: look.bright
            font.bold: true
            elide: Text.ElideRight
        }
        Repeater {
            model: [{ dir: -1, glyph: "‹" }, { dir: 1, glyph: "›" }]
            delegate: Rectangle {
                required property var modelData
                objectName: modelData.dir < 0 ? "miniMonthPrevious" : "miniMonthNext"
                Layout.preferredWidth: root.px(24)
                Layout.preferredHeight: root.px(24)
                radius: height / 2
                color: stepArea.containsMouse ? look.raised : "transparent"
                Accessible.role: Accessible.Button
                Accessible.name: modelData.dir < 0 ? (root.texts.previous || "") : (root.texts.next || "")
                Accessible.onPressAction: calendar.action("stepMiniMonth", { dir: modelData.dir })
                Txt {
                    anchors.centerIn: parent
                    text: modelData.glyph
                    color: stepArea.containsMouse ? look.bright : look.dim
                    font.pixelSize: root.px(16)
                }
                MouseArea {
                    id: stepArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: calendar.action("stepMiniMonth", { dir: modelData.dir })
                }
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        Layout.topMargin: root.px(2)
        columns: 7
        rowSpacing: 0
        columnSpacing: 0
        Repeater {
            model: root.mini ? root.mini.headers : []
            delegate: Txt {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.preferredHeight: root.px(18)
                text: modelData
                color: look.dim
                font.pixelSize: root.px(10)
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
        }
        Repeater {
            model: root.mini ? root.mini.days : []
            delegate: Item {
                id: day
                required property var modelData
                objectName: "miniMonthDay"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.preferredHeight: root.px(24)
                Accessible.role: Accessible.Button
                Accessible.name: modelData.label
                Accessible.onPressAction: calendar.action("goTo", { date: modelData.date })

                // The band of the days on show, round at its ends. Opaque
                // (the accent laid on the background), so that its round
                // end and the square half under it make one colour.
                Rectangle {
                    visible: day.modelData.shown
                    anchors.fill: parent
                    radius: day.modelData.bandStart || day.modelData.bandEnd ? height / 2 : 0
                    color: Qt.tint(theme.background, Qt.alpha(theme.accent, 0.15))
                    Rectangle {
                        visible: day.modelData.bandStart !== day.modelData.bandEnd
                        x: day.modelData.bandStart ? parent.width / 2 : 0
                        width: parent.width / 2
                        height: parent.height
                        color: parent.color
                    }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: root.px(21)
                    height: root.px(21)
                    radius: width / 2
                    color: day.modelData.today ? theme.accent : dayArea.containsMouse ? look.raised : "transparent"
                    Txt {
                        anchors.centerIn: parent
                        text: day.modelData.number
                        color: day.modelData.today ? theme.accentForeground : theme.foreground
                        font.bold: day.modelData.today
                        font.pixelSize: root.px(11)
                        opacity: day.modelData.today ? 1 : !day.modelData.inMonth ? 0.4 : day.modelData.weekend ? 0.7 : 1
                    }
                }
                MouseArea {
                    id: dayArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: calendar.action("goTo", { date: day.modelData.date })
                }
            }
        }
    }
}
