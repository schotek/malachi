// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// A small capsule: an account's kind, a draft, an issue's status. An
// outlined capsule has its text and its edge in the tint; a filled one
// lies on `fill` (the tint, faint, unless told otherwise) with its text in
// `textColor`, which a capsule that colours only its paper (the status of
// an issue, the count of a conversation, as internal/style has them) sets
// to the text colour of the window, so it reads in light and dark alike.
Rectangle {
    id: root
    property string text: ""
    property color tint: look.dim
    property bool filled: false
    property color fill: Qt.rgba(tint.r, tint.g, tint.b, 0.18)
    property color textColor: tint

    implicitWidth: label.implicitWidth + Math.round(12 * look.scale)
    implicitHeight: label.implicitHeight + Math.round(4 * look.scale)
    radius: Math.min(4, theme.radius)
    color: filled ? fill : "transparent"
    border.width: filled ? 0 : 1
    border.color: Qt.rgba(tint.r, tint.g, tint.b, 0.55)

    Txt {
        id: label
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.width - Math.round(8 * look.scale))
        text: root.text
        elide: Text.ElideRight
        font.pixelSize: Math.round(10 * look.scale)
        font.letterSpacing: 1
        color: root.textColor
    }
}
