// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The assistant that adds a Jira account, and in its edit mode replaces the
// token of one (GTK accountwizard.JiraWizard, jira_wizard.blp; macOS
// AccountWizard/Jira). The pages and every rule are the core's
// (core/jirawizardflow.h), reached through `host.flow`; the window holds
// the layout and the keys, in the idiom of the mail assistant
// (WizardWindow.qml): one surface, no buttons, the actions are keys shown
// at the bottom. Enter is the page's button (Next, Save, Add Account),
// Escape goes back and, on the first page, closes; Tab walks the rows,
// Space switches a space or "Only Issues Involving Me" (CheckRow.qml), ←
// and → choose the offline window (ChoiceField.qml), Ctrl+O opens "Create
// API Token…" in the browser.
//
// What the site sends (its title and version, the spaces' keys and names,
// its refusals) is drawn as plain text.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: jw
    required property var host
    readonly property var flow: host.flow
    // jirawizard::Page: 0 the site, 1 the credentials, 2 the spaces.
    readonly property int page: flow ? flow.page : 0
    readonly property bool busy: flow !== null && flow.busy

    width: px(620)
    height: px(640)
    minimumWidth: px(420)
    minimumHeight: px(420)
    title: flow ? translator.plain(flow.title) : ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    onClosing: jw.host.closing()
    Component.onCompleted: jw.takeFirst()
    onPageChanged: jw.takeFirst()
    // The row with the keyboard stays in sight.
    onActiveFocusItemChanged: jw.reveal(jw.activeFocusItem)

    Connections {
        target: jw.flow
        // jirawizardflow.h Field: 1 the site, 2 the login, 4 the token, 8
        // the address.
        function onFocusWanted(field) {
            if (field === 1)
                site.take()
            else if (field === 2)
                login.take()
            else if (field === 4)
                token.take()
            else if (field === 8)
                email.take()
        }
    }

    // The page's first field takes the keyboard.
    function takeFirst() {
        if (!jw.flow)
            return
        if (jw.page === 0)
            site.take()
        else if (jw.page === 1) {
            if (jw.flow.showsLogin && jw.flow.loginEditable && jw.flow.login === "")
                login.take()
            else
                token.take()
        } else if (jw.flow.emailShown)
            email.take()
        else if (spaceRows.count > 0)
            spaceRows.itemAt(0).take()
        else
            onlyMine.take()
    }
    function reveal(item) {
        if (!item || !scroller.contentItem)
            return
        const at = item.mapToItem(scroller.contentItem, 0, 0)
        const margin = jw.px(12)
        if (at.y - margin < scroller.contentY)
            scroller.contentY = Math.max(0, at.y - margin)
        else if (at.y + item.height + margin > scroller.contentY + scroller.height)
            scroller.contentY = Math.min(Math.max(0, scroller.contentHeight - scroller.height),
                                         at.y + item.height + margin - scroller.height)
    }
    // The page's button may act: GTK's sensitivity of it.
    function canGoOn() {
        if (!jw.flow || jw.busy)
            return false
        if (jw.page === 0)
            return jw.flow.siteOk
        if (jw.page === 2)
            return jw.flow.spacesProblem === "" && jw.flow.spaces.length > 0
        return true
    }
    function goOn() {
        if (jw.canGoOn())
            jw.host.goOn()
        else if (jw.page === 0 && !jw.busy)
            jw.host.goOn() // the flow flags the field and says why
    }
    function banner() {
        if (!jw.flow)
            return ""
        return jw.page === 0 ? jw.flow.siteBanner : jw.page === 1 ? jw.flow.credentialsBanner : jw.flow.spacesBanner
    }

    // --- the keys (app/keytable.h, section Wizard: those of the mail
    // assistant, which this window shares) -------------------------------------
    Shortcut { sequence: "Return"; onActivated: jw.goOn() }
    Shortcut { sequence: "Enter"; onActivated: jw.goOn() }
    Shortcut { sequence: "Escape"; onActivated: jw.host.goBack() }
    Shortcut { sequence: "Ctrl+O"; enabled: jw.page === 1 && !jw.busy; onActivated: jw.host.openTokenHelp() }

    Item {
        anchors.fill: parent

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The page's title, its banner and the progress of a call.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: jw.px(24)
                Layout.rightMargin: jw.px(24)
                Layout.topMargin: jw.px(18)
                Layout.bottomMargin: jw.px(12)
                spacing: jw.px(6)
                Txt {
                    objectName: "jiraTitle"
                    text: jw.flow ? jw.flow.pageTitle(jw.page) : ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: jw.px(15)
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Txt {
                    visible: text !== ""
                    objectName: "jiraBanner"
                    text: jw.banner()
                    color: theme.accent
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    visible: jw.busy
                    objectName: "jiraProgress"
                    text: jw.flow ? jw.flow.progress : ""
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
                contentHeight: pages.implicitHeight + jw.px(36)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                StackLayout {
                    id: pages
                    x: jw.px(24)
                    y: jw.px(18)
                    width: scroller.width - jw.px(48)
                    currentIndex: jw.page

                    // 0: the site.
                    ColumnLayout {
                        objectName: "jiraSitePage"
                        spacing: jw.px(12)
                        Txt {
                            text: jw.flow ? jw.flow.siteDescription : ""
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        FormField {
                            id: site
                            objectName: "jiraSite"
                            Layout.fillWidth: true
                            title: jw.flow ? jw.flow.siteAddressLabel : ""
                            placeholder: jw.flow ? jw.flow.sitePlaceholder : ""
                            text: jw.flow ? jw.flow.site : ""
                            error: jw.flow !== null && jw.flow.siteError
                            locked: jw.busy
                            onEdited: function (t) { jw.flow.site = t }
                        }
                        // Why the address is no address, else what answered.
                        Txt {
                            visible: text !== ""
                            objectName: "jiraSiteStatus"
                            text: !jw.flow ? "" : jw.flow.siteProblem !== "" ? jw.flow.siteProblem : jw.flow.detected
                            color: jw.flow && jw.flow.siteProblem !== "" ? look.danger : look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }

                    // 1: the credentials of the site's deployment.
                    ColumnLayout {
                        objectName: "jiraCredentialsPage"
                        spacing: jw.px(12)
                        Txt {
                            visible: text !== ""
                            objectName: "jiraDetected"
                            text: jw.flow ? jw.flow.detected : ""
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: text !== ""
                            objectName: "jiraCredentialsHelp"
                            text: jw.flow ? jw.flow.credentialsHelp : ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        FormField {
                            id: login
                            objectName: "jiraLogin"
                            visible: jw.flow !== null && jw.flow.showsLogin
                            Layout.fillWidth: true
                            title: jw.flow ? translator.plain(jw.flow.loginLabel) : ""
                            text: jw.flow ? jw.flow.login : ""
                            error: jw.flow !== null && jw.flow.loginError
                            editable: jw.flow !== null && jw.flow.loginEditable
                            locked: jw.busy
                            onEdited: function (t) { jw.flow.login = t }
                        }
                        FormField {
                            id: token
                            objectName: "jiraToken"
                            Layout.fillWidth: true
                            title: jw.flow ? translator.plain(jw.flow.tokenLabel) : ""
                            password: true
                            text: jw.flow ? jw.flow.token : ""
                            error: jw.flow !== null && jw.flow.tokenError
                            locked: jw.busy
                            onEdited: function (t) { jw.flow.token = t }
                        }
                    }

                    // 2: the spaces, the address a Data Center site hides,
                    // and what of them is kept.
                    ColumnLayout {
                        objectName: "jiraSpacesPage"
                        spacing: jw.px(10)
                        Txt {
                            text: jw.flow ? jw.flow.spacesDescription : ""
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        FormField {
                            id: email
                            objectName: "jiraEmail"
                            visible: jw.flow !== null && jw.flow.emailShown
                            Layout.fillWidth: true
                            title: jw.flow ? jw.flow.emailLabel : ""
                            text: jw.flow ? jw.flow.email : ""
                            error: jw.flow !== null && jw.flow.emailError
                            locked: jw.busy
                            onEdited: function (t) { jw.flow.email = t }
                        }
                        ColumnLayout {
                            objectName: "jiraSpaces"
                            Layout.fillWidth: true
                            spacing: jw.px(2)
                            // By count: a row keeps the keyboard while the
                            // choice changes.
                            Repeater {
                                id: spaceRows
                                model: jw.flow ? jw.flow.spaces.length : 0
                                delegate: CheckRow {
                                    required property int index
                                    readonly property var space: jw.flow && index < jw.flow.spaces.length ? jw.flow.spaces[index] : ({})
                                    objectName: "jiraSpace" + index
                                    Layout.fillWidth: true
                                    title: space.title || ""
                                    detail: space.count || ""
                                    checked: space.selected === true
                                    editable: !jw.busy
                                    onToggled: jw.flow.setSpace(space.id, !checked)
                                }
                            }
                            Txt {
                                visible: jw.flow !== null && jw.flow.spaces.length === 0
                                text: jw.flow ? jw.flow.noSpacesText : ""
                                color: look.dim
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                        Txt {
                            visible: text !== "" && spaceRows.count > 0
                            objectName: "jiraSpacesProblem"
                            text: jw.flow ? jw.flow.spacesProblem : ""
                            color: look.danger
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        CheckRow {
                            id: onlyMine
                            objectName: "jiraOnlyMine"
                            Layout.fillWidth: true
                            Layout.topMargin: jw.px(8)
                            title: jw.flow ? jw.flow.onlyMineLabel : ""
                            subtitle: jw.flow ? jw.flow.onlyMineSubtitle : ""
                            checked: jw.flow !== null && jw.flow.onlyMine
                            editable: !jw.busy
                            onToggled: jw.flow.onlyMine = !jw.flow.onlyMine
                        }
                        ChoiceField {
                            objectName: "jiraOffline"
                            Layout.fillWidth: true
                            title: jw.flow ? jw.flow.keepOfflineLabel : ""
                            choices: jw.flow ? jw.flow.offlineLabels : []
                            index: jw.flow ? jw.flow.offlineIndex : 0
                            enabled: !jw.busy
                            onChosen: function (i) { jw.flow.offlineIndex = i }
                        }
                        Txt {
                            text: jw.flow ? jw.flow.keepOfflineSubtitle : ""
                            color: look.dim
                            font.pixelSize: jw.px(11)
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }
                }
            }

            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            // What the keys do on this page.
            Flow {
                objectName: "jiraKeys"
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
                Layout.maximumWidth: parent.width - jw.px(48)
                Layout.leftMargin: jw.px(24)
                Layout.rightMargin: jw.px(24)
                Layout.topMargin: jw.px(10)
                Layout.bottomMargin: jw.px(12)
                spacing: jw.px(22)

                KeyHint {
                    button: true
                    primary: true
                    action: "wizardNext"
                    objectName: "jiraNextHint"
                    keys: jw.host.keyOf("wizardNext")
                    label: jw.flow ? translator.plain(jw.flow.nextLabel(jw.page)) : ""
                    enabled_: jw.canGoOn()
                    onActivated: jw.goOn()
                }
                KeyHint {
                    button: true
                    action: "wizardOpen"
                    objectName: "jiraTokenHint"
                    visible: jw.page === 1 && jw.flow !== null && jw.flow.helpButton !== ""
                    keys: jw.host.keyOf("wizardOpen")
                    label: jw.flow ? translator.plain(jw.flow.helpButton) : ""
                    enabled_: !jw.busy
                    onActivated: jw.host.openTokenHelp()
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
                    action: jw.flow && jw.flow.canGoBack ? "wizardBack" : "close"
                    objectName: "jiraBackHint"
                    keys: jw.host.keyOf("wizardBack")
                    // Omarchy catalog (omarchy/po)
                    label: jw.flow && jw.flow.canGoBack ? qsTr("Back") : qsTr("Close")
                    onActivated: jw.host.goBack()
                }
            }
        }

        Toast {
            source: jw.host
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: jw.px(56)
        }
    }
}
