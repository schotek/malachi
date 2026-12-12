// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One of a few choices side by side (an answer to an invitation, the unit
// and the days of a custom repeat): in the mouse's look a button that is
// lit while chosen, in the text look "[x] Name". A click chooses it; what
// it means is the row's.
Item {
    id: root
    property string text: ""
    property bool chosen: false
    property bool enabled_: true
    signal activated()

    implicitWidth: actionStyle.icons ? button.implicitWidth : hint.implicitWidth
    implicitHeight: actionStyle.icons ? button.implicitHeight : hint.implicitHeight
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
    Accessible.checkable: true
    Accessible.checked: chosen
    Accessible.onPressAction: if (root.enabled_) root.activated()

    PushButton {
        id: button
        visible: actionStyle.icons
        Accessible.ignored: true
        text: root.text
        active: root.chosen
        enabled: root.enabled_
        implicitHeight: Math.round(28 * look.scale)
        implicitWidth: Math.ceil(contentItem.implicitWidth) + Math.round(24 * look.scale)
        leftPadding: Math.round(12 * look.scale)
        rightPadding: Math.round(12 * look.scale)
        onClicked: root.activated()
    }
    KeyHint {
        id: hint
        visible: !actionStyle.icons
        anchors.fill: parent
        keys: ""
        label: (root.chosen ? "[x] " : "[ ] ") + root.text
        enabled_: root.enabled_
        onActivated: root.activated()
    }
}
