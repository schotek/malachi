// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A case of the Board (widget/board_row.go): its state's dot, who and
// when, the title (the assistant's marked), the snippet, an issue's key and
// status, the deadline, the reminder and the badges. In the Columns it is
// a card on the board's surface (`card`), elsewhere a row of a list. A
// click selects it. Everything it shows is a row of `board.state`
// (app/boardbridge.h).
Item {
    id: root
    // The row (boardbridge.h: row).
    property var row: ({})
    property bool card: false
    // Its column is the Hot one: the card has a faint red wash.
    property bool hot: false
    readonly property bool selected: (board.state.selection || "") === (row.id || "") && (row.id || "") !== ""

    function px(n) { return Math.round(n * look.scale) }
    function stateColor(state) {
        switch (state) {
        case "hot": return look.danger
        case "you": return theme.accent
        case "them": return theme.colors.orange || theme.colors.yellow || theme.accent
        }
        return Qt.alpha(theme.foreground, 0.35)
    }

    objectName: "boardRow_" + (row.id || "")
    implicitHeight: body.implicitHeight + px(card ? 20 : 16)
    Accessible.role: Accessible.ListItem
    Accessible.name: row.spoken || row.title || ""

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.px(root.card ? 10 : 6)
        anchors.rightMargin: root.px(root.card ? 10 : 6)
        anchors.topMargin: root.px(root.card ? 4 : 1)
        anchors.bottomMargin: root.px(root.card ? 4 : 1)
        radius: theme.radius
        color: root.card ? (root.hot ? Qt.alpha(look.danger, 0.08) : Qt.alpha(theme.foreground, 0.045))
                         : root.selected ? look.selection : "transparent"
        border.width: root.card && root.selected ? 2 : 0
        border.color: theme.accent

        // Where the keyboard is, in a list.
        Rectangle {
            visible: !root.card && root.selected
            width: root.px(3)
            height: parent.height - root.px(12)
            anchors.verticalCenter: parent.verticalCenter
            radius: Math.min(2, theme.radius)
            color: theme.accent
        }

        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: root.px(12)
            anchors.rightMargin: root.px(10)
            spacing: root.px(2)

            RowLayout {
                Layout.fillWidth: true
                spacing: root.px(6)
                Rectangle {
                    width: root.px(9)
                    height: root.px(9)
                    radius: width / 2
                    color: root.stateColor(root.row.state || "")
                }
                Txt {
                    objectName: "boardRowPerson_" + (root.row.id || "")
                    text: root.row.person || ""
                    color: root.row.unread ? look.bright : theme.foreground
                    font.bold: !!root.row.unread
                    font.pixelSize: root.px(12)
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Txt {
                    visible: !!root.row.attachments
                    text: ""
                    color: look.dim
                }
                Txt {
                    visible: text !== ""
                    text: root.row.countText || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                }
                Txt {
                    text: root.row.time || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: root.px(6)
                Txt {
                    visible: text !== ""
                    text: root.row.issueKey || ""
                    color: theme.accent
                    font.pixelSize: root.px(11)
                }
                Txt {
                    objectName: "boardRowTitle_" + (root.row.id || "")
                    text: root.row.title || ""
                    color: root.row.unread ? look.bright : theme.foreground
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                StatusPill {
                    visible: (root.row.issueStatus || "") !== ""
                    text: root.row.issueStatus || ""
                    statusStyle: root.row.issueStyle || ""
                    under: root.selected && !root.card ? look.selection : theme.background
                }
            }
            Txt {
                visible: text !== ""
                Layout.fillWidth: true
                text: root.row.snippet || ""
                color: Qt.alpha(theme.foreground, 0.75)
                font.pixelSize: root.px(12)
                wrapMode: root.card ? Text.Wrap : Text.NoWrap
                maximumLineCount: root.card ? 3 : 1
                elide: Text.ElideRight
            }
            Flow {
                visible: (root.row.due || "") !== "" || (root.row.remind || "") !== "" || (root.row.badges || []).length > 0
                Layout.fillWidth: true
                Layout.topMargin: root.px(2)
                spacing: root.px(6)
                Pill {
                    visible: (root.row.due || "") !== ""
                    text: root.row.due || ""
                    tint: root.row.dueOverdue ? look.danger : theme.accent
                    filled: true
                }
                Pill {
                    visible: (root.row.remind || "") !== ""
                    text: root.row.remind || ""
                    filled: true
                }
                Repeater {
                    model: root.row.badges || []
                    delegate: Pill {
                        required property var modelData
                        text: modelData
                        tint: theme.accent
                        filled: true
                    }
                }
            }
        }
    }

    // A click selects the case; the right button opens its menu
    // (showCaseContextMenu: the case selected first).
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onClicked: function (mouse) {
            if (mouse.button === Qt.RightButton)
                board.action("menu", { id: root.row.id || "" })
            else
                board.action("select", { id: root.row.id || "" })
        }
    }
}
