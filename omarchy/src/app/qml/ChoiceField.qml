// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A row of a form that is one of a few choices: "‹ STARTTLS ›". Tab reaches
// it like a field; Left and Right while it has the keyboard choose. In the
// mouse's look (Toolbar Display at Icons Only) the arrows are buttons at
// the ends of the box and the choice stands between them.
ColumnLayout {
    id: root
    property string title: ""
    property var choices: []
    property int index: 0
    signal chosen(int index)

    spacing: Math.round(4 * look.scale)

    function step(delta) {
        const next = root.index + delta
        if (next >= 0 && next < root.choices.length)
            root.chosen(next)
    }

    Txt {
        text: root.title
        color: look.dim
        font.pixelSize: Math.round(11 * look.scale)
        Layout.fillWidth: true
        elide: Text.ElideRight
    }
    Rectangle {
        id: box
        objectName: root.objectName + "Box"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.round(30 * look.scale)
        radius: theme.radius
        color: "transparent"
        border.width: activeFocus ? 2 : 1
        border.color: activeFocus ? theme.accent : look.line
        activeFocusOnTab: true
        Keys.onLeftPressed: root.step(-1)
        Keys.onRightPressed: root.step(1)
        Txt {
            anchors.fill: parent
            anchors.rightMargin: actionStyle.icons ? back.width + Math.round(16 * look.scale) : Math.round(10 * look.scale)
            verticalAlignment: Text.AlignVCenter
            anchors.leftMargin: actionStyle.icons ? back.width + Math.round(16 * look.scale) : Math.round(10 * look.scale)
            text: actionStyle.icons ? (root.choices[root.index] || "")
                  : (root.index > 0 ? "‹  " : "   ") + (root.choices[root.index] || "") + (root.index < root.choices.length - 1 ? "  ›" : "")
            color: look.bright
            elide: Text.ElideRight
        }
        PushButton {
            id: back
            objectName: root.objectName + "Back"
            visible: actionStyle.icons
            enabled: root.index > 0
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Math.round(3 * look.scale)
            text: "‹"
            keys: "← →"
            square: true
            implicitHeight: Math.round(26 * look.scale)
            onClicked: { box.forceActiveFocus(); root.step(-1) }
        }
        PushButton {
            objectName: root.objectName + "On"
            visible: actionStyle.icons
            enabled: root.index < root.choices.length - 1
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.rightMargin: Math.round(3 * look.scale)
            text: "›"
            keys: "← →"
            square: true
            implicitHeight: Math.round(26 * look.scale)
            onClicked: { box.forceActiveFocus(); root.step(1) }
        }
        MouseArea {
            z: -1
            anchors.fill: parent
            onClicked: function (mouse) {
                box.forceActiveFocus()
                root.step(mouse.x < width / 2 ? -1 : 1)
            }
        }
    }
}
