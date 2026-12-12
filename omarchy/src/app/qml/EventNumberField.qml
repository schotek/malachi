// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// A number of the event editor (the GTK client's SpinButton): the hour,
// the minute, the interval of a custom repeat. Typed, or stepped with Up
// and Down (Page Up and Page Down by `page`) and the wheel; the hour and
// the minute wrap round. What it is set to is told through `chosen`,
// never written over `value`: the editor's state holds it.
Rectangle {
    id: root
    property int value: 0
    property int from: 0
    property int to: 59
    property int step: 1
    property int page: 0
    property bool wrap: true
    // Two digits ("05").
    property bool pad: true
    property bool error: false
    property bool editable: true
    signal chosen(int value)

    function px(n) { return Math.round(n * look.scale) }
    function shown(v) { return pad && v < 10 ? "0" + v : String(v) }
    function stepBy(delta) {
        let v = root.value + delta
        const span = root.to - root.from + 1
        if (root.wrap)
            v = root.from + (((v - root.from) % span) + span) % span
        else
            v = Math.max(root.from, Math.min(root.to, v))
        if (v !== root.value)
            root.chosen(v)
    }
    function take() { input.forceActiveFocus() }

    implicitWidth: px(pad ? 40 : 52)
    implicitHeight: px(30)
    radius: theme.radius
    color: "transparent"
    border.width: input.activeFocus || root.error ? 2 : 1
    border.color: input.activeFocus || root.error ? theme.accent : look.line
    opacity: editable ? 1 : 0.55

    onValueChanged: input.text = root.shown(root.value)
    Component.onCompleted: input.text = root.shown(root.value)

    TextInput {
        id: input
        objectName: root.objectName === "" ? "" : root.objectName + "Input"
        anchors.fill: parent
        anchors.leftMargin: root.px(6)
        anchors.rightMargin: root.px(6)
        horizontalAlignment: TextInput.AlignHCenter
        verticalAlignment: TextInput.AlignVCenter
        font.family: "monospace"
        font.pixelSize: root.px(13)
        color: look.bright
        selectionColor: look.selection
        selectedTextColor: look.bright
        selectByMouse: true
        activeFocusOnTab: root.editable
        readOnly: !root.editable
        inputMethodHints: Qt.ImhDigitsOnly
        validator: IntValidator { bottom: 0; top: root.to }
        maximumLength: String(root.to).length
        // A number typed is taken when the field is left or Enter is
        // pressed; else the value it holds comes back.
        function commit() {
            const v = parseInt(text, 10)
            if (!isNaN(v) && v >= root.from && v <= root.to && v !== root.value)
                root.chosen(v)
            else
                text = root.shown(root.value)
        }
        onEditingFinished: commit()
        onActiveFocusChanged: if (activeFocus) selectAll()
        Keys.onPressed: function (event) {
            if (event.key === Qt.Key_Up) {
                root.stepBy(root.step)
                event.accepted = true
            } else if (event.key === Qt.Key_Down) {
                root.stepBy(-root.step)
                event.accepted = true
            } else if (event.key === Qt.Key_PageUp && root.page > 0) {
                root.stepBy(root.page)
                event.accepted = true
            } else if (event.key === Qt.Key_PageDown && root.page > 0) {
                root.stepBy(-root.page)
                event.accepted = true
            }
        }
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        enabled: root.editable
        onWheel: function (wheel) {
            if (wheel.angleDelta.y !== 0)
                root.stepBy(wheel.angleDelta.y > 0 ? root.step : -root.step)
            wheel.accepted = true
        }
    }
}
