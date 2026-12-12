// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One line of plain text with the matches of a search marked under it:
// rectangles behind the text, measured with the text's own font, so that
// the text itself stays one plain-text label and no markup is ever built
// from a message. `ranges` are {start, length} in UTF-16 units of `text`.
Item {
    id: root
    property string text: ""
    property var ranges: []
    property alias color: label.color
    property alias font: label.font

    implicitHeight: label.implicitHeight
    implicitWidth: label.implicitWidth
    clip: true

    FontMetrics {
        id: metrics
        font: label.font
    }
    Repeater {
        model: root.ranges
        delegate: Rectangle {
            required property var modelData
            readonly property int from: modelData.start
            readonly property int count: modelData.length
            objectName: "match"
            visible: from >= 0 && count > 0 && from + count <= root.text.length
            x: metrics.advanceWidth(root.text.substring(0, from))
            width: metrics.advanceWidth(root.text.substring(from, from + count))
            height: root.height
            radius: Math.min(2, theme.radius)
            color: look.mark
        }
    }
    Txt {
        id: label
        anchors.fill: parent
        text: root.text
        elide: Text.ElideRight
        maximumLineCount: 1
    }
}
