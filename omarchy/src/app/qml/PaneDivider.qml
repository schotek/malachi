// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A divider of a row of panes that the mouse drags: the hairline (Rule)
// with a wider grip over it. It sets the width of the pane before it (on
// the left, on the right in a mirrored layout) and leaves the rest to the
// window: `resized` while it is dragged, `finished` when it is let go (the
// width is stored then, not on every move), `reset` on a double click
// (back to the width that follows the window).
Item {
    id: root
    // The pane's width now, and its bounds.
    property real size: 0
    property real minimum: 0
    property real maximum: 0
    // The pane sized is the one after the divider (a column on the
    // right): a drag to the left widens it.
    property bool sizesAfter: false
    // How wide the grip is, half on either side of the hairline.
    property int grip: Math.round(8 * look.scale)
    signal resized(int size)
    signal finished()
    signal reset()

    // Over the panes on either side, so that the grip's halves get the mouse.
    z: 1
    implicitWidth: 1
    Layout.preferredWidth: 1
    Layout.fillHeight: true

    Rule {
        anchors.fill: parent
        color: area.pressed || area.containsMouse ? look.dim : look.line
    }
    MouseArea {
        id: area
        objectName: root.objectName !== "" ? root.objectName + "Area" : ""
        x: Math.round((root.width - width) / 2)
        width: root.grip
        height: root.height
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SplitHCursor
        property real startX: 0
        property real startSize: 0
        onPressed: function (mouse) {
            startX = mapToItem(null, mouse.x, 0).x
            startSize = root.size
        }
        onPositionChanged: function (mouse) {
            if (!pressed)
                return
            // In the window's coordinates: the handle moves with the drag.
            const dx = mapToItem(null, mouse.x, 0).x - startX
            const next = startSize + ((root.LayoutMirroring.enabled !== root.sizesAfter) ? -dx : dx)
            root.resized(Math.round(Math.max(root.minimum, Math.min(root.maximum, next))))
        }
        onReleased: root.finished()
        onDoubleClicked: root.reset()
    }
}
