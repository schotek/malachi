// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The one toast: a short sentence over the bottom of the window, and the
// button of the toast that follows a move ("Undo (Ctrl+Z)", as icons its
// icon). A click on the sentence sends it away.
// `source` is whose toast it is: the main window's `mail`, or a compose
// window's own object.
Rectangle {
    id: root
    objectName: "toast"
    property var source: mail
    visible: source.toastText !== ""

    function px(n) { return Math.round(n * look.scale) }

    width: Math.min(parent.width - px(32), line.implicitWidth + px(36))
    height: line.implicitHeight + px(20)
    radius: theme.radius
    color: look.raised
    border.width: 1
    border.color: look.line

    MouseArea {
        anchors.fill: parent
        onClicked: root.source.dismissToast()
    }
    RowLayout {
        id: line
        anchors.fill: parent
        anchors.leftMargin: root.px(18)
        anchors.rightMargin: root.px(18)
        spacing: root.px(18)
        Txt {
            objectName: "toastText"
            text: root.source.toastText
            color: look.bright
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Txt {
            visible: text !== "" && !actionStyle.icons
            objectName: "toastButton"
            text: root.source.toastButton
            color: theme.accent
            font.bold: true
            MouseArea {
                anchors.fill: parent
                anchors.margins: -root.px(8)
                cursorShape: Qt.PointingHandCursor
                onClicked: root.source.toastAction()
            }
        }
        // As an icon (Toolbar Display at Icons Only): the button's text and
        // its key in the tooltip.
        KeyHint {
            button: true
            objectName: "toastUndo"
            visible: root.source.toastButton !== "" && actionStyle.icons
            action: "undo"
            keys: mail.keyOf("undo")
            label: qsTr("Undo")
            onActivated: root.source.toastAction()
        }
    }
}
