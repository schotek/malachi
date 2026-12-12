// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls

// One occurrence on a view (a block of the time grid, a bar of the all-day
// row or of a month row, a pill of a month cell): its paper
// (CalendarFill), what it says (the children), the selection's outline in
// the accent, its label (calendar.BlockLabel) as tooltip and accessible
// name. A click opens it (the bridge's "open": the detail, or only the
// selection for an invitation in no calendar).
Item {
    id: root
    // The state's Item: key, title, state, color, label, selected, canOpen.
    property var item: ({})
    property bool filled: true
    property bool squareLeft: false
    property bool squareRight: false
    property real radius: Math.round(4 * look.scale)
    // The selection's outline (2 px on a block, 1 px on a month's pill).
    property int selectionWidth: 2
    default property alias content: inner.data

    readonly property string itemState: item && item.state ? item.state : "normal"
    readonly property bool selected: !!(item && item.selected)

    Accessible.role: Accessible.Button
    Accessible.name: item && item.label ? item.label : ""
    Accessible.onPressAction: calendar.action("open", { key: root.item.key })

    CalendarFill {
        anchors.fill: parent
        tint: root.item && root.item.color ? root.item.color : ""
        filled: root.filled
        itemState: root.itemState
        squareLeft: root.squareLeft
        squareRight: root.squareRight
        radius: root.radius
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        visible: area.containsMouse
        color: Qt.alpha(theme.foreground, 0.07)
    }
    Item {
        id: inner
        anchors.fill: parent
        clip: true
    }
    Rectangle {
        objectName: "calendarSelection"
        anchors.fill: parent
        visible: root.selected
        radius: root.radius
        color: "transparent"
        border.width: Math.max(1, Math.round(root.selectionWidth * look.scale))
        border.color: theme.accent
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        // A single click opens (as GTK): the detail beside it, or only the
        // selection for an invitation in no calendar. A double click does
        // nothing more.
        onClicked: calendar.action("open", { key: root.item.key })
    }
    Loader {
        active: area.containsMouse && root.item && root.item.label !== undefined && root.item.label !== ""
        sourceComponent: ToolTip {
            visible: true
            delay: 600
            padding: Math.round(7 * look.scale)
            contentItem: Txt {
                text: root.item.label
                color: theme.foreground
            }
            background: Rectangle {
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
            }
        }
    }
}
