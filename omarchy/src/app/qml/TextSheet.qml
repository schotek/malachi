// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The text field of Preferences → AI (preferences_profile.go), over the
// window as its questions are: a text row of About You (the user's text,
// an account's note: profileField) or a proposal's Edit… (editProposal).
//
// A text row's field saves as it is typed: every change goes to the
// model (typeText), which saves it after a second of quiet, and closing
// the field (Esc, Close) is leaving it (leaveText: saved now). Its counter
// is the row's, the bridge's. A proposal's field is GTK's entry of one
// line: Enter saves the edit (editProposal), Esc cancels. Typing past the
// row's limit is cut to it, as GTK's field refuses it.
//
// What the field holds is the user's: a change of the row while it is
// open never overwrites it.
Item {
    id: sheet
    objectName: "textSheet"
    required property var prefs
    // The row it edits ("" none) and how: "field" (a text row) or
    // "proposal".
    property string rowId: ""
    property string mode: "field"
    readonly property bool open: rowId !== ""
    // The row's texts, taken as it opens.
    property string heading: ""
    property string placeholder: ""
    property string confirmLabel: ""
    property string cancelLabel: ""
    property int limit: 0
    // Bumped whenever the rows change: the counter follows the row.
    property int revision: 0
    readonly property string counter: {
        sheet.revision
        if (!sheet.open || sheet.mode !== "field" || !sheet.prefs)
            return ""
        return sheet.prefs.rowData(sheet.rowId).counter || ""
    }
    // The text is being set from here, not typed.
    property bool setting: false
    // The sheet closed: the window takes the keyboard back.
    signal closed()

    function px(n) { return Math.round(n * look.scale) }

    // Opens on row id of the model, as a text row's field or a proposal's
    // Edit….
    function show(id) {
        const row = sheet.prefs ? sheet.prefs.rowData(id) : ({})
        if (row.kind !== "text" && row.kind !== "proposal")
            return
        const labels = row.labels || ({})
        sheet.mode = row.kind === "text" ? "field" : "proposal"
        sheet.heading = row.kind === "text" ? String(row.title || "") : String(labels.heading || "")
        sheet.placeholder = String(row.placeholder || "")
        sheet.confirmLabel = String(labels.save || "")
        sheet.cancelLabel = String(labels.cancel || "")
        sheet.limit = row.limit || 0
        sheet.setting = true
        field.text = String(row.value || "")
        sheet.setting = false
        sheet.rowId = id
        field.cursorPosition = field.length
        field.forceActiveFocus()
    }
    // Esc: a text row's field is left (saved now), a proposal's edit
    // dropped.
    function cancel() {
        if (!sheet.open)
            return
        if (sheet.mode === "field")
            sheet.prefs.leaveText(sheet.rowId)
        sheet.finish()
    }
    // Enter on a proposal's edit: saved.
    function confirm() {
        if (!sheet.open || sheet.mode !== "proposal")
            return
        sheet.prefs.editProposal(sheet.rowId, field.text)
        sheet.finish()
    }
    // The window goes: what is typed is saved by the page's prefsLeave.
    function drop() {
        if (sheet.open)
            sheet.finish()
    }
    function finish() {
        sheet.rowId = ""
        sheet.setting = true
        field.text = ""
        sheet.setting = false
        sheet.closed()
    }

    // The field's characters past the limit go (as GTK's field refuses
    // them), counted as characters, not as UTF-16 units.
    function capped(text) {
        if (sheet.limit <= 0)
            return text
        const chars = Array.from(text)
        return chars.length > sheet.limit ? chars.slice(0, sheet.limit).join("") : text
    }

    visible: open

    Connections {
        target: sheet.prefs
        function onDataChanged() { sheet.revision++ }
        // The row went (its account removed, the proposal resolved
        // elsewhere): the sheet with it.
        function onRowsChanged() {
            sheet.revision++
            if (sheet.open && sheet.prefs.indexOf(sheet.rowId) < 0)
                sheet.finish()
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onClicked: sheet.cancel()
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - sheet.px(48), sheet.px(560))
        height: column.implicitHeight + sheet.px(44)
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        MouseArea { anchors.fill: parent }
        ColumnLayout {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: sheet.px(22)
            spacing: sheet.px(12)
            Txt {
                objectName: "textSheetHeading"
                text: sheet.heading
                color: look.bright
                font.bold: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Rectangle {
                Layout.fillWidth: true
                // A text row's field has room for a few lines; a
                // proposal's is GTK's entry of one line, wrapped.
                Layout.preferredHeight: sheet.mode === "field" ? sheet.px(160) : sheet.px(64)
                radius: theme.radius
                color: "transparent"
                border.width: field.activeFocus ? 2 : 1
                border.color: field.activeFocus ? theme.accent : look.line
                Flickable {
                    id: flick
                    anchors.fill: parent
                    anchors.margins: sheet.px(8)
                    contentWidth: width
                    contentHeight: field.contentHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    TextEdit {
                        id: field
                        objectName: "textSheetField"
                        width: flick.width
                        height: Math.max(contentHeight, flick.height)
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        font.family: "monospace"
                        font.pixelSize: sheet.px(13)
                        color: look.bright
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        selectByMouse: true
                        onTextChanged: {
                            if (sheet.setting || !sheet.open)
                                return
                            const cut = sheet.capped(text)
                            if (cut !== text) {
                                sheet.setting = true
                                text = cut
                                cursorPosition = length
                                sheet.setting = false
                            }
                            if (sheet.mode === "field")
                                sheet.prefs.typeText(sheet.rowId, text)
                        }
                        onCursorRectangleChanged: {
                            if (cursorRectangle.y < flick.contentY)
                                flick.contentY = cursorRectangle.y
                            else if (cursorRectangle.y + cursorRectangle.height > flick.contentY + flick.height)
                                flick.contentY = cursorRectangle.y + cursorRectangle.height - flick.height
                        }
                        // A proposal's field is one line: Enter saves.
                        // A text row's Enter is a new line.
                        Keys.onPressed: function (event) {
                            if (sheet.mode === "proposal" && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                                sheet.confirm()
                                event.accepted = true
                            }
                        }
                        // The placeholder while it is empty.
                        Txt {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            visible: field.length === 0 && sheet.placeholder !== ""
                            text: sheet.placeholder
                            color: look.dim
                            wrapMode: Text.Wrap
                            font: field.font
                        }
                    }
                }
            }
            Txt {
                objectName: "textSheetCounter"
                visible: text !== ""
                text: sheet.counter
                color: look.dim
                font.pixelSize: sheet.px(11)
                Layout.alignment: Qt.AlignRight
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: sheet.px(6)
                spacing: sheet.px(24)
                layoutDirection: Qt.RightToLeft
                KeyHint {
                    button: true
                    primary: true
                    action: "prefsActivate"
                    objectName: "textSheetSave"
                    visible: sheet.mode === "proposal"
                    keys: "Enter"
                    label: translator.plain(sheet.confirmLabel)
                    onActivated: sheet.confirm()
                }
                KeyHint {
                    button: true
                    action: "cancel"
                    objectName: "textSheetCancel"
                    visible: sheet.mode === "proposal"
                    keys: "Esc"
                    label: translator.plain(sheet.cancelLabel)
                    onActivated: sheet.cancel()
                }
                KeyHint {
                    button: true
                    primary: true
                    action: "prefsClose"
                    objectName: "textSheetClose"
                    visible: sheet.mode === "field"
                    keys: "Esc"
                    label: qsTr("Close")
                    onActivated: sheet.cancel()
                }
            }
        }
    }
}
