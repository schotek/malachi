// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The paper of an occurrence (a block, a bar, a pill) as the GTK client's
// calendar stylesheet paints it (internal/style/calendar.go): the
// calendar's colour at 18 % over the window's background, so that light
// and dark themes both read; diagonal stripes of it over that for a
// tentative one; a dashed outline in it for an unanswered invitation. An
// end that goes on beyond the view is square.
Item {
    id: root
    // The calendar's colour ("" is the accent).
    property string tint: ""
    // The colour's fill (false: no paper, a pill with a dot).
    property bool filled: true
    // "normal" | "tentative" | "unanswered" | "declined" | "cancelled"
    property string itemState: "normal"
    property bool squareLeft: false
    property bool squareRight: false
    property real radius: Math.round(4 * look.scale)

    readonly property color colour: tint !== "" ? tint : theme.accent
    readonly property color paper: Qt.tint(theme.background, Qt.alpha(colour, 0.18))
    readonly property bool striped: itemState === "tentative"
    readonly property bool dashed: itemState === "unanswered"

    Rectangle {
        anchors.fill: parent
        visible: root.filled
        radius: root.radius
        color: root.paper
    }
    // The square ends: the paper again over the rounded corners.
    Rectangle {
        visible: root.filled && root.squareLeft
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Math.min(parent.width, root.radius * 2)
        color: root.paper
    }
    Rectangle {
        visible: root.filled && root.squareRight
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Math.min(parent.width, root.radius * 2)
        color: root.paper
    }
    // The stripes and the dashed outline, made only where they are drawn.
    Loader {
        anchors.fill: parent
        active: root.striped || root.dashed
        sourceComponent: Canvas {
            id: canvas
            readonly property color colour: root.colour
            readonly property bool striped: root.striped
            readonly property bool dashed: root.dashed
            onColourChanged: requestPaint()
            onStripedChanged: requestPaint()
            onDashedChanged: requestPaint()
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const w = width, h = height, r = Math.min(root.radius, w / 2, h / 2)
                if (striped) {
                    ctx.save()
                    ctx.beginPath()
                    ctx.roundedRect(0, 0, w, h, r, r)
                    ctx.clip()
                    ctx.strokeStyle = Qt.alpha(colour, 0.18)
                    // 4 px of colour and 4 px of air, at 45°.
                    ctx.lineWidth = 4 * look.scale
                    const step = 8 * look.scale * Math.SQRT2
                    ctx.beginPath()
                    for (let x = -h; x < w + h; x += step) {
                        ctx.moveTo(x, h)
                        ctx.lineTo(x + h, 0)
                    }
                    ctx.stroke()
                    ctx.restore()
                }
                if (dashed) {
                    // 3 px of line and 2 of air along each edge.
                    ctx.strokeStyle = colour
                    ctx.lineWidth = 1
                    ctx.beginPath()
                    const edge = function (x0, y0, x1, y1) {
                        const length = Math.hypot(x1 - x0, y1 - y0)
                        for (let at = 0; at < length; at += 5) {
                            const a = at / length, b = Math.min(at + 3, length) / length
                            ctx.moveTo(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a)
                            ctx.lineTo(x0 + (x1 - x0) * b, y0 + (y1 - y0) * b)
                        }
                    }
                    edge(0.5, 0.5, w - 0.5, 0.5)
                    edge(w - 0.5, 0.5, w - 0.5, h - 0.5)
                    edge(w - 0.5, h - 0.5, 0.5, h - 0.5)
                    edge(0.5, h - 0.5, 0.5, 0.5)
                    ctx.stroke()
                }
            }
        }
    }
}
