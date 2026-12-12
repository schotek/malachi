// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls

// A tooltip over what it fills (an attendee's address, an answer's name,
// a video call's link): plain text (Txt) in the look of the hints', made
// only while the pointer is on it. It takes no click.
MouseArea {
    id: root
    property string tip: ""

    hoverEnabled: true
    acceptedButtons: Qt.NoButton

    Loader {
        active: root.containsMouse && root.tip !== ""
        sourceComponent: ToolTip {
            visible: true
            delay: 600
            padding: Math.round(7 * look.scale)
            contentItem: Txt {
                text: root.tip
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
