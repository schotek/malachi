// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A row of a form: its title, and a field of one line under it. Tab walks
// the fields; the window's keys act from any of them. What the user typed
// is told through `edited`, never written back over the binding of `text`
// (the core's object holds the value).
ColumnLayout {
    id: root
    property string title: ""
    property string text: ""
    property bool password: false
    property bool error: false
    property bool numeric: false
    property bool editable: true
    // Read only for a while (a call runs) without leaving the order of
    // Tab, which the field may hold the keyboard in.
    property bool locked: false
    // Shown dim in the empty field: an example, never a value.
    property string placeholder: ""
    readonly property alias field: input
    signal edited(string text)

    spacing: Math.round(4 * look.scale)
    opacity: editable && !locked ? 1 : 0.55

    function take() { input.forceActiveFocus() }

    Txt {
        visible: text !== ""
        text: root.title
        color: root.error ? theme.accent : look.dim
        font.pixelSize: Math.round(11 * look.scale)
        Layout.fillWidth: true
        elide: Text.ElideRight
    }
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.round(30 * look.scale)
        radius: theme.radius
        color: "transparent"
        border.width: input.activeFocus || root.error ? 2 : 1
        border.color: input.activeFocus || root.error ? theme.accent : look.line
        TextInput {
            id: input
            objectName: root.objectName + "Input"
            anchors.fill: parent
            anchors.leftMargin: Math.round(10 * look.scale)
            anchors.rightMargin: Math.round(10 * look.scale)
            verticalAlignment: TextInput.AlignVCenter
            // A TextInput is no Control: it takes the window's font only
            // when told.
            font.family: "monospace"
            font.pixelSize: Math.round(13 * look.scale)
            color: look.bright
            selectionColor: look.selection
            selectedTextColor: look.bright
            clip: true
            selectByMouse: true
            activeFocusOnTab: root.editable
            readOnly: !root.editable || root.locked
            echoMode: root.password ? TextInput.Password : TextInput.Normal
            inputMethodHints: root.numeric ? Qt.ImhDigitsOnly
                              : root.password ? Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                              : Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            validator: root.numeric ? digits : null
            text: root.text
            onTextEdited: root.edited(text)
            IntValidator {
                id: digits
                bottom: 0
                top: 65535
            }
            Txt {
                visible: input.text === "" && root.placeholder !== ""
                anchors.fill: parent
                verticalAlignment: Text.AlignVCenter
                text: root.placeholder
                color: look.dim
                font: input.font
                elide: Text.ElideRight
            }
        }
    }
}
