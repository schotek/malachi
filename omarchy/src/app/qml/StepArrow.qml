// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// ‹ or › beside a value of Preferences in the mouse's look.
Item {
    id: root
    property string text: ""
    property bool current: false
    signal clicked()

    implicitHeight: Math.round(20 * look.scale)

    Txt {
        anchors.centerIn: parent
        text: root.text
        color: area.containsMouse ? theme.accent : root.current ? theme.foreground : look.dim
        font.bold: true
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
