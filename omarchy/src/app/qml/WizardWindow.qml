// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The account assistant: adding a mail account, its settings, signing in
// again. The pages and every rule are the core's (core/accountwizard.h),
// which the window reaches through `host.wizard`; the window holds the
// layout and the keys (app/keytable.h, section Wizard), in the idiom of
// Omarchy: one surface, no buttons, the actions are keys shown at the
// bottom. Enter goes on, Escape goes back and, on the first page, closes.
//
// Every text a server or the daemon sent (a certificate's subject, a
// server's refusal) is drawn as plain text.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Malachi

ApplicationWindow {
    id: ww
    required property var host
    readonly property var wizard: host.wizard
    readonly property int page: wizard ? wizard.page : AccountWizard.Identity

    width: px(640)
    height: px(680)
    minimumWidth: px(420)
    minimumHeight: px(420)
    title: wizard ? translator.plain(wizard.title) : ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    readonly property var securityChoices: wizard ? wizard.securityChoices.map(c => translator.plain(c)) : []
    readonly property bool trustOpen: wizard !== null && wizard.trustQuestionOpen
    readonly property bool overlay: trustOpen || picker.open || help.open
    readonly property bool busy: page === AccountWizard.Discovering || page === AccountWizard.Testing
                                 || page === AccountWizard.SignInWaiting

    onClosing: ww.host.closing()

    Component.onCompleted: ww.takeFirst()
    onPageChanged: ww.takeFirst()
    Connections {
        target: ww.wizard
        function onPasswordWanted() { password.take() }
        function onEmailWanted() { email.take() }
    }

    // The first field of a page takes the keyboard; a page without one
    // leaves it with the window.
    function takeFirst() {
        if (!ww.wizard)
            return
        if (ww.page === AccountWizard.Identity) {
            if (ww.wizard.passwordError)
                password.take()
            else if (ww.wizard.emailEditable && ww.wizard.email === "")
                email.take()
            else if (ww.wizard.passwordVisible)
                password.take()
            else
                displayName.take()
        } else if (ww.page === AccountWizard.Servers) {
            imapRows.take()
        } else {
            sink.forceActiveFocus()
        }
    }

    function goOn() {
        if (help.open)
            help.open = false
        else if (picker.open)
            picker.accept()
        else
            ww.host.goOn()
    }
    function goBack() {
        if (help.open)
            help.open = false
        else if (picker.open)
            picker.close()
        else
            ww.host.goBack()
    }
    function pickLinked() {
        if (ww.page !== AccountWizard.Identity)
            return
        picker.show("linked", qsTr("Signed In on This Computer"), ww.host.linkedItems())
    }
    function pickServices() {
        if (!ww.wizard || !ww.wizard.servicesShown)
            return
        picker.show("services", ww.wizard.servicesTitle, ww.host.serviceItems())
    }
    function picked(purpose, id) {
        if (purpose === "linked")
            ww.wizard.useLinked(parseInt(id))
        else if (purpose === "services")
            ww.host.pickService(id)
    }

    // --- the keys (app/keytable.h, section Wizard) -----------------------------
    Shortcut { sequence: "Return"; onActivated: ww.goOn() }
    Shortcut { sequence: "Enter"; onActivated: ww.goOn() }
    Shortcut { sequence: "Escape"; onActivated: ww.goBack() }
    Shortcut { sequence: "Ctrl+O"; enabled: !ww.overlay; onActivated: ww.host.openOutside() }
    Shortcut { sequence: "Ctrl+Shift+O"; enabled: !ww.overlay; onActivated: ww.host.otherWay() }
    Shortcut { sequence: "Ctrl+L"; enabled: !ww.overlay && ww.wizard !== null && ww.wizard.linkedAccounts.length > 0; onActivated: ww.pickLinked() }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: !ww.overlay; onActivated: ww.pickServices() }
    Shortcut { sequence: "Ctrl+E"; enabled: !ww.overlay && ww.page === AccountWizard.Results && ww.wizard !== null && ww.wizard.editShown; onActivated: ww.wizard.edit() }
    Shortcut {
        sequence: "Ctrl+Shift+A"
        enabled: !ww.overlay && ww.page === AccountWizard.Results && ww.wizard !== null && ww.wizard.addAnywayShown
        onActivated: ww.wizard.add()
    }
    Shortcut { sequence: "Ctrl+T"; enabled: !ww.overlay; onActivated: ww.host.trustRefused() }
    Shortcut { sequence: "Ctrl+Return"; enabled: ww.trustOpen; onActivated: ww.host.trustCertificate() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: ww.trustOpen; onActivated: ww.host.trustCertificate() }
    Shortcut { sequence: "Ctrl+Shift+K"; enabled: !ww.overlay; onActivated: ww.host.forgetPinned() }
    Shortcut { sequence: "F1"; enabled: !ww.trustOpen && !picker.open; onActivated: help.open = !help.open }
    Shortcut { sequence: "Ctrl+/"; enabled: !ww.trustOpen && !picker.open; onActivated: help.open = !help.open }
    Shortcut { sequence: "Down"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "Up"; enabled: picker.open; onActivated: picker.move(-1) }

    Item {
        anchors.fill: parent

        Item {
            id: sink
            objectName: "sink"
            focus: true
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The title and, under it, what the page asks.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: ww.px(24)
                Layout.rightMargin: ww.px(24)
                Layout.topMargin: ww.px(18)
                Layout.bottomMargin: ww.px(12)
                spacing: ww.px(6)
                Txt {
                    objectName: "wizardTitle"
                    text: ww.pageTitle()
                    color: look.bright
                    font.bold: true
                    font.pixelSize: ww.px(15)
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Txt {
                    visible: text !== ""
                    objectName: "wizardBanner"
                    text: ww.wizard ? ww.wizard.banner : ""
                    color: theme.accent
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
                contentHeight: pages.implicitHeight + ww.px(36)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                StackLayout {
                    id: pages
                    x: ww.px(24)
                    y: ww.px(18)
                    width: scroller.width - ww.px(48)
                    currentIndex: ww.pageIndex()

                    // 0: the identity page (also while the servers are looked up).
                    ColumnLayout {
                        objectName: "identityPage"
                        spacing: ww.px(14)
                        Txt {
                            text: qsTr("Enter your e-mail address and, unless the account signs in through your browser, its password. Malachi Mail will look up the server settings for you.")
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        FormField {
                            id: displayName
                            objectName: "displayName"
                            Layout.fillWidth: true
                            title: qsTr("Your Name")
                            text: ww.wizard ? ww.wizard.displayName : ""
                            editable: ww.page === AccountWizard.Identity
                            onEdited: function (t) { ww.wizard.displayName = t }
                        }
                        FormField {
                            id: email
                            objectName: "email"
                            Layout.fillWidth: true
                            title: qsTr("E-mail Address")
                            text: ww.wizard ? ww.wizard.email : ""
                            error: ww.wizard !== null && ww.wizard.emailError
                            editable: ww.page === AccountWizard.Identity && ww.wizard !== null && ww.wizard.emailEditable
                            onEdited: function (t) { ww.wizard.email = t }
                        }
                        FormField {
                            id: password
                            objectName: "password"
                            visible: ww.wizard !== null && ww.wizard.passwordVisible
                            Layout.fillWidth: true
                            title: ww.wizard ? translator.plain(ww.wizard.passwordLabel) : ""
                            password: true
                            text: ww.wizard ? ww.wizard.password : ""
                            error: ww.wizard !== null && ww.wizard.passwordError
                            editable: ww.page === AccountWizard.Identity
                            onEdited: function (t) { ww.wizard.password = t }
                        }
                        // Accounts of GNOME Online Accounts: picked with a key.
                        ColumnLayout {
                            visible: ww.wizard !== null && ww.wizard.linkedAccounts.length > 0
                            Layout.fillWidth: true
                            Layout.topMargin: ww.px(8)
                            spacing: ww.px(4)
                            Heading { text: qsTr("Signed In on This Computer") }
                            Txt {
                                text: qsTr("Accounts from GNOME Online Accounts can be added without a password.")
                                color: look.dim
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Repeater {
                                model: ww.wizard ? ww.wizard.linkedAccounts : []
                                delegate: Txt {
                                    required property var modelData
                                    text: modelData.title + (modelData.email !== "" && modelData.email !== modelData.title ? "  ·  " + modelData.email : "")
                                          + (modelData.configured ? "  ·  " + translator.plain(modelData.label) : "")
                                    color: modelData.configured ? look.dim : theme.foreground
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }

                    // 1: GNOME Online Accounts holds the sign-in.
                    ColumnLayout {
                        objectName: "onlineAccountsPage"
                        spacing: ww.px(14)
                        Txt {
                            text: ww.wizard ? ww.wizard.onlineAccountsText : ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: !ww.host.onlineAccountsAvailable
                            // Omarchy catalog (omarchy/po)
                            text: qsTr("GNOME Settings is not installed on this computer: Online Accounts cannot be opened from here.")
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }

                    // 2: the sign-in in the browser: the prompt, the wait,
                    // and no sign-in client.
                    ColumnLayout {
                        objectName: "signInPage"
                        spacing: ww.px(14)
                        Txt {
                            objectName: "signInText"
                            text: !ww.wizard ? ""
                                  : ww.page === AccountWizard.SignInUnavailable ? ww.wizard.signInUnavailableText
                                  : ww.page === AccountWizard.SignInWaiting ? qsTr("Finish signing in there; this page continues by itself.")
                                  : ww.wizard.signInText
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        ColumnLayout {
                            visible: ww.wizard !== null && ww.wizard.servicesShown && !ww.wizard.servicesOnResults
                            Layout.fillWidth: true
                            spacing: ww.px(4)
                            Heading { text: ww.wizard ? ww.wizard.servicesTitle : "" }
                            Repeater {
                                model: ww.wizard ? ww.wizard.services : []
                                delegate: RowLayout {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: ww.px(8)
                                    // The mouse's look: a switch that shows
                                    // the state (Services… changes it).
                                    ToggleSwitch {
                                        objectName: "serviceSwitch"
                                        visible: actionStyle.icons
                                        checked: parent.modelData.on
                                        clickable: false
                                    }
                                    Txt {
                                        text: (actionStyle.icons ? "" : parent.modelData.on ? "[x] " : "[ ] ") + parent.modelData.title
                                        color: theme.foreground
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                            Txt {
                                visible: text !== ""
                                text: ww.wizard ? ww.wizard.servicesNote : ""
                                color: look.dim
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }

                    // 3: the server settings.
                    ColumnLayout {
                        objectName: "serversPage"
                        spacing: ww.px(12)
                        FormField {
                            id: accountName
                            objectName: "accountName"
                            Layout.fillWidth: true
                            title: qsTr("Account Name")
                            text: ww.wizard ? ww.wizard.accountName : ""
                            onEdited: function (t) { ww.wizard.accountName = t }
                        }
                        WizardServer {
                            id: imapRows
                            Layout.fillWidth: true
                            prefix: "imap"
                            heading: qsTr("Incoming Mail (IMAP)")
                            endpoint: ww.wizard ? ww.wizard.imap : null
                            choices: ww.securityChoices
                        }
                        WizardServer {
                            Layout.fillWidth: true
                            prefix: "smtp"
                            heading: qsTr("Outgoing Mail (SMTP)")
                            endpoint: ww.wizard ? ww.wizard.smtp : null
                            choices: ww.securityChoices
                        }
                    }

                    // 4: the test and its results.
                    ColumnLayout {
                        objectName: "resultsPage"
                        spacing: ww.px(14)
                        Txt {
                            visible: ww.page === AccountWizard.Testing
                            text: qsTr("This can take a moment.")
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: ww.page === AccountWizard.Results && text !== ""
                            objectName: "resultsDescription"
                            text: ww.wizard ? ww.wizard.resultsDescription : ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        WizardResult {
                            visible: ww.page === AccountWizard.Results && text !== ""
                            objectName: "imapResult"
                            title: qsTr("Incoming (IMAP)")
                            icon: ww.wizard ? ww.wizard.imap.resultIcon : ""
                            text: ww.wizard ? ww.wizard.imap.resultText : ""
                        }
                        WizardResult {
                            visible: ww.page === AccountWizard.Results && text !== ""
                            objectName: "smtpResult"
                            title: qsTr("Outgoing (SMTP)")
                            icon: ww.wizard ? ww.wizard.smtp.resultIcon : ""
                            text: ww.wizard ? ww.wizard.smtp.resultText : ""
                        }
                        WizardResult {
                            visible: ww.page === AccountWizard.Results && ww.wizard !== null && ww.wizard.graphResultShown
                            title: qsTr("Microsoft 365")
                            icon: ww.wizard ? ww.wizard.graphResultIcon : ""
                            text: ww.wizard ? ww.wizard.graphResultText : ""
                        }
                        ColumnLayout {
                            visible: ww.page === AccountWizard.Results && ww.wizard !== null && ww.wizard.servicesShown
                                     && ww.wizard.servicesOnResults
                            Layout.fillWidth: true
                            spacing: ww.px(4)
                            Heading { text: ww.wizard ? ww.wizard.servicesTitle : "" }
                            Repeater {
                                model: ww.wizard ? ww.wizard.services : []
                                delegate: RowLayout {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: ww.px(8)
                                    // The mouse's look: a switch that shows
                                    // the state (Services… changes it).
                                    ToggleSwitch {
                                        objectName: "serviceSwitch"
                                        visible: actionStyle.icons
                                        checked: parent.modelData.on
                                        clickable: false
                                    }
                                    Txt {
                                        text: (actionStyle.icons ? "" : parent.modelData.on ? "[x] " : "[ ] ") + parent.modelData.title
                                        color: theme.foreground
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }
                    }
                }
            }

            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            // What the keys do on this page.
            Flow {
                objectName: "wizardKeys"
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
                Layout.maximumWidth: parent.width - ww.px(48)
                Layout.leftMargin: ww.px(24)
                Layout.rightMargin: ww.px(24)
                Layout.topMargin: ww.px(10)
                Layout.bottomMargin: ww.px(12)
                spacing: ww.px(22)

                KeyHint {
                    button: true
                    primary: true
                    action: "wizardNext"
                    objectName: "nextHint"
                    visible: label !== ""
                    keys: ww.host.keyOf("wizardNext")
                    label: ww.nextLabel()
                    enabled_: !ww.busy
                    onActivated: ww.host.goOn()
                }
                KeyHint {
                    button: true
                    action: "wizardAddAnyway"
                    visible: ww.wizard !== null && ww.page === AccountWizard.Results && ww.wizard.addAnywayShown
                    keys: ww.host.keyOf("wizardAddAnyway")
                    label: ww.wizard ? translator.plain(ww.wizard.addAnywayLabel) : ""
                    onActivated: ww.wizard.add()
                }
                // After a refused sign-in (Omarchy's own): back to the
                // password, the servers and a trusted certificate kept.
                KeyHint {
                    button: true
                    primary: true
                    action: "wizardNext"
                    objectName: "changePasswordHint"
                    visible: ww.wizard !== null && ww.page === AccountWizard.Results && ww.wizard.changePasswordShown
                    keys: ww.host.keyOf("wizardNext")
                    label: ww.wizard ? translator.plain(ww.wizard.changePasswordLabel) : ""
                    onActivated: ww.wizard.changePassword()
                }
                KeyHint {
                    button: true
                    action: "wizardEdit"
                    objectName: "editHint"
                    visible: ww.wizard !== null && ww.page === AccountWizard.Results && ww.wizard.editShown
                    keys: ww.host.keyOf("wizardEdit")
                    label: ww.wizard ? translator.plain(ww.wizard.editLabel) : ""
                    onActivated: ww.wizard.edit()
                }
                KeyHint {
                    button: true
                    action: "wizardTrust"
                    objectName: "trustHint"
                    visible: ww.wizard !== null && ww.page === AccountWizard.Results
                             && (ww.wizard.imap.trustOffered || ww.wizard.smtp.trustOffered)
                    keys: ww.host.keyOf("wizardTrust")
                    label: translator.plain(qsTr("_Trust Certificate…"))
                    onActivated: ww.host.trustRefused()
                }
                KeyHint {
                    button: true
                    action: "wizardForget"
                    visible: ww.wizard !== null && ww.page === AccountWizard.Servers
                             && (ww.wizard.imap.pinVisible || ww.wizard.smtp.pinVisible)
                    keys: ww.host.keyOf("wizardForget")
                    label: translator.plain(qsTr("_Forget"))
                    onActivated: ww.host.forgetPinned()
                }
                KeyHint {
                    button: true
                    action: "wizardLinked"
                    objectName: "linkedHint"
                    visible: ww.wizard !== null && ww.page === AccountWizard.Identity && ww.wizard.linkedAccounts.length > 0
                    keys: ww.host.keyOf("wizardLinked")
                    label: qsTr("Signed In on This Computer")
                    onActivated: ww.pickLinked()
                }
                KeyHint {
                    button: true
                    action: "wizardOpen"
                    visible: ww.wizard !== null && ww.page === AccountWizard.OnlineAccounts && ww.host.onlineAccountsAvailable
                    keys: ww.host.keyOf("wizardOpen")
                    label: qsTr("Open Online Accounts")
                    onActivated: ww.host.openOutside()
                }
                KeyHint {
                    button: true
                    action: "wizardOpen"
                    visible: ww.wizard !== null && ww.page === AccountWizard.SignInWaiting
                    keys: ww.host.keyOf("wizardOpen")
                    label: qsTr("Open the Browser Again")
                    onActivated: ww.host.openOutside()
                }
                KeyHint {
                    button: true
                    action: "wizardOther"
                    objectName: "otherWayHint"
                    visible: label !== ""
                    keys: ww.host.keyOf("wizardOther")
                    label: !ww.wizard ? ""
                           : ww.page === AccountWizard.OnlineAccounts && ww.wizard.browserInsteadOffered ? qsTr("Use the Browser Instead")
                           : ww.page === AccountWizard.SignIn && ww.wizard.appPasswordOffered ? qsTr("Use an App Password Instead")
                           : ""
                    onActivated: ww.host.otherWay()
                }
                KeyHint {
                    button: true
                    action: "wizardServices"
                    visible: ww.wizard !== null && ww.wizard.servicesShown
                             && (ww.page === AccountWizard.SignIn || ww.page === AccountWizard.Results)
                    keys: ww.host.keyOf("wizardServices")
                    label: ww.wizard ? ww.wizard.servicesTitle : ""
                    onActivated: ww.pickServices()
                }
                KeyHint {
                    button: true
                    // Back a page, or what Esc does where there is none:
                    // Cancel the wait for the browser, Close the window.
                    action: ww.wizard && ww.wizard.canGoBack ? "wizardBack"
                          : ww.wizard && ww.page === AccountWizard.SignInWaiting ? "cancel" : "close"
                    objectName: "backHint"
                    keys: ww.host.keyOf("wizardBack")
                    label: ww.backLabel()
                    onActivated: ww.goBack()
                }
                KeyHint {
                    action: "wizardHelp"
                    keys: ww.host.keyOf("wizardHelp")
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Shortcuts")
                    onActivated: help.open = true
                }
            }
        }

        // The question of "Trust Certificate…": what the certificate says,
        // its fingerprint in a font where every character can be told apart.
        Item {
            id: trust
            anchors.fill: parent
            visible: ww.trustOpen
            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onClicked: ww.wizard.cancelTrust()
                    onWheel: function (wheel) { wheel.accepted = true }
                }
            }
            Rectangle {
                objectName: "trustQuestion"
                anchors.centerIn: parent
                width: Math.min(parent.width - ww.px(40), ww.px(560))
                height: Math.min(parent.height - ww.px(40), trustColumn.implicitHeight + ww.px(44))
                radius: theme.radius
                color: look.raised
                border.width: 1
                border.color: look.line
                clip: true
                MouseArea { anchors.fill: parent }
                ColumnLayout {
                    id: trustColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: ww.px(22)
                    spacing: ww.px(10)
                    Txt {
                        objectName: "trustHeading"
                        text: ww.wizard ? ww.wizard.trustHeading : ""
                        color: look.bright
                        font.bold: true
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: text !== ""
                        objectName: "trustBody"
                        text: ww.wizard ? ww.wizard.trustBody : ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: ww.trustOpen ? ww.wizard.trustDetails : []
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: ww.px(2)
                            Txt {
                                text: modelData.label
                                color: modelData.value === "" ? theme.foreground : look.dim
                                font.pixelSize: modelData.value === "" ? ww.px(13) : ww.px(11)
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Txt {
                                visible: modelData.value !== ""
                                objectName: modelData.monospace ? "trustFingerprint" : ""
                                text: modelData.value
                                color: look.bright
                                font.family: "monospace"
                                // A fingerprint breaks between its groups.
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.topMargin: ww.px(6)
                        spacing: ww.px(24)
                        layoutDirection: Qt.RightToLeft
                        KeyHint {
                            button: true
                            primary: true
                            action: "wizardTrustConfirm"
                            objectName: "trustConfirm"
                            keys: ww.host.keyOf("wizardTrustConfirm")
                            label: ww.wizard ? translator.plain(ww.wizard.trustConfirmLabel) : ""
                            onActivated: ww.wizard.trustCertificate()
                        }
                        KeyHint {
                            button: true
                            action: "cancel"
                            keys: "Esc"
                            label: translator.plain(qsTr("_Cancel"))
                            onActivated: ww.wizard.cancelTrust()
                        }
                    }
                }
            }
        }

        Toast {
            source: ww.host
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: ww.px(56)
        }
        Picker {
            id: picker
            anchors.fill: parent
            onPicked: function (purpose, id) { ww.picked(purpose, id) }
        }
        HelpSheet {
            id: help
            anchors.fill: parent
            sections: help.open ? ww.host.helpSections() : []
        }
    }

    function pageIndex() {
        switch (ww.page) {
        case AccountWizard.OnlineAccounts: return 1
        case AccountWizard.SignIn:
        case AccountWizard.SignInWaiting:
        case AccountWizard.SignInUnavailable: return 2
        case AccountWizard.Servers: return 3
        case AccountWizard.Testing:
        case AccountWizard.Results: return 4
        default: return 0
        }
    }
    function pageTitle() {
        if (!ww.wizard)
            return ""
        switch (ww.page) {
        case AccountWizard.OnlineAccounts: return qsTr("Sign In Through GNOME Settings")
        case AccountWizard.SignIn: return qsTr("Sign In Through Your Browser")
        case AccountWizard.SignInWaiting: return qsTr("Waiting for the sign-in in your browser…")
        case AccountWizard.SignInUnavailable: return qsTr("No Sign-In Client Configured")
        case AccountWizard.Servers: return qsTr("Server Settings")
        case AccountWizard.Testing: return ww.wizard.progressTitle
        case AccountWizard.Results: return ww.wizard.resultsTitle
        default: return translator.plain(ww.wizard.title)
        }
    }
    // The page's main action, which Enter does.
    function nextLabel() {
        if (!ww.wizard)
            return ""
        switch (ww.page) {
        case AccountWizard.Identity:
        case AccountWizard.Discovering: return translator.plain(ww.wizard.nextLabel)
        case AccountWizard.OnlineAccounts: return qsTr("Check Again")
        case AccountWizard.SignIn: return translator.plain(ww.wizard.signInLabel)
        case AccountWizard.SignInUnavailable: return ww.wizard.appPasswordOffered ? qsTr("Use an App Password Instead") : ""
        case AccountWizard.Servers: return translator.plain(qsTr("_Test Connection"))
        case AccountWizard.Results:
            return ww.wizard.addShown ? translator.plain(ww.wizard.addLabel)
                 : ww.wizard.retryShown ? translator.plain(qsTr("_Retry")) : ""
        default: return ""
        }
    }
    function backLabel() {
        if (ww.wizard && ww.page === AccountWizard.SignInWaiting && !ww.wizard.canGoBack)
            return translator.plain(qsTr("_Cancel"))
        if (ww.wizard && ww.wizard.canGoBack)
            // Omarchy catalog (omarchy/po)
            return qsTr("Back")
        return qsTr("Close")
    }
}
