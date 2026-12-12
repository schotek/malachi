// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Custom… popover under Repeat (event_editor_popovers.go): "Every"
// the interval and its unit, the weekdays of a weekly rule, and Done.
// It is open while editor.customRepeat is; every change goes back at
// once (editorSetCustomRepeat), Done sets the rule
// (editorApplyCustomRepeat), and closing it otherwise changes nothing
// (editorCloseCustomRepeat).
Popup {
    id: root
    // editor.customRepeat (null: closed)
    property var custom: null

    function px(n) { return Math.round(n * look.scale) }

    readonly property var days: custom && custom.days ? custom.days : []
    function daysOn() {
        const out = []
        for (let i = 0; i < days.length; ++i)
            if (days[i].on)
                out.push(days[i].code)
        return out
    }
    function send(frequency, interval, on) {
        calendar.action("editorSetCustomRepeat", { frequency: frequency, interval: interval, days: on })
    }
    function toggleDay(code) {
        const on = daysOn()
        const at = on.indexOf(code)
        if (at >= 0)
            on.splice(at, 1)
        else
            on.push(code)
        send(custom.frequency, custom.interval, on)
    }

    // Done went through, or the editor closed it: no "closed without Done".
    property bool settled: false
    onCustomChanged: {
        if (custom && !opened) {
            settled = false
            open()
        } else if (!custom && (opened || visible)) {
            settled = true
            close()
        }
    }
    onClosed: {
        if (!settled && root.custom)
            calendar.action("editorCloseCustomRepeat")
        settled = false
    }

    padding: px(14)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
    }

    contentItem: ColumnLayout {
        spacing: root.px(10)
        RowLayout {
            spacing: root.px(8)
            Txt {
                text: root.custom ? root.custom.every : ""
                color: theme.foreground
            }
            EventNumberField {
                objectName: "eventRepeatInterval"
                value: root.custom ? root.custom.interval : 1
                from: 1
                to: root.custom ? Math.max(1, root.custom.maxInterval) : 99
                wrap: false
                pad: false
                onChosen: function (v) { root.send(root.custom.frequency, v, root.daysOn()) }
            }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredWidth: root.px(360)
            spacing: root.px(actionStyle.icons ? 6 : 14)
            Repeater {
                model: root.custom && root.custom.frequencies ? root.custom.frequencies : []
                delegate: CalendarChoice {
                    required property var modelData
                    objectName: "eventRepeatUnit_" + modelData.id
                    text: modelData.title
                    chosen: root.custom !== null && root.custom.frequency === modelData.id
                    onActivated: root.send(modelData.id, root.custom.interval, root.daysOn())
                }
            }
        }
        Flow {
            visible: root.custom !== null && !!root.custom.showDays
            Layout.fillWidth: true
            Layout.preferredWidth: root.px(360)
            spacing: root.px(actionStyle.icons ? 4 : 12)
            Repeater {
                model: root.days
                delegate: CalendarChoice {
                    required property var modelData
                    objectName: "eventRepeatDay_" + modelData.code
                    text: modelData.title
                    chosen: !!modelData.on
                    onActivated: root.toggleDay(modelData.code)
                }
            }
        }
        KeyHint {
            objectName: "eventRepeatDone"
            Layout.alignment: Qt.AlignRight
            button: true
            primary: true
            action: "choose"
            keys: ""
            label: root.custom ? root.custom.done : ""
            onActivated: {
                root.settled = true
                calendar.action("editorApplyCustomRepeat")
            }
        }
    }
}
