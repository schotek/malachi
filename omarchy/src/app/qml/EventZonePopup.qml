// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The time zone popover of the event editor (ee_zone): a search entry
// over the zones (calendar.timeZones, IANA names), the list filtered as
// it is typed. Enter picks the zone the arrows rest on (the first shown
// at first), a click picks one; Escape or a click beside it closes.
Popup {
    id: root
    // The zone of the event (lit in the list).
    property string zone: ""
    property string placeholder: ""
    signal picked(string zone)

    function px(n) { return Math.round(n * look.scale) }

    readonly property var shown: {
        const words = search.text.trim().toLowerCase().replace(/ /g, "_")
        const all = calendar.timeZones
        if (words === "")
            return all
        return all.filter(z => z.toLowerCase().indexOf(words) >= 0)
    }
    function pick(z) {
        root.close()
        root.picked(z)
    }

    onAboutToShow: {
        search.text = ""
        list.currentIndex = Math.max(0, root.shown.indexOf(root.zone))
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
    }
    onOpened: search.forceActiveFocus()

    width: px(320)
    height: px(360)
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
        spacing: root.px(8)
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: root.px(30)
            radius: theme.radius
            color: "transparent"
            border.width: search.activeFocus ? 2 : 1
            border.color: search.activeFocus ? theme.accent : look.line
            TextInput {
                id: search
                objectName: "eventZoneSearch"
                anchors.fill: parent
                anchors.leftMargin: root.px(10)
                anchors.rightMargin: root.px(10)
                verticalAlignment: TextInput.AlignVCenter
                font.family: "monospace"
                font.pixelSize: root.px(13)
                color: look.bright
                selectionColor: look.selection
                selectedTextColor: look.bright
                clip: true
                selectByMouse: true
                onTextEdited: list.currentIndex = 0
                Keys.onPressed: function (event) {
                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        if (list.currentIndex >= 0 && list.currentIndex < root.shown.length)
                            root.pick(root.shown[list.currentIndex])
                    } else if (event.key === Qt.Key_Down) {
                        list.currentIndex = Math.min(root.shown.length - 1, list.currentIndex + 1)
                    } else if (event.key === Qt.Key_Up) {
                        list.currentIndex = Math.max(0, list.currentIndex - 1)
                    } else {
                        return
                    }
                    event.accepted = true
                }
                Txt {
                    visible: search.text === ""
                    anchors.fill: parent
                    verticalAlignment: Text.AlignVCenter
                    text: root.placeholder
                    color: look.dim
                    font: search.font
                    elide: Text.ElideRight
                }
            }
        }
        ListView {
            id: list
            objectName: "eventZoneList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: root.shown
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Rectangle {
                id: row
                required property string modelData
                required property int index
                width: ListView.view.width
                height: root.px(26)
                radius: theme.radius
                color: ListView.isCurrentItem ? look.selection : rowArea.containsMouse ? Qt.alpha(theme.foreground, 0.07) : "transparent"
                Txt {
                    anchors.fill: parent
                    anchors.leftMargin: root.px(8)
                    anchors.rightMargin: root.px(8)
                    verticalAlignment: Text.AlignVCenter
                    text: row.modelData.replace(/_/g, " ")
                    color: row.modelData === root.zone ? theme.accent : theme.foreground
                    font.bold: row.modelData === root.zone
                    elide: Text.ElideRight
                }
                MouseArea {
                    id: rowArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.pick(row.modelData)
                }
            }
        }
    }
}
