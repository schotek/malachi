// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The sheets of Preferences → Sync over the window (ui/internal/syncctl):
// Create a Sync Group and Join (a password, twice to create; this
// computer's name; what this computer shares, the board and the
// settings, both on at first; Remember for 30 days; joining also asks what
// this computer's own decisions become), Unlock, Change Password (the current
// one and the new one twice), Remove a computer (Change the password
// reveals the current one and the new one twice), Leave (Delete this
// computer's files) and the conflicts (each with both versions to choose
// from, All as on “computer”, Resolve; a setting's conflict names the
// setting and both of its values). Which one is open, its texts and
// whether it may be sent are the sync group's `state` (syncbridge.h:
// sheet, form); every field and check goes to it as it changes, and Esc
// or Cancel closes it there.
//
// A password is typed into a field drawn as dots and goes from it to the
// bridge only, which passes it to the daemon's call: nothing here keeps
// it, and the fields are emptied as the sheet goes. Names of the other
// computers and the subjects of the conflicts are plain text.
//
// Enter sends what asks nothing away (create, join, unlock, the new
// password, Resolve); Remove and Leave are destructive, so Enter cancels
// them as every such question does and Ctrl+Enter is their action.
Item {
    id: sheet
    objectName: "syncSheet"
    readonly property var state: syncGroup.state || ({})
    readonly property string kind: state.sheet || ""
    readonly property bool open: kind !== ""
    readonly property var form: state.form || ({})
    readonly property var texts: state.texts || ({})
    readonly property bool destructive: kind === "remove" || kind === "leave"
    readonly property bool busy: state.busy === true
    readonly property bool ready: kind === "conflicts" ? state.canResolve === true
                                                        : form.canSubmit === true && !busy
    signal closed()

    function px(n) { return Math.round(n * look.scale) }

    // A new sheet: empty fields, the computer's name as proposed, the
    // keyboard on the first field.
    onKindChanged: {
        sheet.clear()
        // Not `open`: its binding may follow the kind only after this.
        if (sheet.kind === "") {
            sheet.closed()
            return
        }
        nameField.field.text = sheet.form.deviceName || ""
        Qt.callLater(sheet.takeFirst)
    }
    function takeFirst() {
        if (!sheet.open)
            return
        if (currentField.visible)
            currentField.take()
        else if (passwordField.visible)
            passwordField.take()
        else if (deleteFilesRow.visible)
            deleteFilesRow.take()
        else if (newKeyRow.visible)
            newKeyRow.take()
        else
            card.forceActiveFocus()
    }
    function clear() {
        passwordField.field.text = ""
        againField.field.text = ""
        currentField.field.text = ""
    }
    function cancel() {
        if (!sheet.open)
            return
        sheet.clear()
        syncGroup.action("cancel")
    }
    function submit() {
        if (!sheet.ready)
            return
        syncGroup.action("submit")
    }
    // Enter: what the sheet does, or Cancel in a destructive one.
    function enter(control) {
        if (sheet.destructive && !control)
            sheet.cancel()
        else
            sheet.submit()
    }

    visible: open
    // A sheet already open as the window comes (the main window's bar
    // opened Preferences for it).
    Component.onCompleted: {
        if (sheet.open) {
            nameField.field.text = sheet.form.deviceName || ""
            Qt.callLater(sheet.takeFirst)
        }
    }

    // The sheet's own keys: Enter and Ctrl+Enter from any of its fields
    // and rows (the window's are off while it is open).
    Keys.onPressed: function (event) {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            sheet.enter((event.modifiers & Qt.ControlModifier) !== 0)
            event.accepted = true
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
        id: card
        objectName: "syncSheetCard"
        anchors.centerIn: parent
        width: Math.min(parent.width - sheet.px(48), sheet.px(sheet.kind === "conflicts" ? 640 : 520))
        height: Math.min(parent.height - sheet.px(48), column.implicitHeight + sheet.px(44))
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        activeFocusOnTab: false
        MouseArea { anchors.fill: parent }
        Flickable {
            id: flick
            anchors.fill: parent
            anchors.margins: sheet.px(22)
            contentWidth: width
            contentHeight: column.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            ColumnLayout {
                id: column
                width: flick.width
                spacing: sheet.px(12)
                Txt {
                    objectName: "syncSheetHeading"
                    text: translator.plain(sheet.form.title || "")
                    color: look.bright
                    font.bold: true
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "syncSheetBody"
                    visible: text !== ""
                    text: sheet.kind === "conflicts" ? (sheet.texts.conflictsIntro || "") : (sheet.form.body || "")
                    color: theme.foreground
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // Remove: Change the password, which reveals the fields.
                CheckRow {
                    id: newKeyRow
                    objectName: "syncNewKey"
                    visible: sheet.kind === "remove"
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.removeNewKey || "")
                    subtitle: sheet.texts.removeNewKeyHint || ""
                    checked: sheet.form.newKey === true
                    editable: !sheet.busy
                    onToggled: syncGroup.action("newKey", { on: !checked })
                }
                // Leave: Delete this computer's files.
                CheckRow {
                    id: deleteFilesRow
                    objectName: "syncDeleteFiles"
                    visible: sheet.kind === "leave"
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.leaveDeleteFiles || "")
                    checked: sheet.form.deleteFiles === true
                    editable: !sheet.busy
                    onToggled: syncGroup.action("deleteFiles", { on: !checked })
                }

                FormField {
                    id: currentField
                    objectName: "syncCurrent"
                    visible: sheet.kind === "changePassword" || (sheet.kind === "remove" && sheet.form.newKey === true)
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.currentPassword || "")
                    password: true
                    locked: sheet.busy
                    onEdited: function (text) { syncGroup.action("current", { text: text }) }
                }
                FormField {
                    id: passwordField
                    objectName: "syncPassword"
                    visible: sheet.kind === "create" || sheet.kind === "join" || sheet.kind === "unlock"
                             || sheet.kind === "changePassword" || (sheet.kind === "remove" && sheet.form.newKey === true)
                    Layout.fillWidth: true
                    title: translator.plain(sheet.kind === "changePassword" || sheet.kind === "remove"
                                            ? sheet.texts.newPassword || "" : sheet.texts.passwordLabel || "")
                    password: true
                    locked: sheet.busy
                    onEdited: function (text) { syncGroup.action("password", { text: text }) }
                }
                // How hard the new password is to guess: four segments,
                // weak in the danger colour, and a line saying why.
                ColumnLayout {
                    objectName: "syncStrength"
                    visible: (sheet.form.strength || 0) > 0 && passwordField.visible
                    Layout.fillWidth: true
                    spacing: sheet.px(4)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: sheet.px(4)
                        Repeater {
                            model: 4
                            Rectangle {
                                required property int index
                                Layout.fillWidth: true
                                implicitHeight: sheet.px(4)
                                radius: height / 2
                                color: index < (sheet.form.strength || 0)
                                       ? ((sheet.form.strength || 0) === 1 ? look.danger : look.bright)
                                       : look.line
                            }
                        }
                    }
                    Txt {
                        objectName: "syncStrengthText"
                        text: sheet.form.strengthText || ""
                        color: (sheet.form.strength || 0) === 1 ? look.danger : look.dim
                        font.pixelSize: sheet.px(11)
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
                FormField {
                    id: againField
                    objectName: "syncAgain"
                    visible: sheet.kind === "create" || sheet.kind === "changePassword"
                             || (sheet.kind === "remove" && sheet.form.newKey === true)
                    Layout.fillWidth: true
                    title: translator.plain(sheet.kind === "create" ? sheet.texts.passwordAgain || ""
                                                                    : sheet.texts.newPasswordAgain || "")
                    password: true
                    error: (sheet.form.passwordProblem || "") !== "" && field.text !== ""
                    locked: sheet.busy
                    onEdited: function (text) { syncGroup.action("again", { text: text }) }
                }
                // Why the new password cannot be used yet (too short, the
                // two differ).
                Txt {
                    objectName: "syncPasswordProblem"
                    visible: text !== "" && (passwordField.field.text !== "" || againField.field.text !== "")
                    text: sheet.form.passwordProblem || ""
                    color: look.dim
                    font.pixelSize: sheet.px(11)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                FormField {
                    id: nameField
                    objectName: "syncDeviceName"
                    visible: sheet.kind === "create" || sheet.kind === "join"
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.deviceNameLabel || "")
                    locked: sheet.busy
                    onEdited: function (text) { syncGroup.action("deviceName", { text: text }) }
                }

                // Create and Join: what this computer shares.
                Txt {
                    visible: sheet.form.showShare === true
                    text: translator.plain(sheet.texts.shareLabel || "")
                    color: look.dim
                    font.pixelSize: sheet.px(11)
                    Layout.fillWidth: true
                }
                CheckRow {
                    objectName: "syncShareBoard"
                    visible: sheet.form.showShare === true
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.shareBoard || "")
                    subtitle: sheet.texts.whatIsSharedBoard || ""
                    checked: sheet.form.shareBoard === true
                    editable: !sheet.busy
                    onToggled: syncGroup.action("shareBoard", { on: !checked })
                }
                CheckRow {
                    objectName: "syncShareSettings"
                    visible: sheet.form.showShare === true
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.shareSettings || "")
                    subtitle: sheet.texts.whatIsSharedSettings || ""
                    checked: sheet.form.shareSettings === true
                    editable: !sheet.busy
                    onToggled: syncGroup.action("shareSettings", { on: !checked })
                }
                CheckRow {
                    objectName: "syncShareTasks"
                    visible: sheet.form.showShare === true
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.shareTasks || "")
                    subtitle: sheet.texts.whatIsSharedTasks || ""
                    checked: sheet.form.shareTasks === true
                    editable: !sheet.busy
                    onToggled: syncGroup.action("shareTasks", { on: !checked })
                }

                // Join: what this computer's own decisions become.
                Txt {
                    visible: sheet.kind === "join"
                    text: translator.plain(sheet.texts.initialLabel || "")
                    color: look.dim
                    font.pixelSize: sheet.px(11)
                    Layout.fillWidth: true
                }
                Repeater {
                    model: sheet.kind === "join" ? ["group", "merge", "local"] : []
                    delegate: CheckRow {
                        required property string modelData
                        objectName: "syncInitial-" + modelData
                        Layout.fillWidth: true
                        readonly property string key: modelData.charAt(0).toUpperCase() + modelData.slice(1)
                        title: translator.plain(sheet.texts["initial" + key] || "")
                        subtitle: sheet.texts["initial" + key + "Hint"] || ""
                        checked: sheet.form.initial === modelData
                        editable: !sheet.busy
                        onToggled: syncGroup.action("initial", { value: modelData })
                    }
                }

                CheckRow {
                    objectName: "syncRemember"
                    visible: sheet.kind === "create" || sheet.kind === "join" || sheet.kind === "unlock"
                    Layout.fillWidth: true
                    title: translator.plain(sheet.texts.rememberLabel || "")
                    subtitle: sheet.texts.rememberHint || ""
                    checked: sheet.form.remember === true
                    editable: !sheet.busy
                    onToggled: syncGroup.action("remember", { on: !checked })
                }

                // The conflicts: each with both versions to choose from.
                Repeater {
                    model: sheet.kind === "conflicts" ? (sheet.state.conflictRows || []) : []
                    delegate: ColumnLayout {
                        id: conflict
                        required property var modelData
                        objectName: "syncConflict-" + modelData.id
                        Layout.fillWidth: true
                        spacing: sheet.px(2)
                        Txt {
                            text: conflict.modelData.subject || ""
                            color: look.bright
                            font.bold: true
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: text !== ""
                            text: conflict.modelData.kind || ""
                            color: look.dim
                            font.pixelSize: sheet.px(11)
                            Layout.fillWidth: true
                        }
                        CheckRow {
                            objectName: "syncTakeLocal-" + conflict.modelData.id
                            Layout.fillWidth: true
                            title: translator.plain(sheet.texts.thisComputer || "")
                            // A setting's value may be lines (the board's
                            // settings that differ): under the name.
                            subtitle: conflict.modelData.key ? (conflict.modelData.local || "") : ""
                            detail: conflict.modelData.key ? "" : (conflict.modelData.local || "")
                            checked: conflict.modelData.take === "local"
                            editable: !sheet.busy
                            onToggled: syncGroup.action("choose", { id: conflict.modelData.id, value: "local" })
                        }
                        CheckRow {
                            objectName: "syncTakeRemote-" + conflict.modelData.id
                            Layout.fillWidth: true
                            title: conflict.modelData.remoteName || ""
                            subtitle: conflict.modelData.key ? (conflict.modelData.remote || "") : ""
                            detail: conflict.modelData.key ? "" : (conflict.modelData.remote || "")
                            checked: conflict.modelData.take === "remote"
                            editable: !sheet.busy
                            onToggled: syncGroup.action("choose", { id: conflict.modelData.id, value: "remote" })
                        }
                    }
                }
                Flow {
                    visible: sheet.kind === "conflicts"
                    Layout.fillWidth: true
                    spacing: sheet.px(actionStyle.icons ? 10 : 24)
                    Repeater {
                        model: sheet.kind === "conflicts" ? (sheet.state.takeAll || []) : []
                        delegate: KeyHint {
                            required property var modelData
                            required property int index
                            objectName: "syncTakeAll-" + index
                            button: true
                            action: "prefsActivate"
                            label: modelData.name || ""
                            enabled_: !sheet.busy
                            onActivated: syncGroup.action("chooseAll", { id: modelData.id })
                        }
                    }
                }

                // What runs, or why it failed.
                Txt {
                    objectName: "syncSheetProgress"
                    visible: sheet.busy && text !== ""
                    text: sheet.state.progress || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "syncSheetError"
                    visible: !sheet.busy && text !== ""
                    text: sheet.state.error || ""
                    color: theme.accent
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                Flow {
                    Layout.fillWidth: true
                    Layout.topMargin: sheet.px(6)
                    spacing: sheet.px(actionStyle.icons ? 10 : 24)
                    layoutDirection: Qt.RightToLeft
                    KeyHint {
                        objectName: "syncSheetSubmit"
                        button: true
                        primary: !sheet.destructive
                        destructive: sheet.destructive
                        action: sheet.destructive ? "prefsRemoveConfirm" : "prefsActivate"
                        keys: sheet.destructive ? "Ctrl+Enter" : "Enter"
                        label: translator.plain(sheet.kind === "conflicts" ? sheet.texts.resolve || "" : sheet.form.primary || "")
                        enabled_: sheet.ready
                        onActivated: sheet.submit()
                    }
                    KeyHint {
                        objectName: "syncSheetCancel"
                        button: true
                        primary: sheet.destructive
                        action: "cancel"
                        keys: sheet.destructive ? "Enter  Esc" : "Esc"
                        label: translator.plain(sheet.texts.cancel || "")
                        onActivated: sheet.cancel()
                    }
                }
            }
        }
    }
}
