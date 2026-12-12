// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// One item of a Board list: the List's sections (a heading, a case, the
// line of an empty section), a column of the Columns (a case, the
// placeholder of an empty column, the promises' heading and the promises)
// and the Today page's list (a section, a case, its empty line, "and N
// more", the promises). The kinds are board.state's (app/boardbridge.h);
// the List's heading is "heading", its empty line "empty".
Item {
    id: root
    property var entry: ({})
    // A case is a card (the Columns).
    property bool card: false
    // The card lies in the Hot column.
    property bool hot: false
    readonly property string kind: entry.kind || ""
    readonly property bool heading: kind === "heading" || kind === "section"

    function px(n) { return Math.round(n * look.scale) }
    function stateColor(state) {
        switch (state) {
        case "hot": return look.danger
        case "you": return theme.accent
        case "them": return theme.colors.orange || theme.colors.yellow || theme.accent
        }
        return Qt.alpha(theme.foreground, 0.35)
    }

    implicitHeight: kind === "case" ? caseRow.implicitHeight
                    : kind === "commitment" ? promise.implicitHeight
                    : kind === "placeholder" ? placeholder.implicitHeight + px(16)
                    : heading ? px(46)
                    : kind === "commitmentsHeading" ? px(34)
                    : line.implicitHeight + px(14)

    BoardRow {
        id: caseRow
        visible: root.kind === "case"
        anchors.left: parent.left
        anchors.right: parent.right
        row: root.entry.row || ({})
        card: root.card
        hot: root.hot
    }

    BoardPromise {
        id: promise
        visible: root.kind === "commitment"
        anchors.left: parent.left
        anchors.right: parent.right
        item: root.entry.commitment || ({})
    }

    // An empty column: a frame with the column's sentence.
    Rectangle {
        id: placeholder
        visible: root.kind === "placeholder"
        anchors.fill: parent
        anchors.margins: root.px(10)
        implicitHeight: placeholderText.implicitHeight + root.px(28)
        radius: theme.radius
        color: "transparent"
        border.width: 1
        border.color: Qt.alpha(theme.foreground, 0.3)
        Txt {
            id: placeholderText
            anchors.centerIn: parent
            width: parent.width - root.px(20)
            text: root.kind === "placeholder" ? (root.entry.text || "") : ""
            color: look.dim
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
        }
    }

    // A section's heading: a band tinted with its state's colour and a bar
    // of it at the start, so that the sections stand apart in the list;
    // on the band its state's dot, its title and its count.
    Rectangle {
        id: band
        visible: root.heading
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: root.px(8)
        anchors.rightMargin: root.px(8)
        anchors.bottomMargin: root.px(4)
        height: root.px(34)
        radius: theme.radius
        color: Qt.alpha((root.entry.state || "") !== "" ? root.stateColor(root.entry.state) : theme.foreground, 0.10)
        Rectangle {
            visible: (root.entry.state || "") !== ""
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: root.px(3)
            radius: width / 2
            color: root.stateColor(root.entry.state || "")
        }
    }
    RowLayout {
        visible: root.heading
        anchors.left: band.left
        anchors.right: band.right
        anchors.verticalCenter: band.verticalCenter
        anchors.leftMargin: root.px(12)
        anchors.rightMargin: root.px(8)
        spacing: root.px(8)
        Rectangle {
            visible: (root.entry.state || "") !== ""
            width: root.px(9)
            height: root.px(9)
            radius: width / 2
            color: root.stateColor(root.entry.state || "")
        }
        Txt {
            text: root.heading ? (root.entry.title || "") : ""
            color: theme.foreground
            font.bold: true
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Pill {
            visible: root.heading && (root.entry.count || 0) > 0
            text: String(root.entry.count || 0)
            filled: true
            textColor: theme.foreground
            fill: Qt.alpha(theme.foreground, 0.08)
        }
    }

    Heading {
        visible: root.kind === "commitmentsHeading"
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.leftMargin: root.px(16)
        anchors.bottomMargin: root.px(6)
        text: root.kind === "commitmentsHeading" ? (root.entry.text || "") : ""
    }

    // An empty section's line, or the Today page's "and N more".
    Txt {
        id: line
        objectName: root.kind === "more" ? "boardMore" : ""
        visible: root.kind === "empty" || root.kind === "more"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: root.px(16)
        anchors.rightMargin: root.px(16)
        text: root.kind === "empty" || root.kind === "more" ? (root.entry.text || "") : ""
        color: root.kind === "more" ? theme.accent : look.dim
        font.weight: root.kind === "more" ? Font.DemiBold : Font.Normal
        wrapMode: Text.Wrap
        Accessible.role: root.kind === "more" ? Accessible.Button : Accessible.StaticText
        MouseArea {
            enabled: root.kind === "more"
            anchors.fill: parent
            cursorShape: root.kind === "more" ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: board.action("showWaitingForYou")
        }
    }
}
