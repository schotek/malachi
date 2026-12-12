// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A button of a window (Omarchy-only look): its name on it, always, and its
// key in the tooltip under the pointer. Whoever drives the client with the
// mouse clicks a button that says what it does; whoever drives it with the
// keys reads the key there once and uses it. The name and the key are
// plain text (Txt); the button takes no keyboard focus of its own: the
// window's Shortcuts keep the keys. `primary` is the default of a question,
// drawn in the accent colour.
Button {
    id: root
    // The key that does the same, shown in the tooltip ("Enter").
    property string keys: ""
    property bool primary: false
    // A choice that destroys (Delete of a question): its name in the
    // colour of danger.
    property bool destructive: false
    // The name in the tooltip beside the key, for a button that shows an
    // icon alone (its text a glyph of the icons' font: fontFamily).
    property string tip: ""
    property string fontFamily: ""
    // As wide as high: a button of an icon.
    property bool square: false
    // No frame until the pointer is on it: a small button inside something
    // that has a frame of its own (the ▾ of an attachment's tile).
    property bool frameless: false
    // A toggle that is on (Formatting while its bar shows): a light wash
    // of the accent behind an icon in the accent. Not Button's `checked`,
    // which a click would flip by itself and so cut the window's binding.
    property bool active: false
    readonly property string tipText: [keys, tip].filter(s => s !== "").join("  ")
    // The ink of a square button's icon: a glyph is drawn off the middle of
    // its own box (a paper plane leans right and up), so the icon is moved
    // by what its ink lies off the box's middle, and stands in the middle
    // of the button to the eye.
    readonly property rect ink: square && text !== "" ? inkMetrics.tightBoundingRect(text) : Qt.rect(0, 0, 0, 0)
    readonly property real inkDx: ink.width > 0 ? Math.round(inkMetrics.advanceWidth(text) / 2 - (ink.x + ink.width / 2)) : 0
    readonly property real inkDy: ink.height > 0 ? Math.round(inkMetrics.height / 2 - inkMetrics.ascent - (ink.y + ink.height / 2)) : 0

    focusPolicy: Qt.NoFocus
    // No room around the frame (the Material style keeps some above and
    // below): a button is as high as it is drawn.
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    implicitHeight: Math.round(34 * look.scale)
    implicitWidth: square ? implicitHeight
                          : Math.max(Math.round(96 * look.scale), Math.ceil(contentItem.implicitWidth) + leftPadding + rightPadding)
    hoverEnabled: true
    // A square button has no room at its sides: its icon is centred.
    padding: square ? 0 : Math.round(8 * look.scale)
    leftPadding: square ? 0 : Math.round(18 * look.scale)
    rightPadding: square ? 0 : Math.round(18 * look.scale)
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.description: keys

    contentItem: Txt {
        text: root.text
        color: root.primary ? theme.background : root.destructive ? look.danger : root.active ? theme.accent : look.bright
        font.bold: root.primary
        font.family: root.fontFamily !== "" ? root.fontFamily : Qt.application.font.family
        opacity: root.enabled ? 1 : 0.45
        // A button kept narrower than its name (who a message is from)
        // cuts the name, not the frame.
        elide: root.square ? Text.ElideNone : Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        transform: Translate { x: root.inkDx; y: root.inkDy }
    }
    FontMetrics {
        id: inkMetrics
        font: root.contentItem.font
    }
    background: Rectangle {
        implicitWidth: Math.round(96 * look.scale)
        implicitHeight: Math.round(34 * look.scale)
        radius: theme.radius
        color: root.primary ? (root.down ? Qt.darker(theme.accent, 1.2) : root.hovered ? Qt.lighter(theme.accent, 1.12) : theme.accent)
                            : root.down ? look.selection
                            : root.active ? Qt.alpha(theme.accent, root.hovered ? 0.22 : 0.14)
                            : root.hovered ? look.raised : "transparent"
        border.width: 1
        border.color: root.primary ? theme.accent : root.hovered ? look.dim
                    : root.active ? Qt.alpha(theme.accent, 0.3)
                    : root.frameless ? "transparent" : look.line
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        cursorShape: Qt.PointingHandCursor
    }
    // The key, made only while the pointer is on the button.
    Loader {
        objectName: "pushButtonTip"
        active: root.tipText !== "" && root.hovered
        sourceComponent: ToolTip {
            objectName: "pushButtonTooltip"
            visible: true
            delay: 400
            padding: Math.round(7 * look.scale)
            contentItem: Txt {
                text: root.tipText
                color: theme.accent
                font.bold: true
            }
            background: Rectangle {
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
            }
        }
    }
}
