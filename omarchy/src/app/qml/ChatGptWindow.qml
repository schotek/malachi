// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The ChatGPT (Codex) dialog (GTK chatgpt_integration.go,
// chatgpt_integration.blp): opened from Preferences → Integrations →
// ChatGPT. Its groups are the GTK dialog's: Codex (where it is and its
// version, or why it is missing; Choose…, Get Codex…), the account (its
// state; Continue with ChatGPT, Disconnect), the panel's Model (Codex's
// catalogue) and Manage usage. Every row and rule is the Assistant's
// (`assistant.chatgpt`, gobridge/chatgpt.go); the window draws them in
// the idiom of the AI account dialog: Tab walks the rows, Space does the
// focused one, ← and → choose a model, Escape closes.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import Malachi

ApplicationWindow {
    id: cw
    required property var host
    readonly property var dialog: assistant.chatgpt
    readonly property var modelRow: dialog.model || ({})

    function button(name) { return cw.dialog[name] || ({}) }
    function act(name, args) { assistant.action(name, args || {}) }

    width: px(560)
    height: px(560)
    minimumWidth: px(420)
    minimumHeight: px(380)
    title: cw.dialog.title || ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    onClosing: cw.host.closing()
    Component.onCompleted: first.take()

    Shortcut { sequence: "Escape"; onActivated: cw.host.dismiss() }

    // Choose…: only a native Codex executable is taken (Locate).
    FileDialog {
        id: chooser
        objectName: "chatgptChooser"
        fileMode: FileDialog.OpenFile
        title: cw.button("choose").label ? translator.plain(cw.button("choose").label) : ""
        onAccepted: cw.act("chatgptChoose", { path: cw.host.localPath(selectedFile) })
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: cw.px(24)
            Layout.rightMargin: cw.px(24)
            Layout.topMargin: cw.px(18)
            Layout.bottomMargin: cw.px(12)
            spacing: cw.px(6)
            Txt {
                objectName: "chatgptTitle"
                text: cw.dialog.title || ""
                color: look.bright
                font.bold: true
                font.pixelSize: cw.px(15)
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Txt {
                objectName: "chatgptDescription"
                visible: text !== ""
                text: cw.dialog.description || ""
                color: look.dim
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: form.implicitHeight + cw.px(36)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: form
                x: cw.px(24)
                y: cw.px(18)
                width: scroller.width - cw.px(48)
                spacing: cw.px(10)

                // Codex: its path · version, or why it is missing.
                Heading {
                    text: cw.dialog.codexTitle || ""
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "chatgptCodex"
                    text: cw.dialog.codexSubtitle || ""
                    color: theme.foreground
                    wrapMode: Text.WrapAnywhere
                    Layout.fillWidth: true
                }
                CheckRow {
                    id: first
                    objectName: "chatgptChoose"
                    visible: cw.button("choose").shown === true
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(cw.button("choose").label || "")
                    editable: cw.button("choose").enabled === true
                    onToggled: chooser.open()
                }
                CheckRow {
                    objectName: "chatgptInstall"
                    visible: cw.button("install").shown === true
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(cw.button("install").label || "")
                    editable: cw.button("install").enabled === true
                    onToggled: cw.act("chatgptInstall")
                }

                // The account: its state, then sign in or out.
                Heading {
                    text: cw.dialog.accountTitle ? translator.plain(cw.dialog.accountTitle) : ""
                    Layout.topMargin: cw.px(8)
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "chatgptAccount"
                    text: cw.dialog.accountState || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                CheckRow {
                    objectName: "chatgptSignIn"
                    visible: cw.button("signIn").shown === true
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(cw.button("signIn").label || "")
                    editable: cw.button("signIn").enabled === true
                    onToggled: cw.act("chatgptSignIn")
                }
                CheckRow {
                    objectName: "chatgptDisconnect"
                    visible: cw.button("disconnect").shown === true
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(cw.button("disconnect").label || "")
                    editable: cw.button("disconnect").enabled === true
                    onToggled: cw.act("chatgptDisconnect")
                }

                // The panel's model (Codex's catalogue), once connected.
                ChoiceField {
                    objectName: "chatgptModel"
                    visible: cw.modelRow.shown === true
                    Layout.topMargin: cw.px(8)
                    Layout.fillWidth: true
                    enabled: cw.modelRow.enabled === true
                    opacity: enabled ? 1 : 0.55
                    title: cw.modelRow.title || ""
                    choices: cw.modelRow.options || []
                    index: Math.max(0, cw.modelRow.index === undefined ? 0 : cw.modelRow.index)
                    onChosen: function (i) { cw.act("chatgptModel", { value: i }) }
                }
                Txt {
                    objectName: "chatgptModelSubtitle"
                    visible: text !== ""
                    text: cw.modelRow.subtitle || ""
                    color: look.dim
                    font.pixelSize: cw.px(11)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // Manage usage: ChatGPT's own page.
                CheckRow {
                    objectName: "chatgptUsage"
                    visible: cw.button("usage").shown === true
                    Layout.topMargin: cw.px(8)
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(cw.button("usage").label || "")
                    editable: cw.button("usage").enabled === true
                    onToggled: cw.act("chatgptUsage")
                }
            }
        }

        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "chatgptKeys"
            readonly property real oneLine: {
                let w = 0, n = 0
                for (let i = 0; i < children.length; ++i) {
                    if (children[i].visible) {
                        w += children[i].implicitWidth
                        ++n
                    }
                }
                return w + Math.max(0, n - 1) * spacing
            }
            Layout.fillWidth: !actionStyle.icons
            Layout.alignment: actionStyle.icons ? Qt.AlignRight : Qt.AlignLeft
            Layout.preferredWidth: actionStyle.icons ? Math.ceil(oneLine) + 1 : -1
            Layout.maximumWidth: parent.width - cw.px(48)
            Layout.leftMargin: cw.px(24)
            Layout.rightMargin: cw.px(24)
            Layout.topMargin: cw.px(10)
            Layout.bottomMargin: cw.px(12)
            spacing: cw.px(22)
            KeyHint {
                action: "nextField"
                // Only a key: not in the mouse look.
                visible: !actionStyle.icons
                keys: "Tab"
                // Omarchy catalog (omarchy/po)
                label: qsTr("Next field")
                clickable: false
            }
            KeyHint {
                button: true
                action: "cancel"
                objectName: "chatgptCloseHint"
                keys: "Esc"
                label: translator.plain(qsTr("_Close"))
                onActivated: cw.host.dismiss()
            }
        }
    }

    Toast {
        source: cw.host
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: cw.px(56)
    }
}
