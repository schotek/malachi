// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The dialog of an AI provider account (GTK aiaccount, ai_account.blp):
// added from Preferences → Integrations → Add… of a provider, or edited
// from its row there. Every rule is the controller's (core/aiaccount.h),
// reached through `host.account`; the window draws it as one page of rows
// in the idiom of the Jira settings: Tab walks the rows, Space switches
// the consent or does Replace Key…, ← and → choose one of the listed
// models, Enter tests until the provider answered and then adds or saves,
// Escape closes without saving.
//
// The API key is typed into a password field and goes only to the
// daemon. What a provider sends (its model ids, its refusals) is drawn as
// plain text.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Malachi

ApplicationWindow {
    id: aw
    required property var host
    readonly property var account: host.account
    readonly property var texts: account ? account.texts : ({})
    readonly property bool busy: account !== null && account.busy

    width: px(620)
    height: px(680)
    minimumWidth: px(440)
    minimumHeight: px(420)
    title: account ? account.title : ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    onClosing: aw.host.closing()
    Component.onCompleted: accountName.take()
    onActiveFocusItemChanged: aw.reveal(aw.activeFocusItem)

    Connections {
        target: aw.account
        // aiaccount::Field: 1 the name, 2 the server, 3 the key, 4 the
        // model, 5 the board's model, 6 the consent.
        function onFocusWanted(field) {
            if (field === 1)
                accountName.take()
            else if (field === 2)
                server.take()
            else if (field === 3)
                apiKey.take()
            else if (field === 4)
                model.take()
            else if (field === 5)
                boardModel.take()
            else if (field === 6)
                consent.take()
        }
    }

    function reveal(item) {
        if (!item || !scroller.contentItem)
            return
        const at = item.mapToItem(scroller.contentItem, 0, 0)
        const margin = aw.px(12)
        if (at.y - margin < scroller.contentY)
            scroller.contentY = Math.max(0, at.y - margin)
        else if (at.y + item.height + margin > scroller.contentY + scroller.height)
            scroller.contentY = Math.min(Math.max(0, scroller.contentHeight - scroller.height),
                                         at.y + item.height + margin - scroller.height)
    }

    // --- the keys (those of the Jira settings: Enter, Escape)
    Shortcut { sequence: "Return"; onActivated: aw.host.goOn() }
    Shortcut { sequence: "Enter"; onActivated: aw.host.goOn() }
    Shortcut { sequence: "Escape"; onActivated: aw.host.dismiss() }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The title, the banner and the progress of a call.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: aw.px(24)
            Layout.rightMargin: aw.px(24)
            Layout.topMargin: aw.px(18)
            Layout.bottomMargin: aw.px(12)
            spacing: aw.px(6)
            Txt {
                objectName: "aiTitle"
                text: aw.account ? aw.account.title : ""
                color: look.bright
                font.bold: true
                font.pixelSize: aw.px(15)
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Txt {
                visible: text !== ""
                objectName: "aiBanner"
                text: aw.account ? aw.account.banner : ""
                color: theme.accent
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Txt {
                visible: text !== ""
                objectName: "aiProgress"
                text: aw.account ? aw.account.progress : ""
                color: look.dim
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: form.implicitHeight + aw.px(36)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: form
                x: aw.px(24)
                y: aw.px(18)
                width: scroller.width - aw.px(48)
                spacing: aw.px(12)

                // The provider: fixed, named.
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: aw.px(4)
                    Txt {
                        text: aw.texts.provider || ""
                        color: look.dim
                        font.pixelSize: aw.px(11)
                        Layout.fillWidth: true
                    }
                    Txt {
                        objectName: "aiProvider"
                        text: aw.account ? aw.account.providerName : ""
                        color: look.bright
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                }
                FormField {
                    id: accountName
                    objectName: "aiName"
                    Layout.fillWidth: true
                    title: aw.texts.name || ""
                    text: aw.account ? aw.account.name : ""
                    error: aw.account !== null && aw.account.problem === 1
                    locked: aw.busy
                    onEdited: function (t) { aw.account.setName(t) }
                }
                FormField {
                    id: server
                    objectName: "aiServer"
                    visible: aw.account !== null && aw.account.usesServer
                    Layout.fillWidth: true
                    title: aw.texts.server || ""
                    text: aw.account ? aw.account.baseUrl : ""
                    error: aw.account !== null && aw.account.problem === 2
                    locked: aw.busy
                    onEdited: function (t) { aw.account.setBaseUrl(t) }
                }
                Txt {
                    visible: server.visible
                    text: aw.texts.serverHint || ""
                    color: look.dim
                    font.pixelSize: aw.px(11)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    visible: text !== ""
                    objectName: "aiHttpWarning"
                    text: aw.account ? aw.account.httpWarning : ""
                    color: look.danger
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // The key: a field while it is typed, "Key stored" with
                // Replace Key… once the account has one.
                CheckRow {
                    id: storedKey
                    objectName: "aiReplaceKey"
                    visible: aw.account !== null && aw.account.keyStored
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(aw.texts.replaceKey || "")
                    subtitle: aw.texts.keyStored || ""
                    editable: !aw.busy
                    onToggled: aw.account.replaceKey()
                }
                FormField {
                    id: apiKey
                    objectName: "aiKey"
                    visible: aw.account !== null && !aw.account.keyStored
                    Layout.fillWidth: true
                    title: aw.account ? aw.account.keyLabel : ""
                    password: true
                    text: aw.account ? aw.account.key : ""
                    error: aw.account !== null && aw.account.problem === 3
                    locked: aw.busy
                    onEdited: function (t) { aw.account.setKey(t) }
                }
                CheckRow {
                    objectName: "aiKeepKey"
                    visible: aw.account !== null && aw.account.replacing
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(aw.texts.keepKey || "")
                    editable: !aw.busy
                    onToggled: aw.account.keepKey()
                }
                // What the last test said.
                Txt {
                    visible: text !== ""
                    objectName: "aiTest"
                    text: aw.account ? aw.account.testText : ""
                    color: aw.account && aw.account.testOk ? theme.accent : look.danger
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // The models and the consent wait for a test that reached
                // the provider (Unlocked).
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: aw.px(12)
                    enabled: aw.account !== null && aw.account.unlocked
                    opacity: enabled ? 1 : 0.55
                    FormField {
                        id: model
                        objectName: "aiModel"
                        Layout.fillWidth: true
                        title: aw.texts.model || ""
                        text: aw.account ? aw.account.model : ""
                        error: aw.account !== null && aw.account.problem === 4
                        locked: aw.busy
                        onEdited: function (t) { aw.account.setModel(t) }
                    }
                    ChoiceField {
                        objectName: "aiModels"
                        visible: aw.account !== null && aw.account.models.length > 0
                        Layout.fillWidth: true
                        title: aw.texts.modelHint || ""
                        choices: aw.account ? aw.account.models : []
                        index: aw.account ? Math.max(0, aw.account.modelIndex) : 0
                        onChosen: function (i) { aw.account.pickModel(i) }
                    }
                    FormField {
                        id: boardModel
                        objectName: "aiBoardModel"
                        Layout.fillWidth: true
                        title: aw.texts.boardModel || ""
                        text: aw.account ? aw.account.boardModel : ""
                        error: aw.account !== null && aw.account.problem === 5
                        locked: aw.busy
                        onEdited: function (t) { aw.account.setBoardModel(t) }
                    }
                    Txt {
                        text: aw.texts.boardModelHint || ""
                        color: look.dim
                        font.pixelSize: aw.px(11)
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    // The consent (docs/plans/ai-api.md D7): what leaves,
                    // where it goes, and the check box Save needs.
                    ColumnLayout {
                        visible: aw.account !== null && aw.account.needsConsent
                        Layout.fillWidth: true
                        Layout.topMargin: aw.px(6)
                        spacing: aw.px(6)
                        Heading {
                            text: aw.texts.consentHeading || ""
                            Layout.fillWidth: true
                        }
                        Txt {
                            objectName: "aiConsentBody"
                            text: aw.account ? aw.account.consentBody : ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        CheckRow {
                            id: consent
                            objectName: "aiConsent"
                            Layout.fillWidth: true
                            title: aw.texts.consentCheckbox || ""
                            checked: aw.account !== null && aw.account.consent
                            editable: !aw.busy
                            onToggled: aw.account.setConsent(!aw.account.consent)
                        }
                    }
                }
            }
        }

        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "aiKeys"
            // The mouse's look: one row of buttons at the right end.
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
            Layout.maximumWidth: parent.width - aw.px(48)
            Layout.leftMargin: aw.px(24)
            Layout.rightMargin: aw.px(24)
            Layout.topMargin: aw.px(10)
            Layout.bottomMargin: aw.px(12)
            spacing: aw.px(22)
            KeyHint {
                button: true
                primary: true
                action: "saveSettings"
                objectName: "aiNextHint"
                keys: "Enter"
                label: aw.account ? translator.plain(aw.account.nextLabel) : ""
                enabled_: !aw.busy
                onActivated: aw.host.goOn()
            }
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
                objectName: "aiCancelHint"
                keys: "Esc"
                label: translator.plain(qsTr("_Cancel"))
                onActivated: aw.host.dismiss()
            }
        }
    }

    Toast {
        source: aw.host
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: aw.px(56)
    }
}
