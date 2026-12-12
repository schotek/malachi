// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// An action as a key: "a  Archive". The key in the accent color, the name
// beside it; a click does what the key does.
//
// With Preferences → General → Toolbar Display at Icons Only (Omarchy-only,
// `actionStyle.icons`) the action is its icon (app/actionicons.h, by
// `icon` or else `action`, ids of keytable), and the key and the name are
// its tooltip and what it says to assistive technology. What a hint is set
// to (a filter, a scope, a mode, an address: `value`) stays beside the
// icon as text, and a check is said to be checked or not. A hint without
// an action (a link of a placeholder: Search on the Server Too) stays
// text.
//
// The mouse's look goes further for two kinds of hint: a command of a
// window or a question (`button`: Send, Save, Next, Cancel…) is a real
// button with its name on it and its key in the tooltip (PushButton.qml),
// `primary` the one Enter does; a check (`checkable`) is a switch with its
// name beside it (ToggleSwitch.qml). Hints that only tell a key stay as
// they are.
Item {
    id: root
    property string keys: ""
    property string label: ""
    property bool enabled_: true
    // The id of the action in app/keytable.h (or one of
    // actionicons::extraIds): its icon.
    property string action: ""
    // The id of the icon where it is not the action's: the glyph of the
    // state a toggle is in (a star that is on or off, Collapse All or
    // Expand All).
    property string icon: ""
    // What the action is called where the label is left out (a narrow
    // quick-reply bar), or where the label is what it is set to.
    property string tip: label
    // What the action is set to at the moment (the filter, the scope of a
    // search, the mode of the quick reply, who a message is from): beside
    // the icon as text, and said with the name. Empty: an action alone.
    property string value: ""
    // A check (Include the quoted message, Remove the mail on this
    // computer too): said to be one, checked or not.
    property bool checkable: false
    property bool checked: false
    // A hint that only tells a key, with nothing to do on a click (Tab to
    // the next field): no hand, no click, not a button.
    property bool clickable: true
    // A command of a window or a question: a button in the mouse's look;
    // primary: the one Enter does, in the accent colour.
    property bool button: false
    property bool primary: false
    // A command that destroys (Delete of a question): its name in the
    // colour of danger.
    property bool destructive: false
    // "auto" follows the preference; "text" and "icons" force one (the
    // samples of the first start's question).
    property string display: "auto"
    // The colour of the icon (the key's colour as text: the accent).
    property color tint: theme.accent
    // The icon's size: a little larger than the text beside it.
    property int iconSize: Math.round(15 * look.scale)
    signal activated()
    // The pointer is on the hint (a row that shows it only under the
    // pointer keeps it while the pointer moves onto it).
    readonly property bool hovered: area.containsMouse || pushButton.hovered

    readonly property string glyph: {
        const id = icon !== "" ? icon : action
        return id !== "" ? actionStyle.glyph(id) : ""
    }
    // The mouse's look (icons, buttons, switches) is on.
    readonly property bool mouseLook: actionStyle.iconFamily !== ""
                                      && (display === "icons" || (display === "auto" && actionStyle.icons))
    readonly property bool buttonMode: button && clickable && mouseLook
    readonly property bool switchMode: checkable && !button && mouseLook
    readonly property bool iconMode: glyph !== "" && mouseLook && !buttonMode && !switchMode
    // An icon in a bar of buttons (the foot of a window): a square button
    // of the buttons' height, so that the bar is one row of buttons.
    readonly property bool besideButtons: {
        if (!iconMode || !parent)
            return false
        for (let i = 0; i < parent.children.length; ++i) {
            const c = parent.children[i]
            if (c !== root && c.buttonMode === true && c.visible)
                return true
        }
        return false
    }
    readonly property bool squareMode: iconMode && besideButtons && value === ""
    // The tooltip of the icon, as the text shows it: the key (left out
    // where it is the name, as From of a message that cannot change it),
    // the name, and what it is set to.
    readonly property string tipKeys: keys === tip ? "" : keys
    readonly property string tipValue: value === tip ? "" : value
    readonly property string tipText: [tipKeys, tip, tipValue].filter(s => s !== "").join("  ")
    readonly property bool clicks: clickable && enabled_

    // A check's name without the "[x] " the text look puts before it.
    readonly property string switchLabel: label.replace(/^\[[x ]\] /, "")

    implicitWidth: buttonMode ? pushButton.implicitWidth
                 : switchMode ? switchRow.implicitWidth
                 : squareMode ? pushButton.implicitHeight
                 : iconMode ? Math.max(iconRow.implicitWidth, Math.round(18 * look.scale)) : line.implicitWidth
    implicitHeight: buttonMode ? pushButton.implicitHeight
                  : switchMode ? Math.max(switchRow.implicitHeight, line.implicitHeight)
                  : squareMode ? pushButton.implicitHeight
                  : iconMode ? Math.max(iconRow.implicitHeight, line.implicitHeight) : line.implicitHeight
    opacity: enabled_ ? 1 : 0.45

    // What it says to assistive technology, on an item of its own that
    // is off with the action (the hint itself stays on, for the tooltip
    // of an action that is off): the name and what it is set to
    // ("Filter: Unread", a name and its value as a form reads, not a
    // sentence), the key, and a check's state.
    Item {
        objectName: "keyHintAccess"
        anchors.fill: parent
        enabled: root.enabled_
        Accessible.role: !root.clickable ? Accessible.StaticText : root.checkable ? Accessible.CheckBox : Accessible.Button
        Accessible.name: {
            const name = root.tip !== "" ? root.tip : root.keys
            return root.tipValue !== "" ? name + ": " + root.tipValue : name
        }
        Accessible.description: root.keys
        Accessible.checkable: root.checkable
        Accessible.checked: root.checked
        Accessible.onPressAction: if (root.clicks) root.activated()
        Accessible.onToggleAction: if (root.clicks) root.activated()
    }

    RowLayout {
        id: line
        visible: !root.iconMode && !root.buttonMode && !root.switchMode
        anchors.fill: parent
        spacing: Math.round(7 * look.scale)
        Txt {
            Accessible.ignored: true
            text: root.keys
            color: theme.accent
            font.bold: true
        }
        Txt {
            Accessible.ignored: true
            text: root.label
            color: root.destructive ? look.danger : area.containsMouse && root.clicks ? look.bright : theme.foreground
            Layout.fillWidth: true
            elide: Text.ElideRight
        }
    }
    // The icon: a glyph of a Nerd Font (the desktop's monospace on
    // Omarchy, actionStyle.iconFamily), a little larger than the text and
    // centred in the line's height, in the accent colour the key has as
    // text; what the action is set to beside it.
    // The frame of a square icon button (squareMode), as a button's.
    Rectangle {
        objectName: "keyHintFrame"
        visible: root.squareMode
        anchors.fill: parent
        radius: theme.radius
        color: area.pressed ? look.selection : area.containsMouse && root.clicks ? look.raised : "transparent"
        border.width: 1
        border.color: area.containsMouse && root.clicks ? look.dim : look.line
    }
    RowLayout {
        id: iconRow
        visible: root.iconMode
        anchors.fill: parent
        spacing: Math.round(6 * look.scale)
        Txt {
            id: iconText
            objectName: "keyHintIcon"
            Accessible.ignored: true
            text: root.glyph
            color: area.containsMouse && root.clicks ? look.bright : root.tint
            font.family: actionStyle.iconFamily
            font.pixelSize: root.iconSize
            horizontalAlignment: Text.AlignHCenter
            Layout.alignment: Qt.AlignVCenter
            Layout.fillWidth: root.value === ""
            // In a square the glyph's ink stands in its middle, not its box
            // (as PushButton's square icons): a glyph is drawn off the
            // middle of its own box.
            readonly property rect ink: root.squareMode && text !== "" ? iconInk.tightBoundingRect(text) : Qt.rect(0, 0, 0, 0)
            transform: Translate {
                x: iconText.ink.width > 0 ? Math.round(iconInk.advanceWidth(iconText.text) / 2 - (iconText.ink.x + iconText.ink.width / 2)) : 0
                y: iconText.ink.height > 0 ? Math.round(iconInk.height / 2 - iconInk.ascent - (iconText.ink.y + iconText.ink.height / 2)) : 0
            }
            FontMetrics {
                id: iconInk
                font: iconText.font
            }
        }
        Txt {
            objectName: "keyHintValue"
            Accessible.ignored: true
            visible: root.value !== ""
            text: root.value
            color: area.containsMouse && root.clicks ? look.bright : theme.foreground
            elide: Text.ElideRight
            Layout.alignment: Qt.AlignVCenter
            Layout.fillWidth: true
        }
    }
    // The mouse's look of a command: a button (its own accessible name is
    // left to keyHintAccess, as every hint's).
    PushButton {
        id: pushButton
        objectName: "keyHintButton"
        visible: root.buttonMode
        anchors.fill: parent
        Accessible.ignored: true
        text: root.label !== "" ? root.label : root.tip
        keys: root.keys
        primary: root.primary
        destructive: root.destructive
        enabled: root.enabled_
        onClicked: root.activated()
    }
    // The mouse's look of a check: a switch and its name; a click on
    // either switches it (the area below takes it).
    RowLayout {
        id: switchRow
        visible: root.switchMode
        anchors.fill: parent
        spacing: Math.round(8 * look.scale)
        ToggleSwitch {
            objectName: "keyHintSwitch"
            checked: root.checked
            editable: root.clicks
            Layout.alignment: Qt.AlignVCenter
        }
        Txt {
            Accessible.ignored: true
            text: root.switchLabel
            color: area.containsMouse && root.clicks ? look.bright : theme.foreground
            elide: Text.ElideRight
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
        }
    }
    MouseArea {
        id: area
        objectName: "keyHintArea"
        visible: !root.buttonMode
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: root.clickable ? Qt.LeftButton : Qt.NoButton
        cursorShape: root.clicks ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: if (root.clicks) root.activated()
    }
    // The tooltip, made only while it shows: the key in the accent colour
    // and the name beside it, as the text would read.
    Loader {
        objectName: "keyHintTip"
        active: root.iconMode && area.containsMouse
        sourceComponent: ToolTip {
            objectName: "keyHintTooltip"
            visible: true
            delay: 400
            padding: Math.round(7 * look.scale)
            contentItem: RowLayout {
                spacing: Math.round(7 * look.scale)
                Txt {
                    visible: text !== ""
                    text: root.tipKeys
                    color: theme.accent
                    font.bold: true
                }
                Txt {
                    visible: text !== ""
                    text: root.tip
                    color: theme.foreground
                }
                Txt {
                    visible: text !== ""
                    text: root.tipValue
                    color: look.bright
                }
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
