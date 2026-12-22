// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A row of Preferences, drawn by its kind (core/preferencesmodel.h): a
// switch "[x]", a choice or a number "‹ value ›", a line of information,
// an action, or an account with its state; on the Calendar page also a
// calendar (a switch with its colour and note) and the working days
// (seven toggles in one row, preferences_calendar.go); on the AI page a
// text (About You's text with its counter, or an account's note as its
// first characters; the window's sheet edits it) and a proposal (its
// note, wrapped, and where it came from); on the Rules page a rule (a
// switch, its name with a mark when it sends mail, its lines under it,
// why the daemon turned it off in the colour of danger). A choice whose
// entries cannot all be chosen says why (Assistant Uses): a tooltip on
// its value in the mouse's look, a dim line while the keyboard is on it
// in the text look. The window's keys change it; a click puts the
// keyboard on it.
//
// This is the row's shell: the centred column it draws in (at most 860 px
// wide, px(20) from the window's edges when narrower), the selection's
// band with the accent's bar, its buttons and its click; PreferenceBody
// draws the rest, the same on every page.
Rectangle {
    id: row
    required property var model
    required property string rowId
    required property string title
    required property string subtitle
    required property string kind
    required property var value
    required property var options
    required property string status
    required property string badge
    required property bool signIn
    // The row's buttons in the mouse's look (Integrations): "add",
    // "edit", "remove".
    required property var buttons
    // Their keys, from the window's table (Enter, Del).
    property string activateKeys: ""
    property string removeKeys: ""
    property bool current: false
    // The working day the keyboard is on (a days row that is current).
    property int dayIndex: 0
    readonly property var days: model.days || []
    readonly property bool on: model.enabled
    signal clicked()
    // The mouse's look (Toolbar Display at Icons Only): the row's own
    // switch and arrows do what Space and ← → do.
    signal switched()
    signal stepped(int delta)
    // Its Add… or Edit… button (Enter), its Remove button (Del).
    signal activated()
    signal removed()
    // A day of the working days clicked.
    signal dayToggled(int index)
    readonly property bool mouseLook: actionStyle.icons
    // A text row shown whole (About You's text, with its counter); an
    // account's note shows its first characters as the subtitle instead.
    readonly property bool textWhole: kind === "text" && subtitle === ""

    objectName: "row:" + rowId
    implicitHeight: body.implicitHeight
    color: "transparent"
    opacity: on ? 1 : 0.5

    function px(n) { return Math.round(n * look.scale) }

    // The centred column the row draws in.
    readonly property real columnWidth: Math.max(0, Math.min(row.px(860), row.width - row.px(40)))
    readonly property real columnX: Math.round((row.width - row.columnWidth) / 2)
    // Its buttons, whose room the body leaves free.
    readonly property bool buttonsShown: rowButtons.visible
    readonly property real buttonsWidth: rowButtons.width
    // An account without the Enabled switch (CalDAV, a web storage) has
    // none.
    readonly property bool isSwitch: kind === "toggle" || (kind === "account" && model.offersSwitch !== false)
                                     || kind === "calendar" || kind === "rule"
    readonly property bool isStepper: kind === "choice" || kind === "number"
    // A number whose subtitle is its value with the unit ("90 days"): the
    // subtitle stands in the value's place instead of describing it.
    readonly property bool unitValue: kind === "number" && subtitle.length <= 24
                                      && subtitle.startsWith(String(value) + " ")

    // The current row: the selection's band across the column and the
    // accent's bar on its left edge.
    Rectangle {
        objectName: "band"
        x: row.columnX
        width: row.columnWidth
        height: row.height
        color: row.current ? look.selection : "transparent"
        Rectangle {
            visible: row.current
            width: 3
            height: parent.height
            color: theme.accent
        }
    }

    PreferenceBody {
        id: body
        x: row.columnX
        width: row.columnWidth
        height: row.height
        row: rowArea.owner
    }

    // The mouse's look of a row of Integrations: frameless square icon
    // buttons at its right end, as the macOS rows have them, each with
    // its name and key in the tooltip. The text look has the keys in the
    // window's foot instead.
    Row {
        id: rowButtons
        objectName: "rowButtons"
        visible: row.mouseLook && row.buttons.length > 0 && (actionStyle.iconFamily !== "" || row.buttons.indexOf("button") >= 0)
        anchors.right: parent.right
        anchors.rightMargin: row.width - row.columnX - row.columnWidth + row.px(8)
        anchors.verticalCenter: parent.verticalCenter
        spacing: row.px(4)
        PushButton {
            objectName: "rowAdd"
            readonly property string glyphId: "prefsAdd"
            visible: row.buttons.indexOf("add") >= 0
            square: true
            frameless: true
            implicitHeight: row.px(30)
            fontFamily: actionStyle.iconFamily
            text: actionStyle.glyph(glyphId)
            tip: translator.plain(row.model.actionLabel || "")
            keys: row.activateKeys
            Accessible.name: tip
            enabled: row.on
            onClicked: row.activated()
        }
        PushButton {
            objectName: "rowEdit"
            readonly property string glyphId: "prefsEdit"
            visible: row.buttons.indexOf("edit") >= 0
            square: true
            frameless: true
            implicitHeight: row.px(30)
            fontFamily: actionStyle.iconFamily
            text: actionStyle.glyph(glyphId)
            tip: translator.plain(row.model.actionLabel || "")
            keys: row.activateKeys
            Accessible.name: tip
            onClicked: row.activated()
        }
        // The Calendar page's button of a property (Replace Password…,
        // Forget, Sign In…) or of a button row (Add CalDAV Calendar…,
        // Remove Account), with its own label.
        PushButton {
            objectName: "rowButton"
            visible: row.buttons.indexOf("button") >= 0
            implicitHeight: row.px(30)
            text: translator.plain(row.model.actionLabel || "")
            keys: row.activateKeys
            destructive: row.model.destructive === true
            enabled: row.on
            onClicked: row.activated()
        }
        PushButton {
            objectName: "rowRemove"
            readonly property string glyphId: "prefsRemove"
            visible: row.buttons.indexOf("remove") >= 0
            square: true
            frameless: true
            implicitHeight: row.px(30)
            fontFamily: actionStyle.iconFamily
            text: actionStyle.glyph(glyphId)
            tip: row.model.removeLabel ? translator.plain(row.model.removeLabel) : translator.plain(qsTr("Remove"))
            keys: row.removeKeys
            Accessible.name: tip
            onClicked: row.removed()
        }
    }
    // Under the row's switch, arrows and buttons, which take their own
    // clicks.
    MouseArea {
        id: rowArea
        readonly property var owner: row
        z: -1
        anchors.fill: parent
        onClicked: row.clicked()
    }
}
