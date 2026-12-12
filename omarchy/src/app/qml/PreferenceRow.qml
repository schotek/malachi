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
// The look of Omarchy's settings screens: the row draws in a centred
// column (at most 860 px wide, px(20) from the window's edges when
// narrower), its title in a left column and its value or control in a
// second column that starts at the same x in every row; in a narrow
// window both columns shrink and the title is elided. The current row has the selection's band and an
// accent bar on its left edge. A setting's description shows under it
// while the keyboard is on it, and as a tooltip on hover otherwise.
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
    // The last row of its group: the next group's heading is under it.
    property bool lastInGroup: false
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
    implicitHeight: body.implicitHeight + row.px(10)
    color: "transparent"
    opacity: on ? 1 : 0.5

    function px(n) { return Math.round(n * look.scale) }

    // The centred column the row draws in.
    readonly property real columnWidth: Math.max(0, Math.min(row.px(860), row.width - row.px(40)))
    readonly property real columnX: Math.round((row.width - row.columnWidth) / 2)
    // Inside the column: after the accent bar on the left, before the
    // row's buttons (mouse's look) on the right.
    readonly property real padLeft: row.px(16)
    readonly property real padRight: rowButtons.visible ? rowButtons.width + row.px(20) : row.px(12)
    readonly property real innerWidth: Math.max(0, row.columnWidth - row.padLeft - row.padRight)
    readonly property bool isSwitch: kind === "toggle" || kind === "account" || kind === "calendar" || kind === "rule"
    readonly property bool isStepper: kind === "choice" || kind === "number"
    // The rows with a value or control in the second column; the others
    // (an action, a proposal) take the whole width for their title.
    readonly property bool hasValue: isSwitch || isStepper || kind === "days" || kind === "info" || kind === "key"
                                     || kind === "text"
    // The subtitle is a setting's description (shown while current, a
    // tooltip otherwise); of the other kinds it is the row's content.
    readonly property bool describes: (kind === "toggle" || isStepper || kind === "action" || kind === "days") && !unitValue
    // A number whose subtitle is its value with the unit ("90 days"): the
    // subtitle stands in the value's place instead of describing it.
    readonly property bool unitValue: kind === "number" && subtitle.length <= 24
                                      && subtitle.startsWith(String(value) + " ")
    readonly property real gap: row.px(16)
    // A third of the column when it is wide; in a narrow one it gives way
    // as the value's column does (at least px(220) while that leaves the
    // value 58 % of the row).
    readonly property real labelWidth: hasValue ? Math.min(row.innerWidth, Math.round(Math.max(row.columnWidth * 0.35,
                                                                                               Math.min(row.px(220), row.innerWidth * 0.42))))
                                                : row.innerWidth
    readonly property real valueX: hasValue ? row.labelWidth + row.gap : 0
    readonly property real valueWidth: Math.max(0, row.innerWidth - row.valueX)
    readonly property real glyphWidth: row.px(26)
    // The value between its arrows, the column's spacing on either side.
    readonly property real slotWidth: Math.max(row.px(24), Math.min(row.px(180), row.valueWidth - 2 * row.glyphWidth - 2 * row.px(10)))

    // What stands in the value's column.
    readonly property string valueText: {
        switch (row.kind) {
        case "choice":
            return row.mouseLook ? translator.plain(String(row.options[row.value] || ""))
                                 : "‹  " + translator.plain(String(row.options[row.value] || "")) + "  ›"
        case "number":
            return row.mouseLook ? (row.unitValue ? row.subtitle : String(row.value))
                                 : "‹  " + (row.unitValue ? row.subtitle : row.value) + "  ›"
        default:
            return ""
        }
    }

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

    ColumnLayout {
        id: body
        x: row.columnX + row.padLeft
        width: row.innerWidth
        anchors.verticalCenter: parent.verticalCenter
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            spacing: row.gap

            // The label's column.
            RowLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: row.labelWidth
                Layout.maximumWidth: row.labelWidth
                Layout.minimumHeight: row.px(24)
                spacing: row.px(10)
                // A calendar's colour (prefsSwatch).
                Rectangle {
                    objectName: "swatch"
                    visible: row.kind === "calendar"
                    Layout.preferredWidth: row.px(12)
                    Layout.preferredHeight: row.px(12)
                    radius: row.px(3)
                    color: row.model.color || theme.accent
                }
                Txt {
                    id: rowTitle
                    objectName: "title"
                    text: row.title
                    color: row.model.destructive ? look.danger
                         : row.current ? theme.accent
                         : row.kind === "action" && (row.rowId === "add-account" || row.rowId === "rule-add"
                                                     || row.rowId.startsWith("cal:")) ? theme.accent
                         : row.model.dim ? look.dim : theme.foreground
                    // A proposal's note is shown whole (GTK: title-lines 0).
                    elide: row.kind === "proposal" ? Text.ElideNone : Text.ElideRight
                    wrapMode: row.kind === "proposal" ? Text.Wrap : Text.NoWrap
                    Layout.fillWidth: true
                }
                // A rule that sends mail (preferences_rules.go: the
                // mail-send icon before its name; a word without the
                // icon font).
                Txt {
                    objectName: "ruleOutgoing"
                    readonly property string glyphId: "ruleOutgoing"
                    visible: row.kind === "rule" && row.model.outgoing === true
                    text: actionStyle.iconFamily !== "" ? actionStyle.glyph(glyphId) : "→✉"
                    font.family: actionStyle.iconFamily !== "" ? actionStyle.iconFamily : "monospace"
                    color: look.dim
                }
                Txt {
                    visible: text !== ""
                    text: row.badge
                    color: look.dim
                    font.pixelSize: row.px(10)
                    font.letterSpacing: 1
                }
            }

            // The value's column: every row's starts at the same x.
            RowLayout {
                visible: row.hasValue
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: row.valueWidth
                Layout.maximumWidth: row.valueWidth
                Layout.minimumHeight: row.px(24)
                spacing: row.px(10)

                // The mouse's look of a switch: a small square toggle,
                // its knob on the left when off and on the right in the
                // accent's colour when on.
                Item {
                    id: squareSwitch
                    objectName: "switch"
                    property bool checked: row.value === true
                    signal toggled()
                    visible: row.mouseLook && row.isSwitch
                    implicitWidth: row.px(42)
                    implicitHeight: row.px(20)
                    onToggled: row.switched()
                    Rectangle {
                        anchors.fill: parent
                        radius: 2
                        color: "transparent"
                        border.width: 1
                        border.color: switchArea.containsMouse ? look.bright : look.line
                    }
                    Rectangle {
                        readonly property real inset: row.px(3)
                        width: parent.height - 2 * inset
                        height: width
                        radius: 1
                        y: inset
                        x: squareSwitch.checked ? parent.width - width - inset : inset
                        color: squareSwitch.checked ? theme.accent : Qt.alpha(theme.foreground, 0.35)
                        Behavior on x { NumberAnimation { duration: 120 } }
                    }
                    MouseArea {
                        id: switchArea
                        anchors.fill: parent
                        anchors.margins: -row.px(2)
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: squareSwitch.toggled()
                    }
                }
                Txt {
                    visible: !row.mouseLook && row.isSwitch
                    text: row.value === true ? "[x]" : "[ ]"
                    color: row.current ? theme.accent : look.dim
                    font.bold: true
                }
                // A calendar's note ("default", "read only"), dim after
                // its switch.
                Txt {
                    objectName: "note"
                    visible: row.kind === "calendar" && text !== ""
                    text: row.model.note || ""
                    color: look.dim
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                // An OpenPGP key's trust and state (preferences_security.go
                // keyRow's pills).
                Repeater {
                    model: row.kind === "key" ? (row.model.pills || []) : []
                    delegate: Pill {
                        required property var modelData
                        objectName: "keyPill"
                        text: modelData.text || ""
                        filled: true
                        tint: modelData.tone === "good" ? (theme.colors.green || theme.accent)
                            : modelData.tone === "bad" ? look.danger : look.dim
                    }
                }
                // A choice or a number: plain ‹ and › around the value,
                // centred in a slot of a fixed width.
                Item {
                    objectName: "stepBack"
                    visible: row.mouseLook && row.isStepper
                    implicitWidth: row.glyphWidth
                    implicitHeight: row.px(20)
                    Txt {
                        anchors.centerIn: parent
                        text: "‹"
                        color: backArea.containsMouse ? theme.accent : row.current ? theme.foreground : look.dim
                        font.bold: true
                    }
                    MouseArea {
                        id: backArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: row.stepped(-1)
                    }
                }
                Txt {
                    visible: text !== ""
                    objectName: "value"
                    text: row.valueText
                    color: row.current ? theme.accent : theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                    // The text look carries its ‹ › in the text: the slot
                    // takes their room too.
                    elide: row.mouseLook ? Text.ElideRight : Text.ElideMiddle
                    Layout.preferredWidth: row.mouseLook ? row.slotWidth
                                                         : Math.min(row.valueWidth, row.slotWidth + 2 * row.glyphWidth)
                    // The mouse's look: why the entries the arrows skip
                    // cannot be chosen (Assistant Uses; GTK's tooltip of
                    // an insensitive entry, choiceListFactory).
                    TipArea {
                        objectName: "unavailableTip"
                        anchors.fill: parent
                        tip: row.mouseLook && row.on ? (row.model.unavailable || "") : ""
                    }
                }
                Item {
                    objectName: "stepOn"
                    visible: row.mouseLook && row.isStepper
                    implicitWidth: row.glyphWidth
                    implicitHeight: row.px(20)
                    Txt {
                        anchors.centerIn: parent
                        text: "›"
                        color: onArea.containsMouse ? theme.accent : row.current ? theme.foreground : look.dim
                        font.bold: true
                    }
                    MouseArea {
                        id: onArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: row.stepped(1)
                    }
                }
                // The working days: seven toggles in one row (← → choose the
                // day, Space switches it; the last working day stays on).
                Row {
                    objectName: "days"
                    visible: row.kind === "days"
                    spacing: row.px(4)
                    Repeater {
                        model: row.kind === "days" ? row.days : []
                        delegate: Rectangle {
                            id: day
                            required property var modelData
                            required property int index
                            readonly property bool keyed: row.current && index === row.dayIndex
                            readonly property bool usable: row.on && modelData.enabled !== false
                            objectName: "day" + index
                            // Narrower in a narrow column, never under its name.
                            width: Math.max(dayText.implicitWidth + row.px(6),
                                            Math.min(Math.max(row.px(40), dayText.implicitWidth + row.px(14)),
                                                     Math.floor((row.valueWidth - 6 * row.px(4)) / 7)))
                            height: row.px(26)
                            radius: 2
                            color: modelData.on ? look.selection : "transparent"
                            border.width: keyed ? 2 : 1
                            border.color: keyed ? theme.accent : modelData.on ? theme.accent : look.line
                            opacity: usable ? 1 : 0.6
                            Txt {
                                id: dayText
                                anchors.centerIn: parent
                                text: day.modelData.title || ""
                                color: day.modelData.on ? look.bright : look.dim
                                font.bold: day.modelData.on === true
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: day.usable
                                onClicked: row.dayToggled(day.index)
                            }
                        }
                    }
                }
                // A line of information, About You's text, or an
                // account's note as its first characters.
                Txt {
                    visible: text !== ""
                    text: row.kind === "info" || row.textWhole ? String(row.value || "")
                        : row.kind === "text" ? row.subtitle : ""
                    color: row.kind === "info" || row.textWhole ? theme.foreground : look.dim
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // The rest of the column (nothing above fills it).
                Item {
                    visible: !(row.kind === "info" || row.kind === "text" || row.kind === "calendar")
                    Layout.fillWidth: true
                }
            }
        }

        // What stands under the value (under the title in a row without
        // one): the row's own lines, its state.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: row.valueX
            spacing: row.px(2)
            // The row's content under its title (an account's address, a
            // rule's lines, a key's fingerprint, where a proposal came
            // from, an information's note).
            Txt {
                visible: !row.describes && !row.unitValue && row.kind !== "text" && text !== ""
                text: row.subtitle
                color: look.dim
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            // The text look of that tooltip: the same reasons, dim, under
            // the row while the keyboard is on it.
            Txt {
                objectName: "unavailable"
                visible: !row.mouseLook && row.current && text !== ""
                text: row.kind === "choice" ? (row.model.unavailable || "") : ""
                color: look.dim
                font.pixelSize: row.px(11)
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            // Why the daemon turned a rule off (rules.Row Problem; GTK's
            // warning line and icon).
            Txt {
                objectName: "ruleProblem"
                visible: row.kind === "rule" && text !== ""
                text: row.kind === "rule" ? (row.model.note || "") : ""
                color: look.danger
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            // An OpenPGP key's origin (Imported, From a signed message),
            // under its fingerprint.
            Txt {
                objectName: "keyOrigin"
                visible: row.kind === "key" && text !== ""
                text: row.kind === "key" ? (row.model.note || "") : ""
                color: look.dim
                font.pixelSize: row.px(11)
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            // A text row without its text: the field's placeholder, dim.
            Txt {
                objectName: "placeholder"
                visible: row.textWhole && String(row.value || "") === "" && text !== ""
                text: row.model.placeholder || ""
                color: look.dim
                font.italic: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Txt {
                objectName: "counter"
                visible: row.textWhole && text !== ""
                text: row.model.counter || ""
                color: look.dim
                font.pixelSize: row.px(11)
                Layout.alignment: Qt.AlignRight
            }
            Txt {
                visible: text !== ""
                objectName: "status"
                text: row.status
                color: theme.accent
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }

        // A setting's description: under the row while the keyboard is on
        // it (a tooltip on hover otherwise).
        Txt {
            objectName: "description"
            visible: row.describes && row.current && text !== ""
            Layout.topMargin: row.px(3)
            text: row.subtitle
            color: look.dim
            font.pixelSize: row.px(11)
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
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
    // Under the row's switch and arrows, which take their own clicks; on
    // hover it shows a setting's description that is not shown under it.
    MouseArea {
        id: rowArea
        z: -1
        anchors.fill: parent
        hoverEnabled: true
        onClicked: row.clicked()
        // Small, in the description's size, at most the column wide: just
        // under the row at its title (over the next row), or, the last row
        // of a group, beside its title, so that it never hides the next
        // group's heading.
        Loader {
            active: rowArea.containsMouse && row.describes && !row.current && row.subtitle !== ""
            sourceComponent: ToolTip {
                id: rowTip
                readonly property real titleEnd: row.columnX + row.padLeft + Math.min(rowTitle.implicitWidth, row.labelWidth) + row.px(12)
                readonly property real besideRoom: row.columnX + row.columnWidth - titleEnd
                readonly property bool beside: row.lastInGroup && besideRoom >= row.px(200)
                visible: true
                x: beside ? titleEnd : row.columnX + row.padLeft
                y: beside ? Math.round((row.height - height) / 2) : row.height - row.px(2)
                width: Math.min(implicitWidth, beside ? besideRoom : row.columnWidth - row.padLeft)
                delay: 600
                padding: row.px(6)
                contentItem: Txt {
                    text: row.subtitle
                    color: theme.foreground
                    font.pixelSize: row.px(11)
                    wrapMode: Text.Wrap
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
}
