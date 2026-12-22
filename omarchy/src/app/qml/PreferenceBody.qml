// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// What a PreferenceRow draws, the same on every page: a hairline over it,
// its title with a small dim line under it (a setting's description, an
// account's kind and address, a rule's lines, a key's fingerprint) and its
// state, and at the right end its control (a switch, "‹ value ›", the
// working days, a key's pills, a value to read), left of the row's
// buttons. On Accounts and Integrations (`service`) the icon of its kind
// stands before the title, and the buttons' column is kept free where a
// row has none, so that the switches stand under each other.
Item {
    id: body
    required property var row

    readonly property var entry: row.model
    readonly property bool service: entry.service === true
    readonly property bool iconFont: actionStyle.iconFamily !== ""
    readonly property real gap: row.px(16)
    // What the buttons (PreferenceRow's rowButtons) take at the right end.
    readonly property real buttonsWidth: row.buttonsShown ? row.buttonsWidth + gap
                                       : service && row.mouseLook && iconFont ? row.px(30) * 2 + row.px(4) + gap : 0
    readonly property real textX: row.px(16) + (service && iconFont ? row.px(32) : 0)
    readonly property real controlEnd: width - row.px(service ? 8 : 12) - buttonsWidth
    // The most a control may take of the row.
    readonly property real controlMost: Math.max(row.px(24), Math.round((controlEnd - textX) * 0.58))
    // The value between its arrows, the same width in every row.
    readonly property real glyphWidth: row.px(26)
    readonly property real slotWidth: Math.max(row.px(24), Math.min(row.px(180), controlMost - 2 * glyphWidth))
    // The small lines; brighter on the selection's band, where dim is faint.
    readonly property color small: row.current ? Qt.alpha(theme.foreground, 0.8) : look.dim

    implicitHeight: texts.implicitHeight + row.px(20)

    Rule {
        width: parent.width
        height: 1
    }

    Txt {
        id: icon
        objectName: "serviceIcon"
        readonly property string glyphId: body.entry.glyph || ""
        visible: body.service && body.iconFont
        x: body.row.px(16)
        y: texts.y + Math.round((title.height - height) / 2)
        width: body.row.px(20)
        horizontalAlignment: Text.AlignHCenter
        text: visible && glyphId !== "" ? actionStyle.glyph(glyphId) : ""
        font.family: body.iconFont ? actionStyle.iconFamily : "monospace"
        font.pixelSize: body.row.px(14)
        color: body.small
        Accessible.ignored: true
    }

    ColumnLayout {
        id: texts
        anchors.verticalCenter: parent.verticalCenter
        x: body.textX
        width: Math.max(0, body.controlEnd - (control.width > 0 ? control.width + body.gap : 0) - x)
        spacing: body.row.px(2)
        RowLayout {
            Layout.fillWidth: true
            spacing: body.row.px(10)
            // A calendar's colour (prefsSwatch).
            Rectangle {
                objectName: "swatch"
                visible: body.row.kind === "calendar"
                Layout.preferredWidth: body.row.px(12)
                Layout.preferredHeight: body.row.px(12)
                radius: body.row.px(3)
                color: body.entry.color || theme.accent
            }
            Txt {
                id: title
                objectName: "title"
                text: body.row.title
                color: body.entry.destructive ? look.danger
                     : body.row.current ? theme.accent
                     : body.row.kind === "action" && (body.row.rowId === "add-account" || body.row.rowId === "rule-add"
                                                      || body.row.rowId.startsWith("cal:")) ? theme.accent
                     : body.entry.dim ? look.dim : theme.foreground
                // A proposal's note is the assistant's text, no name.
                font.weight: body.row.kind === "proposal" ? Font.Normal : Font.DemiBold
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            // A rule that sends mail (preferences_rules.go: the mail-send
            // icon; a word without the icon font).
            Txt {
                objectName: "ruleOutgoing"
                readonly property string glyphId: "ruleOutgoing"
                visible: body.row.kind === "rule" && body.entry.outgoing === true
                text: body.iconFont ? actionStyle.glyph(glyphId) : "→✉"
                font.family: body.iconFont ? actionStyle.iconFamily : "monospace"
                color: body.small
            }
        }
        Txt {
            objectName: "line"
            visible: text !== ""
            text: body.service ? (body.entry.line || "") : body.row.unitValue ? "" : body.row.subtitle
            color: body.small
            font.pixelSize: body.row.px(11)
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        // About You's text, whole, or its field's placeholder.
        Txt {
            visible: body.row.textWhole && text !== ""
            text: body.row.textWhole ? String(body.row.value || "") : ""
            color: theme.foreground
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Txt {
            objectName: "placeholder"
            visible: body.row.textWhole && String(body.row.value || "") === "" && text !== ""
            text: body.entry.placeholder || ""
            color: body.small
            font.italic: true
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Txt {
            objectName: "counter"
            visible: body.row.textWhole && text !== ""
            text: body.entry.counter || ""
            color: body.small
            font.pixelSize: body.row.px(11)
        }
        // The text look of the value's tooltip: why the entries the arrows
        // skip cannot be chosen, while the keyboard is on the row.
        Txt {
            objectName: "unavailable"
            visible: !body.row.mouseLook && body.row.current && text !== ""
            text: body.row.kind === "choice" ? (body.entry.unavailable || "") : ""
            color: body.small
            font.pixelSize: body.row.px(11)
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        // Why the daemon turned a rule off (rules.Row Problem).
        Txt {
            objectName: "ruleProblem"
            visible: body.row.kind === "rule" && text !== ""
            text: body.row.kind === "rule" ? (body.entry.note || "") : ""
            color: look.danger
            font.pixelSize: body.row.px(11)
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        // An OpenPGP key's origin (Imported, From a signed message).
        Txt {
            objectName: "keyOrigin"
            visible: body.row.kind === "key" && text !== ""
            text: body.row.kind === "key" ? (body.entry.note || "") : ""
            color: body.small
            font.pixelSize: body.row.px(11)
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        // The accent only for a state that waits for the user.
        Txt {
            objectName: "rowStatus"
            readonly property bool attention: body.entry.attention === true
            visible: body.row.status !== ""
            text: (attention ? "⚠ " : "") + body.row.status
            color: attention ? theme.accent : body.small
            font.pixelSize: body.row.px(11)
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }

    // The control, its right end at the same x in every row of a page.
    Row {
        id: control
        anchors.verticalCenter: parent.verticalCenter
        x: body.controlEnd - width
        spacing: body.row.px(10)

        // A calendar's note ("default", "read only") before its switch.
        Txt {
            objectName: "note"
            anchors.verticalCenter: parent.verticalCenter
            visible: body.row.kind === "calendar" && text !== ""
            width: Math.min(implicitWidth, body.controlMost - body.row.px(52))
            text: body.entry.note || ""
            color: body.small
            font.pixelSize: body.row.px(11)
            elide: Text.ElideRight
        }
        SquareSwitch {
            objectName: "switch"
            anchors.verticalCenter: parent.verticalCenter
            visible: body.row.mouseLook && body.row.isSwitch
            checked: body.row.value === true
            onToggled: body.row.switched()
        }
        Txt {
            anchors.verticalCenter: parent.verticalCenter
            visible: !body.row.mouseLook && body.row.isSwitch
            text: body.row.value === true ? "[x]" : "[ ]"
            color: body.row.current ? theme.accent : look.dim
            font.bold: true
        }
        // An OpenPGP key's trust and state (preferences_security.go
        // keyRow's pills).
        Repeater {
            model: body.row.kind === "key" ? (body.entry.pills || []) : []
            delegate: Pill {
                required property var modelData
                objectName: "keyPill"
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                text: modelData.text || ""
                filled: true
                tint: modelData.tone === "good" ? (theme.colors.green || theme.accent)
                    : modelData.tone === "bad" ? look.danger : look.dim
            }
        }
        // A choice or a number: ‹ and › around the value, centred in a
        // slot of a fixed width; in the text look all of it one text.
        Row {
            anchors.verticalCenter: parent.verticalCenter
            visible: body.row.isStepper
            StepArrow {
                objectName: "stepBack"
                visible: body.row.mouseLook && body.row.isStepper
                width: body.glyphWidth
                text: "‹"
                current: body.row.current
                onClicked: body.row.stepped(-1)
            }
            Txt {
                objectName: "value"
                anchors.verticalCenter: parent.verticalCenter
                readonly property string shown: body.row.kind === "choice" ? translator.plain(String(body.row.options[body.row.value] || ""))
                                              : body.row.kind !== "number" ? ""
                                              : body.row.unitValue ? body.row.subtitle : String(body.row.value)
                text: body.row.mouseLook ? shown : "‹  " + shown + "  ›"
                color: body.row.current ? theme.accent : theme.foreground
                horizontalAlignment: Text.AlignHCenter
                elide: body.row.mouseLook ? Text.ElideRight : Text.ElideMiddle
                width: body.slotWidth + (body.row.mouseLook ? 0 : 2 * body.glyphWidth)
                // Why the entries the arrows skip cannot be chosen
                // (Assistant Uses; GTK's choiceListFactory).
                TipArea {
                    objectName: "unavailableTip"
                    anchors.fill: parent
                    tip: body.row.mouseLook && body.row.on ? (body.entry.unavailable || "") : ""
                }
            }
            StepArrow {
                objectName: "stepOn"
                visible: body.row.mouseLook && body.row.isStepper
                width: body.glyphWidth
                text: "›"
                current: body.row.current
                onClicked: body.row.stepped(1)
            }
        }
        // The working days: seven toggles in one row (← → choose the day,
        // Space switches it; the last working day stays on).
        Row {
            objectName: "days"
            anchors.verticalCenter: parent.verticalCenter
            visible: body.row.kind === "days"
            spacing: body.row.px(4)
            Repeater {
                model: body.row.kind === "days" ? body.row.days : []
                delegate: Rectangle {
                    id: day
                    required property var modelData
                    required property int index
                    readonly property bool keyed: body.row.current && index === body.row.dayIndex
                    readonly property bool usable: body.row.on && modelData.enabled !== false
                    objectName: "day" + index
                    // Narrower in a narrow window, never under its name.
                    width: Math.max(dayText.implicitWidth + body.row.px(6),
                                    Math.min(Math.max(body.row.px(40), dayText.implicitWidth + body.row.px(14)),
                                             Math.floor((body.controlMost - 6 * body.row.px(4)) / 7)))
                    height: body.row.px(26)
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
                        onClicked: body.row.dayToggled(day.index)
                    }
                }
            }
        }
        // A value to read (the disk space used, a server).
        Txt {
            objectName: "info"
            anchors.verticalCenter: parent.verticalCenter
            visible: body.row.kind === "info" && text !== ""
            width: Math.min(implicitWidth, body.controlMost)
            text: body.row.kind === "info" ? String(body.row.value || "") : ""
            color: theme.foreground
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
        }
    }
}
