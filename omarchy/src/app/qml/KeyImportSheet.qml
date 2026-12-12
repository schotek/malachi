// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

// Preferences → Security → Import Key… (preferences_security.go
// importKey): an armored key pasted into the field, or Choose File…, over
// the window as its text sheet is. Every text is signed mail's
// (`signatures.keys.import`, signature.ImportDialogTexts); Import is
// enabled once the field holds an armored key (signature.PastedParams).
// Import sends the text (importPasted), a chosen file is imported at once
// (importFile, as GTK's file chooser does), and the sheet closes either
// way: the result is Preferences' toast. Esc cancels; Ctrl+Enter in the
// field imports, where Enter is a new line.
Item {
    id: sheet
    objectName: "keyImportSheet"
    property bool open: false
    readonly property var texts: (signatures.keys || ({}))["import"] || ({})
    readonly property bool ready: sheet.open && signatures.canImport(field.text)
    // The key names of the hints (keytable's fieldKeys hold the field's).
    readonly property var keyNames: ({ importKey: "Ctrl+Enter" })
    signal closed()

    function px(n) { return Math.round(n * look.scale) }

    function show() {
        field.text = ""
        sheet.open = true
        field.forceActiveFocus()
    }
    function cancel() {
        if (!sheet.open)
            return
        sheet.finish()
    }
    function confirm() {
        if (!sheet.ready)
            return
        const text = field.text
        sheet.finish()
        signatures.action("importPasted", { text: text })
    }
    function finish() {
        sheet.open = false
        field.text = ""
        sheet.closed()
    }

    visible: open

    FileDialog {
        id: chooser
        objectName: "keyImportChooser"
        title: translator.plain(sheet.texts.title || "")
        nameFilters: [sheet.texts.fileFilter || "", "*"]
        onAccepted: {
            const path = signatures.localPath(selectedFile)
            sheet.finish()
            signatures.action("importFile", { path: path })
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
                objectName: "keyImportHeading"
                text: translator.plain(sheet.texts.title || "")
                color: look.bright
                font.bold: true
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Txt {
                objectName: "keyImportBody"
                visible: text !== ""
                text: sheet.texts.body || ""
                color: theme.foreground
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: sheet.px(180)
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
                        objectName: "keyImportField"
                        width: flick.width
                        height: Math.max(contentHeight, flick.height)
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.WrapAnywhere
                        font.family: "monospace"
                        font.pixelSize: sheet.px(12)
                        color: look.bright
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        selectByMouse: true
                        onCursorRectangleChanged: {
                            if (cursorRectangle.y < flick.contentY)
                                flick.contentY = cursorRectangle.y
                            else if (cursorRectangle.y + cursorRectangle.height > flick.contentY + flick.height)
                                flick.contentY = cursorRectangle.y + cursorRectangle.height - flick.height
                        }
                        // Ctrl+Enter imports; Enter alone is a new line of
                        // the armor.
                        Keys.onPressed: function (event) {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                    && (event.modifiers & Qt.ControlModifier)) {
                                sheet.confirm()
                                event.accepted = true
                            }
                        }
                        // The placeholder while it is empty.
                        Txt {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            visible: field.length === 0 && text !== ""
                            text: sheet.texts.placeholder || ""
                            color: look.dim
                            wrapMode: Text.Wrap
                            font: field.font
                        }
                    }
                }
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: sheet.px(6)
                spacing: sheet.px(actionStyle.icons ? 10 : 24)
                layoutDirection: Qt.RightToLeft
                KeyHint {
                    objectName: "keyImportConfirm"
                    button: true
                    primary: true
                    action: "sigImport"
                    enabled_: sheet.ready
                    keys: sheet.keyNames.importKey
                    label: translator.plain(sheet.texts["import"] || "")
                    onActivated: sheet.confirm()
                }
                KeyHint {
                    objectName: "keyImportCancel"
                    button: true
                    action: "cancel"
                    keys: "Esc"
                    label: translator.plain(sheet.texts.cancel || "")
                    onActivated: sheet.cancel()
                }
                KeyHint {
                    objectName: "keyImportFile"
                    button: true
                    action: "sigChooseFile"
                    label: translator.plain(sheet.texts.chooseFile || "")
                    onActivated: chooser.open()
                }
            }
        }
    }
}
