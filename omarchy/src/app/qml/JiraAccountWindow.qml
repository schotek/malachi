// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of a Jira account (GTK jiraaccount.Dialog, jira_account.blp;
// macOS Preferences/JiraAccount): the site with Replace Token…, the
// account's name, the spaces, the synchronisation, the views and the
// statuses that count as closed, the notification e-mails and the comments
// posted by bots. Every rule is the controller's
// (core/jiraaccountcontroller.h), reached through `host.settings`; the
// window draws it as one page of rows, in the idiom of the assistants: Tab
// walks the rows, Space switches a row or does it (Replace Token…, an
// offered entry), ← and → choose, Delete removes the entry of a list with
// the keyboard, Enter in the field of a list adds what it holds and
// anywhere else saves, Escape closes without saving.
//
// The site's names (its spaces, statuses and user) are drawn as plain
// text.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Malachi

ApplicationWindow {
    id: aw
    required property var host
    readonly property var settings: host.settings
    readonly property var texts: settings ? settings.texts : ({})
    // Bumped whenever the controller changed: what its calls say is read
    // again.
    property int rev: 0
    readonly property bool editable: settings !== null && settings.editable

    width: px(680)
    height: px(720)
    minimumWidth: px(460)
    minimumHeight: px(420)
    title: texts.title || ""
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
        target: aw.settings
        function onChanged() { aw.rev++ }
        function onEntryFocusRequested(list) {
            const editor = aw.editorOf(list)
            if (editor)
                editor.take()
        }
    }

    readonly property var editors: [senders, botNames, hiddenLines, namePrefixes]
    function editorOf(list) {
        for (const e of aw.editors) {
            if (e.list === list)
                return e
        }
        return null
    }
    // Enter: the list whose field has the keyboard adds what it holds;
    // anywhere else the settings are saved.
    function goOn() {
        for (const e of aw.editors) {
            if (e.field.activeFocus) {
                e.commit()
                return
            }
        }
        aw.host.save()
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

    // --- the keys (those of the assistants: app/keytable.h, section Wizard)
    Shortcut { sequence: "Return"; onActivated: aw.goOn() }
    Shortcut { sequence: "Enter"; onActivated: aw.goOn() }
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
                objectName: "jiraSettingsTitle"
                text: aw.texts.title || ""
                color: look.bright
                font.bold: true
                font.pixelSize: aw.px(15)
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Txt {
                visible: text !== ""
                objectName: "jiraSettingsBanner"
                text: (aw.rev, aw.settings ? aw.settings.banner : "")
                color: theme.accent
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Txt {
                visible: text !== ""
                objectName: "jiraSettingsProgress"
                text: (aw.rev, aw.settings ? aw.settings.progress : "")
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
                spacing: aw.px(10)

                // --- the site
                Heading { text: aw.texts.siteTitle || "" }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: aw.px(2)
                    Txt {
                        text: aw.texts.siteAddress || ""
                        color: look.dim
                        font.pixelSize: aw.px(11)
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: aw.px(12)
                        Txt {
                            objectName: "jiraSettingsSite"
                            text: aw.settings ? aw.settings.siteAddress : ""
                            color: look.bright
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Txt {
                            text: aw.settings ? aw.settings.deploymentName : ""
                            color: look.dim
                        }
                    }
                }
                FormField {
                    id: accountName
                    objectName: "jiraSettingsName"
                    Layout.fillWidth: true
                    title: aw.texts.accountName || ""
                    text: aw.settings ? aw.settings.name : ""
                    locked: !aw.editable
                    onEdited: function (t) { aw.settings.name = t }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: aw.px(2)
                    Txt {
                        text: aw.texts.signedInAs || ""
                        color: look.dim
                        font.pixelSize: aw.px(11)
                    }
                    Txt {
                        objectName: "jiraSettingsUser"
                        text: aw.settings ? aw.settings.user : ""
                        color: look.bright
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: text !== ""
                        text: aw.settings ? aw.settings.userDetail : ""
                        color: look.dim
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                }
                CheckRow {
                    objectName: "jiraReplaceToken"
                    Layout.fillWidth: true
                    box: false
                    title: aw.texts.replaceToken || ""
                    subtitle: aw.settings ? aw.settings.tokenLabel : ""
                    editable: aw.editable
                    onToggled: aw.settings.replaceToken()
                }

                // --- the spaces
                Heading {
                    Layout.topMargin: aw.px(12)
                    text: aw.texts.spacesTitle || ""
                }
                Txt {
                    text: aw.texts.spacesDescription || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: aw.px(2)
                    // By count: a row keeps the keyboard while the choice
                    // changes.
                    Repeater {
                        id: spaceRows
                        model: aw.settings ? aw.settings.spaceRows.length : 0
                        delegate: CheckRow {
                            required property int index
                            readonly property var space: aw.settings && index < aw.settings.spaceRows.length ? aw.settings.spaceRows[index] : ({})
                            objectName: "jiraSettingsSpace" + index
                            Layout.fillWidth: true
                            title: space.title || ""
                            detail: space.count || ""
                            checked: space.selected === true
                            editable: aw.editable
                            onToggled: aw.settings.setSpace(space.id, !checked)
                        }
                    }
                    Txt {
                        visible: spaceRows.count === 0
                        text: aw.texts.noSpaces || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
                Txt {
                    visible: text !== ""
                    objectName: "jiraSettingsSpacesProblem"
                    text: aw.settings ? aw.settings.spacesProblemText : ""
                    color: look.danger
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // --- the synchronisation
                Heading {
                    Layout.topMargin: aw.px(12)
                    text: aw.texts.syncTitle || ""
                }
                ChoiceField {
                    objectName: "jiraSettingsOffline"
                    Layout.fillWidth: true
                    title: aw.texts.keepOffline || ""
                    choices: aw.settings ? aw.settings.offlineLabels : []
                    index: aw.settings ? aw.settings.offlineIndex : 0
                    enabled: aw.editable
                    onChosen: function (i) { aw.settings.offlineIndex = i }
                }
                Txt {
                    text: aw.texts.keepOfflineSubtitle || ""
                    color: look.dim
                    font.pixelSize: aw.px(11)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                CheckRow {
                    objectName: "jiraSettingsOnlyMine"
                    Layout.fillWidth: true
                    title: aw.texts.onlyMine || ""
                    subtitle: aw.texts.onlyMineSubtitle || ""
                    checked: aw.settings !== null && aw.settings.onlyMine
                    editable: aw.editable
                    onToggled: aw.settings.onlyMine = !aw.settings.onlyMine
                }
                CheckRow {
                    objectName: "jiraSettingsShowEvents"
                    Layout.fillWidth: true
                    title: aw.texts.showEvents || ""
                    checked: aw.settings !== null && aw.settings.showEvents
                    editable: aw.editable
                    onToggled: aw.settings.showEvents = !aw.settings.showEvents
                }

                // --- the views and the closed statuses
                Heading {
                    Layout.topMargin: aw.px(12)
                    text: aw.texts.foldersTitle || ""
                }
                Repeater {
                    model: aw.settings ? aw.settings.folders.length : 0
                    delegate: CheckRow {
                        required property int index
                        readonly property var view: aw.settings && index < aw.settings.folders.length ? aw.settings.folders[index] : ({})
                        objectName: "jiraSettingsFolder" + index
                        Layout.fillWidth: true
                        title: view.title || ""
                        checked: view.shown === true
                        editable: aw.editable
                        onToggled: aw.settings.setFolder(view.name, !checked)
                    }
                }
                Txt {
                    Layout.topMargin: aw.px(6)
                    text: aw.texts.closedStatuses || ""
                    color: theme.foreground
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Txt {
                    text: aw.texts.closedStatusesSubtitle || ""
                    color: look.dim
                    font.pixelSize: aw.px(11)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Repeater {
                    model: aw.settings ? aw.settings.statusGroups.length : 0
                    delegate: ColumnLayout {
                        id: group
                        required property int index
                        readonly property var groupData: aw.settings && index < aw.settings.statusGroups.length ? aw.settings.statusGroups[index] : ({})
                        Layout.fillWidth: true
                        spacing: aw.px(2)
                        Txt {
                            Layout.topMargin: aw.px(4)
                            text: group.groupData.title || ""
                            color: group.groupData.style === "status-done" ? theme.accent : look.dim
                            font.pixelSize: aw.px(11)
                            font.bold: true
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }
                        Repeater {
                            model: group.groupData.choices ? group.groupData.choices.length : 0
                            delegate: CheckRow {
                                required property int index
                                readonly property var choice: group.groupData.choices && index < group.groupData.choices.length ? group.groupData.choices[index] : ({})
                                objectName: "jiraSettingsStatus" + group.index + "_" + index
                                Layout.fillWidth: true
                                title: choice.name || ""
                                checked: choice.selected === true
                                editable: aw.editable
                                onToggled: aw.settings.setStatusAt(group.index, index, !checked)
                            }
                        }
                    }
                }
                Txt {
                    visible: text !== ""
                    objectName: "jiraSettingsStatusesProblem"
                    text: aw.settings ? aw.settings.statusesProblem : ""
                    color: look.danger
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // --- the notification e-mails
                Heading {
                    Layout.topMargin: aw.px(12)
                    text: aw.texts.notificationTitle || ""
                }
                ChoiceField {
                    objectName: "jiraSettingsMode"
                    Layout.fillWidth: true
                    title: aw.texts.notificationMode || ""
                    choices: aw.settings ? aw.settings.notificationLabels : []
                    index: aw.settings ? aw.settings.notificationIndex : 0
                    enabled: aw.editable
                    onChosen: function (i) { aw.settings.notificationIndex = i }
                }
                Txt {
                    visible: text !== ""
                    text: aw.settings ? aw.settings.notificationHint : ""
                    color: look.dim
                    font.pixelSize: aw.px(11)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ListEditor {
                    id: senders
                    objectName: "jiraSenders"
                    Layout.fillWidth: true
                    settings: aw.settings
                    list: JiraAccountController.Senders
                    rev: aw.rev
                    title: aw.texts.senders || ""
                    subtitle: aw.texts.sendersSubtitle || ""
                    placeholder: aw.settings ? aw.settings.sendersPlaceholder : ""
                    removeLabel: aw.texts.remove || ""
                    removeKey: aw.host.keyOf("prefsRemove")
                    editable: aw.editable && aw.settings !== null && aw.settings.sendersEditable
                }

                // --- the comments posted by bots
                Heading {
                    Layout.topMargin: aw.px(12)
                    text: aw.texts.botsTitle || ""
                }
                ListEditor {
                    id: botNames
                    objectName: "jiraBotNames"
                    Layout.fillWidth: true
                    settings: aw.settings
                    list: JiraAccountController.BotNames
                    rev: aw.rev
                    title: aw.texts.botNames || ""
                    subtitle: aw.texts.botNamesSubtitle || ""
                    removeLabel: aw.texts.remove || ""
                    removeKey: aw.host.keyOf("prefsRemove")
                    editable: aw.editable
                }
                ListEditor {
                    id: hiddenLines
                    objectName: "jiraHiddenLines"
                    Layout.fillWidth: true
                    settings: aw.settings
                    list: JiraAccountController.HiddenLines
                    rev: aw.rev
                    title: aw.texts.hiddenLines || ""
                    subtitle: aw.texts.hiddenLinesSubtitle || ""
                    removeLabel: aw.texts.remove || ""
                    removeKey: aw.host.keyOf("prefsRemove")
                    editable: aw.editable
                }
                ListEditor {
                    id: namePrefixes
                    objectName: "jiraNamePrefixes"
                    Layout.fillWidth: true
                    settings: aw.settings
                    list: JiraAccountController.NamePrefixes
                    rev: aw.rev
                    title: aw.texts.namePrefixes || ""
                    subtitle: aw.texts.namePrefixesSubtitle || ""
                    removeLabel: aw.texts.remove || ""
                    removeKey: aw.host.keyOf("prefsRemove")
                    editable: aw.editable
                }
            }
        }

        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "jiraSettingsKeys"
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
                objectName: "jiraSaveHint"
                keys: "Enter"
                label: translator.plain(qsTr("_Save"))
                enabled_: (aw.rev, aw.settings !== null && aw.settings.canSave)
                onActivated: aw.host.save()
            }
            KeyHint {
                action: "nextField"
                // Only a key: not in the mouse look.
                visible: !actionStyle.icons
                keys: "Tab"
                // Omarchy catalog (omarchy/po)
                label: qsTr("Next field")
                // Tab walks the fields: a key to know, not a button (a click
                // would take the keyboard from the field it is to move on from).
                clickable: false
            }
            KeyHint {
                button: true
                action: "cancel"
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
