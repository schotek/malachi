// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// A switch of the mouse's look (Omarchy-only; Toolbar Display at Icons
// Only): a track and a knob, on in the accent colour. A click switches it
// (toggled); what it switches is said by the row it stands in, which also
// says its state to assistive technology. It draws no text and takes no
// keyboard focus: the window's keys stay as they are.
Item {
    id: root
    property bool checked: false
    property bool editable: true
    // False: it only shows a state that is changed elsewhere (no hand,
    // no click), not dimmed as one that is locked.
    property bool clickable: true
    signal toggled()

    implicitWidth: Math.round(34 * look.scale)
    implicitHeight: Math.round(18 * look.scale)
    opacity: editable ? 1 : 0.55

    Rectangle {
        objectName: "toggleTrack"
        anchors.fill: parent
        radius: height / 2
        color: root.checked ? theme.accent : "transparent"
        border.width: 1
        border.color: root.checked ? theme.accent : area.containsMouse && root.editable ? look.bright : look.dim
        Behavior on color { ColorAnimation { duration: 120 } }
    }
    Rectangle {
        objectName: "toggleKnob"
        width: root.height - Math.round(6 * look.scale)
        height: width
        radius: width / 2
        y: (root.height - height) / 2
        x: root.checked ? root.width - width - Math.round(3 * look.scale) : Math.round(3 * look.scale)
        color: root.checked ? theme.background : look.dim
        Behavior on x { NumberAnimation { duration: 120 } }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        anchors.margins: -Math.round(4 * look.scale)
        hoverEnabled: true
        enabled: root.editable && root.clickable
        cursorShape: Qt.PointingHandCursor
        onClicked: root.toggled()
    }
}
