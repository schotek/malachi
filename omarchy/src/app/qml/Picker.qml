// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A menu for the keyboard, on the window's surface: a title and rows to
// pick one of. The messages' menu, a folder's menu, the folders a message
// can be moved to and the attachments to open or save are all this one
// list. j/k or the arrows move, Enter picks, Escape leaves; the window
// holds the keys (Main.qml) and says what a pick means.
Item {
    id: root

    property bool open: false
    property string title: ""
    // [{id, label, enabled, section, depth}]; a row may say more under its
    // label (detail: the status a transition leads to, why it is off) and
    // wait for something (busy: "Loading…").
    property var items: []
    property int current: -1
    // What the rows are for; the window reads it back with the pick.
    property string purpose: ""
    property int subject: -1

    signal picked(string purpose, string id, int subject)

    visible: open

    function px(n) { return Math.round(n * look.scale) }

    function show(purpose, title, items, subject) {
        if (!items || items.length === 0)
            return false
        root.purpose = purpose
        root.title = title
        root.items = items
        root.subject = subject === undefined ? -1 : subject
        root.current = -1
        root.open = true
        move(1)
        return true
    }
    function close() {
        root.open = false
        root.items = []
    }
    // The rows of a menu that came later (the Change Status menu once the
    // site answered): the cursor goes to the first that can be picked.
    function replace(items) {
        if (!root.open)
            return
        root.items = items
        root.current = -1
        move(1)
    }
    function rowHeight(item) {
        return root.px(item.detail ? 44 : 30)
    }
    // The next row that can be picked, that way; the cursor stays when
    // there is none.
    function move(delta) {
        let at = root.current
        for (let i = 0; i < root.items.length; ++i) {
            at += delta
            if (at < 0 || at >= root.items.length)
                return
            if (root.items[at].enabled) {
                root.current = at
                return
            }
        }
    }
    function rowsHeight() {
        let height = 0
        for (let i = 0; i < root.items.length; ++i)
            height += root.rowHeight(root.items[i]) + (root.items[i].section ? root.px(9) : 0)
        return height
    }
    function accept() {
        if (root.current < 0 || root.current >= root.items.length)
            return
        pick(root.current)
    }
    function pick(index) {
        const item = root.items[index]
        if (!item || !item.enabled)
            return
        const purpose = root.purpose, subject = root.subject
        close()
        root.picked(purpose, item.id, subject)
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: root.close()
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    Rectangle {
        objectName: "picker"
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(48), root.px(400))
        height: Math.min(parent.height - root.px(48), column.implicitHeight + root.px(28))
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        MouseArea { anchors.fill: parent }

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: root.px(14)
            spacing: root.px(8)
            Heading {
                objectName: "pickerTitle"
                text: root.title
                elide: Text.ElideRight
                Layout.fillWidth: true
                Layout.leftMargin: root.px(8)
            }
            ListView {
                id: rows
                objectName: "pickerRows"
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Counted from the rows, not asked of the view: a view
                // that is given no room makes one row and reports its
                // height as the content's.
                implicitHeight: root.rowsHeight()
                cacheBuffer: 100000
                model: root.items
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                currentIndex: root.current
                highlightFollowsCurrentItem: false
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                delegate: Item {
                    id: option
                    required property var modelData
                    required property int index
                    objectName: "pick" + index
                    width: ListView.view ? ListView.view.width : 0
                    height: root.rowHeight(modelData) + (modelData.section ? root.px(9) : 0)
                    Rule {
                        visible: !!option.modelData.section
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.topMargin: root.px(4)
                        height: 1
                    }
                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: root.rowHeight(option.modelData)
                        radius: theme.radius
                        color: option.index === root.current ? look.selection : "transparent"
                        Column {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: root.px(10) + (option.modelData.depth || 0) * root.px(14)
                            anchors.rightMargin: root.px(10)
                            Row {
                                width: parent.width
                                spacing: root.px(8)
                                Txt {
                                    visible: option.modelData.busy === true
                                    text: "◐"
                                    color: look.dim
                                    RotationAnimator on rotation {
                                        running: option.modelData.busy === true && root.open
                                        from: 0
                                        to: 360
                                        duration: 900
                                        loops: Animation.Infinite
                                    }
                                }
                                Txt {
                                    objectName: "pickLabel" + option.index
                                    width: parent.width - (option.modelData.busy === true ? x : 0)
                                    text: option.modelData.label
                                    color: !option.modelData.enabled ? look.dim
                                           : option.index === root.current ? look.bright : theme.foreground
                                    opacity: option.modelData.enabled || option.modelData.busy === true ? 1 : 0.6
                                    elide: Text.ElideRight
                                }
                            }
                            Txt {
                                objectName: "pickDetail" + option.index
                                visible: text !== ""
                                width: parent.width
                                text: option.modelData.detail || ""
                                color: look.dim
                                font.pixelSize: root.px(11)
                                elide: Text.ElideRight
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            onEntered: if (option.modelData.enabled) root.current = option.index
                            onClicked: root.pick(option.index)
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: root.px(8)
                spacing: root.px(20)
                Txt {
                    visible: !actionStyle.icons
                    text: "j k  ·  Enter  ·  Esc"
                    color: look.dim
                    font.pixelSize: root.px(10)
                    Layout.fillWidth: true
                }
                // As icons (Toolbar Display at Icons Only): the same three,
                // each with its key in the tooltip.
                Row {
                    objectName: "pickerIcons"
                    visible: actionStyle.icons
                    spacing: root.px(14)
                    Layout.fillWidth: true
                    KeyHint {
                        action: "pick"
                        keys: "j k"
                        // Omarchy catalog (omarchy/po)
                        label: qsTr("Move")
                        tint: look.dim
                        onActivated: root.move(1)
                    }
                    KeyHint {
                        button: true
                        primary: true
                        action: "choose"
                        keys: "Enter"
                        // Omarchy catalog (omarchy/po)
                        label: qsTr("Pick")
                        tint: look.dim
                        onActivated: root.accept()
                    }
                    KeyHint {
                        button: true
                        action: "cancel"
                        keys: "Esc"
                        label: translator.plain(qsTr("_Cancel"))
                        tint: look.dim
                        onActivated: root.close()
                    }
                }
            }
        }
    }
}
