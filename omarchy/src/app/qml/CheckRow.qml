// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A row of a form that is switched or done: "[x] Title   detail", its
// subtitle under it. Tab reaches it like a field and Space switches it (a
// check box) or does it (box false: an action, "› Replace Token…"). Every
// text is plain: a space's key and name come from the site.
Rectangle {
    id: root
    property string title: ""
    property string subtitle: ""
    // At the end of the row, dim (a space's estimate of issues).
    property string detail: ""
    property bool checked: false
    // A check box; false: an action.
    property bool box: true
    property bool editable: true
    signal toggled()

    function px(n) { return Math.round(n * look.scale) }
    function take() { root.forceActiveFocus() }

    implicitHeight: column.implicitHeight + px(10)
    radius: theme.radius
    color: activeFocus ? look.selection : "transparent"
    opacity: editable ? 1 : 0.55
    // Always in the order of Tab: a row may hold the keyboard while it
    // is locked (a call runs).
    activeFocusOnTab: true
    Keys.onSpacePressed: if (root.editable) root.toggled()

    RowLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: root.px(8)
        anchors.rightMargin: root.px(8)
        spacing: root.px(10)
        // The mouse's look: a switch (a click on the row switches it too).
        ToggleSwitch {
            objectName: root.objectName === "" ? "" : root.objectName + "Switch"
            visible: root.box && actionStyle.icons
            checked: root.checked
            editable: root.editable
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: root.px(1)
            onToggled: { root.take(); root.toggled() }
        }
        Txt {
            visible: !(root.box && actionStyle.icons)
            Layout.alignment: Qt.AlignTop
            text: root.box ? (root.checked ? "[x]" : "[ ]") : "›"
            color: root.checked || !root.box || root.activeFocus ? theme.accent : look.dim
            font.bold: true
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: root.px(2)
            Txt {
                objectName: root.objectName === "" ? "" : root.objectName + "Title"
                text: root.title
                color: root.activeFocus ? look.bright : theme.foreground
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Txt {
                visible: text !== ""
                text: root.subtitle
                color: root.activeFocus ? theme.foreground : look.dim
                font.pixelSize: root.px(11)
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
        Txt {
            visible: text !== ""
            Layout.alignment: Qt.AlignTop
            text: root.detail
            color: root.activeFocus ? theme.foreground : look.dim
        }
    }
    MouseArea {
        anchors.fill: parent
        onClicked: {
            root.forceActiveFocus()
            if (root.editable)
                root.toggled()
        }
    }
}
