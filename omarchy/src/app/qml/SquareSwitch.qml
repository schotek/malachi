// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The switch of a row of Preferences in the mouse's look: a small square
// toggle, its knob on the left when off and on the right in the accent's
// colour when on.
Item {
    id: root
    property bool checked: false
    signal toggled()

    implicitWidth: Math.round(42 * look.scale)
    implicitHeight: Math.round(20 * look.scale)

    Rectangle {
        anchors.fill: parent
        radius: 2
        color: "transparent"
        border.width: 1
        border.color: area.containsMouse ? look.bright : look.line
    }
    Rectangle {
        readonly property real inset: Math.round(3 * look.scale)
        width: parent.height - 2 * inset
        height: width
        radius: 1
        y: inset
        x: root.checked ? parent.width - width - inset : inset
        color: root.checked ? theme.accent : Qt.alpha(theme.foreground, 0.35)
        Behavior on x { NumberAnimation { duration: 120 } }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        anchors.margins: -Math.round(2 * look.scale)
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.toggled()
    }
}
