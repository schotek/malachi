// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A promise the assistant found (board_columns.go boardCommitmentRow,
// shared by the Columns, the Today page and the detail): its text, its
// case (from whom, marked when the assistant named it) and by when. A
// click selects its case, as a card does; its tick marks it kept
// (setCommitmentDone, the GTK row's check button).
Item {
    id: root
    // The commitment (boardbridge.h: commitment).
    property var item: ({})

    function px(n) { return Math.round(n * look.scale) }

    objectName: "boardPromise_" + (item.id || "")
    implicitHeight: lines.implicitHeight + px(12)
    Accessible.role: Accessible.ListItem
    Accessible.name: item.spoken || item.text || ""

    ColumnLayout {
        id: lines
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: root.px(14)
        anchors.rightMargin: root.px(14) + tick.width
        spacing: root.px(2)
        Txt {
            Layout.fillWidth: true
            text: root.item.text || ""
            color: theme.foreground
            wrapMode: Text.Wrap
        }
        Txt {
            visible: text !== ""
            Layout.fillWidth: true
            text: root.item.from || ""
            color: look.dim
            font.pixelSize: root.px(11)
            wrapMode: Text.Wrap
        }
        Txt {
            visible: text !== ""
            text: root.item.due || ""
            color: theme.foreground
            font.pixelSize: root.px(11)
        }
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: board.action("select", { id: root.item.caseId || "" })
    }
    // The tick, over the row's click.
    KeyHint {
        id: tick
        objectName: "boardPromiseTick_" + (root.item.id || "")
        anchors.right: parent.right
        anchors.rightMargin: root.px(10)
        anchors.verticalCenter: parent.verticalCenter
        action: "boardPromise"
        label: board.state.texts ? (board.state.texts.markPromiseDone || "") : ""
        onActivated: board.action("setCommitmentDone", { commitment: root.item.id || "", done: true })
    }
}
