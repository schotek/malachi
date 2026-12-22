// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Add Web Storage / Edit Web Storage (docs/plans/web-storage.md §2.2):
// made while `webStorage.state` is open and drawn from it only
// (app/storagebridge.h has its contract); every rule is the GTK client's
// storagectl.Controller behind the bridge. In the idiom of the CalDAV
// sheet (CalDAVWizardWindow.qml): one surface, the actions are keys shown
// at the bottom. Three pages, as the state's `page` says:
//
// - server: the address; Enter detects the server;
// - signIn: Sign In with Browser (and the line while the browser is
//   waiting, with Cancel), or the user name and app password; the
//   account's name; Enter continues;
// - folder: the path as parts (each opens its folder), Up, the folders
//   (↑ ↓ choose, Enter opens, Backspace goes up), Create the Folder
//   “Malachi Mail”, New Folder… (Ctrl+N: a field and Create), the note
//   about the folder, Use This Folder (Save when editing; Ctrl+Enter, or
//   Enter outside the list), Sign In Again when editing.
//
// Escape closes the new folder's field, then the window; Ctrl+← goes
// back a page. A certificate the server's was refused for is asked about
// over the window as on the CalDAV sheet: Enter and Escape cancel it,
// Ctrl+Enter trusts it. The password is never in the state: it is sent as
// typed and stays in its field.
//
// What the server sends (folder names, the product, the certificate, its
// errors) is drawn as plain text.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: sw
    objectName: "storageWizardWindow"
    // A window of its own (see CalDAVWizardWindow.qml): the main window's
    // Shortcuts would take these keys away from a transient child.
    transientParent: null
    readonly property var st: webStorage.state
    readonly property var texts: st.texts || ({})
    readonly property var trust: st.trust || null
    readonly property bool trustOpen: sw.trust !== null
    readonly property string page: st.page || "server"
    readonly property bool busy: !!st.busy
    readonly property var folders: st.folders || []
    // The new folder's field is open.
    property bool creating: false
    readonly property var keyNames: ({ trust: "Ctrl+T", trustConfirm: "Ctrl+Enter", use: "Ctrl+Enter",
                                       newFolder: "Ctrl+N", back: "Ctrl+←" })

    width: px(560)
    height: px(600)
    minimumWidth: px(420)
    minimumHeight: px(440)
    visible: true
    title: st.title || ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }
    function act(name, args) { return webStorage.action(name, args || {}) }

    // The window's close button is Cancel.
    onClosing: function (close) {
        close.accepted = false
        sw.act("close")
    }

    // --- what the host calls -------------------------------------------------

    function bringUp() {
        sw.show()
        sw.raise()
        sw.requestActivate()
    }

    Component.onCompleted: {
        bringUp()
        sw.takeFirst()
    }

    // The keyboard goes to the first thing of a page as it shows.
    onPageChanged: {
        sw.creating = false
        Qt.callLater(sw.takeFirst)
    }
    function takeFirst() {
        if (sw.page === "server")
            serverField.take()
        else if (sw.page === "signIn")
            (sw.st.manual ? usernameField : nameField).take()
        else
            folderList.forceActiveFocus()
    }

    function sendCredentials() {
        sw.act("credentials", { username: usernameField.field.text, password: passwordField.field.text })
    }
    function openNewFolder() {
        if (sw.page !== "folder" || sw.busy)
            return
        sw.creating = true
        Qt.callLater(function () { newFolderField.take() })
    }
    function closeNewFolder() {
        sw.creating = false
        sw.act("newFolderName", { text: "" })
        folderList.forceActiveFocus()
    }
    function createFolder() {
        if (sw.act("createFolder"))
            sw.creating = false
    }
    function pressEnter() {
        if (sw.trustOpen)
            sw.act("trustCancel") // the question's default
        else if (sw.creating)
            sw.createFolder()
        else
            sw.act("next")
    }
    function pressEscape() {
        if (sw.trustOpen)
            sw.act("trustCancel")
        else if (sw.creating)
            sw.closeNewFolder()
        else
            sw.act("close")
    }

    // --- the keys --------------------------------------------------------------
    Item {
        anchors.fill: parent

        Keys.onPressed: function (event) {
            const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
            const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter
            if (event.key === Qt.Key_Escape) {
                sw.pressEscape()
            } else if (enter && ctrl && sw.trustOpen) {
                sw.act("trustConfirm")
            } else if (enter && ctrl && sw.page === "folder") {
                sw.act("useFolder")
            } else if (enter && !ctrl) {
                sw.pressEnter()
            } else if (ctrl && event.key === Qt.Key_T && !sw.trustOpen && !!sw.st.offersTrust) {
                sw.act("trust")
            } else if (ctrl && event.key === Qt.Key_N && !sw.trustOpen) {
                sw.openNewFolder()
            } else if (ctrl && event.key === Qt.Key_Left && !sw.trustOpen && !!sw.st.canGoBack) {
                sw.act("back")
            } else {
                return
            }
            event.accepted = true
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The page's title, what it speaks to, and the progress of a
            // call.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: sw.px(24)
                Layout.rightMargin: sw.px(24)
                Layout.topMargin: sw.px(18)
                Layout.bottomMargin: sw.px(12)
                spacing: sw.px(6)
                Txt {
                    objectName: "storageTitle"
                    text: sw.st.pageTitle || sw.st.title || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: sw.px(15)
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                // The server found (sign-in and folder pages).
                Txt {
                    visible: sw.page !== "server" && text !== ""
                    objectName: "storageServer"
                    text: [sw.st.host || "", sw.st.product || ""].filter(s => s !== "").join(" · ")
                    color: look.dim
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                RowLayout {
                    visible: sw.busy || (sw.st.progress || "") !== ""
                    Layout.fillWidth: true
                    spacing: sw.px(8)
                    BusyIndicator {
                        running: sw.busy
                        visible: sw.busy
                        Layout.preferredWidth: sw.px(18)
                        Layout.preferredHeight: sw.px(18)
                    }
                    Txt {
                        objectName: "storageProgress"
                        text: sw.st.progress || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
            }
            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

            Flickable {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: column.implicitHeight + sw.px(36)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                ColumnLayout {
                    id: column
                    x: sw.px(24)
                    y: sw.px(18)
                    width: scroller.width - sw.px(48)
                    spacing: sw.px(12)

                    // The error card.
                    Rectangle {
                        objectName: "storageErrorCard"
                        visible: (sw.st.error || "") !== ""
                        Layout.fillWidth: true
                        implicitHeight: errorColumn.implicitHeight + sw.px(20)
                        radius: theme.radius
                        color: "transparent"
                        border.width: 1
                        border.color: look.danger
                        ColumnLayout {
                            id: errorColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: sw.px(10)
                            spacing: sw.px(6)
                            Txt {
                                objectName: "storageError"
                                text: sw.st.error || ""
                                color: look.danger
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            KeyHint {
                                button: true
                                action: "wizardTrust"
                                objectName: "storageTrust"
                                visible: !!sw.st.offersTrust
                                keys: sw.keyNames.trust
                                label: translator.plain(sw.texts.trust || "")
                                onActivated: sw.act("trust")
                            }
                        }
                    }
                    Txt {
                        visible: !!sw.st.pinned && (sw.texts.pinned || "") !== ""
                        text: sw.texts.pinned || ""
                        color: look.dim
                        font.pixelSize: sw.px(11)
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }

                    // --- the server page ---
                    ColumnLayout {
                        visible: sw.page === "server"
                        Layout.fillWidth: true
                        spacing: sw.px(8)
                        FormField {
                            id: serverField
                            objectName: "storageServerField"
                            Layout.fillWidth: true
                            title: translator.plain(sw.texts.serverLabel || "")
                            placeholder: sw.texts.serverPlaceholder || ""
                            text: sw.st.server || ""
                            error: sw.st.errorField === "server" || (sw.st.serverProblem || "") !== ""
                            locked: sw.busy
                            onEdited: function (text) { sw.act("server", { text: text }) }
                        }
                        Txt {
                            visible: text !== ""
                            objectName: "storageServerProblem"
                            text: sw.st.serverProblem || ""
                            color: look.danger
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: text !== ""
                            text: sw.texts.serverHint || ""
                            color: look.dim
                            font.pixelSize: sw.px(11)
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }

                    // --- the sign-in page ---
                    ColumnLayout {
                        visible: sw.page === "signIn"
                        Layout.fillWidth: true
                        spacing: sw.px(10)

                        // Sign in with the browser (Nextcloud's login flow).
                        ColumnLayout {
                            visible: !!sw.st.loginFlow && !sw.st.manual
                            Layout.fillWidth: true
                            spacing: sw.px(8)
                            Txt {
                                visible: text !== ""
                                text: sw.texts.signInHint || ""
                                color: theme.foreground
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            KeyHint {
                                button: true
                                primary: true
                                action: "wizardOpen"
                                objectName: "storageSignInWithBrowser"
                                visible: !sw.st.waiting
                                keys: "Enter"
                                label: translator.plain(sw.texts.signInWithBrowser || "")
                                enabled_: !!sw.st.browserSignIn && !sw.busy
                                onActivated: sw.act("signInWithBrowser")
                            }
                            // The browser is waiting for the user.
                            RowLayout {
                                objectName: "storageWaiting"
                                visible: !!sw.st.waiting
                                Layout.fillWidth: true
                                spacing: sw.px(10)
                                BusyIndicator {
                                    running: !!sw.st.waiting
                                    Layout.preferredWidth: sw.px(18)
                                    Layout.preferredHeight: sw.px(18)
                                }
                                Txt {
                                    text: sw.st.progress || ""
                                    color: look.dim
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                                KeyHint {
                                    button: true
                                    action: "cancel"
                                    objectName: "storageCancelSignIn"
                                    label: translator.plain(sw.texts.cancel || "")
                                    onActivated: sw.act("cancelSignIn")
                                }
                            }
                        }
                        Txt {
                            visible: text !== "" && !sw.st.waiting
                            objectName: "storageSignedInAs"
                            text: sw.st.signedInAs || ""
                            color: look.dim
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }

                        // The user name and app password.
                        ColumnLayout {
                            visible: !!sw.st.manual
                            Layout.fillWidth: true
                            spacing: sw.px(8)
                            Txt {
                                visible: !!sw.st.loginFlow && text !== ""
                                text: sw.texts.appPasswordHint || ""
                                color: theme.foreground
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            FormField {
                                id: usernameField
                                objectName: "storageUsername"
                                Layout.fillWidth: true
                                title: translator.plain(sw.texts.usernameLabel || "")
                                text: sw.st.username || ""
                                error: sw.st.errorField === "username"
                                locked: sw.busy
                                onEdited: sw.sendCredentials()
                            }
                            FormField {
                                id: passwordField
                                objectName: "storagePassword"
                                Layout.fillWidth: true
                                title: translator.plain(sw.st.passwordLabel || "")
                                placeholder: sw.st.passwordPlaceholder || ""
                                password: true
                                error: sw.st.errorField === "password"
                                locked: sw.busy
                                onEdited: sw.sendCredentials()
                            }
                        }
                        // Browser or app password, where the server has both.
                        KeyHint {
                            button: true
                            action: "wizardOther"
                            objectName: "storageManual"
                            visible: !!sw.st.loginFlow && !sw.st.waiting
                            label: translator.plain((sw.st.manual ? sw.texts.useBrowser : sw.texts.useAppPassword) || "")
                            enabled_: !sw.busy
                            onActivated: sw.act("manual", { on: !sw.st.manual })
                        }
                        FormField {
                            id: nameField
                            objectName: "storageName"
                            Layout.fillWidth: true
                            title: translator.plain(sw.texts.nameLabel || "")
                            placeholder: sw.st.namePlaceholder || ""
                            text: sw.st.name || ""
                            locked: sw.busy
                            onEdited: function (text) { sw.act("name", { text: text }) }
                        }
                    }

                    // --- the folder page ---
                    ColumnLayout {
                        visible: sw.page === "folder"
                        Layout.fillWidth: true
                        spacing: sw.px(8)

                        // The path: each part opens its folder.
                        Flow {
                            objectName: "storageCrumbs"
                            Layout.fillWidth: true
                            spacing: sw.px(4)
                            Repeater {
                                model: sw.st.crumbs || []
                                delegate: Row {
                                    required property var modelData
                                    required property int index
                                    spacing: sw.px(4)
                                    Txt {
                                        visible: index > 0
                                        text: "/"
                                        color: look.dim
                                    }
                                    Txt {
                                        objectName: "storageCrumb" + index
                                        text: modelData.name || ""
                                        color: modelData.path === (sw.st.path || "") ? look.bright : theme.accent
                                        font.bold: modelData.path === (sw.st.path || "")
                                        MouseArea {
                                            anchors.fill: parent
                                            enabled: !sw.busy && modelData.path !== (sw.st.path || "")
                                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                            onClicked: sw.act("openFolder", { path: modelData.path })
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: sw.px(16)
                            KeyHint {
                                button: true
                                action: "back"
                                objectName: "storageUp"
                                keys: "Backspace"
                                label: translator.plain(sw.texts.up || "")
                                enabled_: !!sw.st.canUp && !sw.busy
                                onActivated: sw.act("up")
                            }
                            KeyHint {
                                button: true
                                action: "wizardAddAnyway"
                                objectName: "storageNewFolder"
                                keys: sw.keyNames.newFolder
                                label: translator.plain(sw.texts.newFolder || "")
                                enabled_: !sw.busy
                                onActivated: sw.openNewFolder()
                            }
                            Item { Layout.fillWidth: true }
                        }

                        // New Folder…: its name and Create.
                        ColumnLayout {
                            visible: sw.creating
                            Layout.fillWidth: true
                            spacing: sw.px(6)
                            FormField {
                                id: newFolderField
                                objectName: "storageNewFolderName"
                                Layout.fillWidth: true
                                title: translator.plain(sw.texts.newFolderName || "")
                                text: sw.st.newFolderName || ""
                                error: sw.st.errorField === "newFolder" || (sw.st.newFolderProblem || "") !== ""
                                locked: sw.busy
                                onEdited: function (text) { sw.act("newFolderName", { text: text }) }
                            }
                            Txt {
                                visible: text !== ""
                                text: sw.st.newFolderProblem || ""
                                color: look.danger
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: sw.px(16)
                                KeyHint {
                                    button: true
                                    primary: true
                                    action: "wizardAddAnyway"
                                    objectName: "storageCreate"
                                    keys: "Enter"
                                    label: translator.plain(sw.texts.create || "")
                                    enabled_: !!sw.st.canCreateFolder
                                    onActivated: sw.createFolder()
                                }
                                KeyHint {
                                    button: true
                                    action: "cancel"
                                    keys: "Esc"
                                    label: translator.plain(sw.texts.cancel || "")
                                    onActivated: sw.closeNewFolder()
                                }
                            }
                        }

                        // The folders in this one: ↑ ↓ choose, Enter opens,
                        // Backspace goes up.
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: sw.px(200)
                            radius: theme.radius
                            color: "transparent"
                            border.width: folderList.activeFocus ? 2 : 1
                            border.color: folderList.activeFocus ? theme.accent : look.line
                            ListView {
                                id: folderList
                                objectName: "storageFolders"
                                anchors.fill: parent
                                anchors.margins: sw.px(4)
                                clip: true
                                focus: true
                                activeFocusOnTab: true
                                keyNavigationEnabled: true
                                boundsBehavior: Flickable.StopAtBounds
                                model: sw.folders.length
                                currentIndex: 0
                                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                                // A new listing starts at its first folder.
                                property string listedPath: sw.st.path || ""
                                onListedPathChanged: currentIndex = 0
                                Keys.onPressed: function (event) {
                                    const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                                    if (event.modifiers !== Qt.NoModifier && event.modifiers !== Qt.KeypadModifier)
                                        return
                                    if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                                        const next = currentIndex + (event.key === Qt.Key_Down ? 1 : -1)
                                        if (next >= 0 && next < sw.folders.length)
                                            currentIndex = next
                                        event.accepted = true
                                    } else if (enter && currentIndex >= 0 && currentIndex < sw.folders.length && !sw.busy) {
                                        sw.act("openFolder", { path: sw.folders[currentIndex].path })
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Backspace) {
                                        sw.act("up")
                                        event.accepted = true
                                    }
                                }
                                delegate: Rectangle {
                                    required property int index
                                    readonly property var entry: index < sw.folders.length ? sw.folders[index] : ({})
                                    objectName: "storageFolder" + index
                                    width: ListView.view.width
                                    height: sw.px(28)
                                    radius: theme.radius
                                    color: ListView.isCurrentItem && folderList.activeFocus ? look.selection : "transparent"
                                    Txt {
                                        anchors.fill: parent
                                        anchors.leftMargin: sw.px(8)
                                        anchors.rightMargin: sw.px(8)
                                        verticalAlignment: Text.AlignVCenter
                                        text: "▸ " + (entry.name || "")
                                        color: look.bright
                                        elide: Text.ElideMiddle
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: !sw.busy
                                        onClicked: {
                                            folderList.currentIndex = index
                                            folderList.forceActiveFocus()
                                        }
                                        onDoubleClicked: sw.act("openFolder", { path: entry.path })
                                    }
                                }
                                // No subfolders, or still listing.
                                Txt {
                                    anchors.centerIn: parent
                                    visible: sw.folders.length === 0 && text !== ""
                                    text: sw.st.listed ? (sw.st.empty || "") : ""
                                    color: look.dim
                                }
                            }
                        }
                        Txt {
                            visible: text !== ""
                            text: sw.st.truncated || ""
                            color: look.dim
                            font.pixelSize: sw.px(11)
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        // Create the Folder “Malachi Mail”.
                        KeyHint {
                            button: true
                            action: "wizardAddAnyway"
                            objectName: "storageCreateSuggested"
                            visible: (sw.st.suggest || "") !== ""
                            label: translator.plain(sw.st.suggest || "")
                            enabled_: !sw.busy
                            onActivated: sw.act("createSuggested")
                        }
                        Txt {
                            visible: text !== ""
                            objectName: "storageFolderNote"
                            text: sw.st.folderNote || ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        KeyHint {
                            button: true
                            action: "wizardEdit"
                            objectName: "storageSignInAgain"
                            visible: !!sw.st.canSignInAgain
                            label: translator.plain(sw.texts.signInAgain || "")
                            enabled_: !sw.busy
                            onActivated: sw.act("signInAgain")
                        }
                    }
                }
            }

            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            // What the keys do: the page's primary action, Back, Cancel.
            Flow {
                objectName: "storageKeys"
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
                Layout.maximumWidth: parent.width - sw.px(48)
                Layout.leftMargin: sw.px(24)
                Layout.rightMargin: sw.px(24)
                Layout.topMargin: sw.px(10)
                Layout.bottomMargin: sw.px(12)
                spacing: sw.px(22)

                KeyHint {
                    button: true
                    action: "wizardBack"
                    objectName: "storageBack"
                    visible: !!sw.st.canGoBack
                    keys: sw.keyNames.back
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Back")
                    onActivated: sw.act("back")
                }
                KeyHint {
                    button: true
                    primary: true
                    action: "wizardNext"
                    objectName: "storageNext"
                    visible: sw.page !== "folder"
                    keys: "Enter"
                    label: translator.plain((sw.page === "server" ? sw.texts.next : sw.texts["continue"]) || "")
                    enabled_: !sw.busy && (sw.page === "server" ? !!sw.st.canDetect : !!sw.st.canContinue)
                    onActivated: sw.act("next")
                }
                KeyHint {
                    button: true
                    primary: true
                    action: "wizardNext"
                    objectName: "storageUse"
                    visible: sw.page === "folder"
                    keys: sw.keyNames.use
                    label: translator.plain(sw.st.useLabel || "")
                    enabled_: !!sw.st.canUseFolder
                    onActivated: sw.act("useFolder")
                }
                KeyHint {
                    action: "nextField"
                    visible: !actionStyle.icons
                    keys: "Tab"
                    // Omarchy catalog (omarchy/po)
                    label: qsTr("Next field")
                    clickable: false
                }
                KeyHint {
                    button: true
                    action: "close"
                    objectName: "storageCancel"
                    keys: "Esc"
                    label: translator.plain(sw.texts.cancel || "")
                    onActivated: sw.act("close")
                }
            }
        }

        // Trust This Certificate? (the CalDAV sheet's question).
        Item {
            anchors.fill: parent
            visible: sw.trustOpen
            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onClicked: sw.act("trustCancel")
                    onWheel: function (wheel) { wheel.accepted = true }
                }
            }
            Rectangle {
                objectName: "storageTrustQuestion"
                anchors.centerIn: parent
                width: Math.min(parent.width - sw.px(40), sw.px(560))
                height: Math.min(parent.height - sw.px(40), trustColumn.implicitHeight + sw.px(44))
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
                    anchors.margins: sw.px(22)
                    spacing: sw.px(10)
                    Txt {
                        objectName: "storageTrustHeading"
                        text: sw.trust ? sw.trust.heading || "" : ""
                        color: look.bright
                        font.bold: true
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: text !== ""
                        text: sw.trust ? sw.trust.body || "" : ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: sw.trust ? sw.trust.details || [] : []
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: sw.px(2)
                            Txt {
                                text: modelData.label || ""
                                color: look.dim
                                font.pixelSize: sw.px(11)
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Txt {
                                visible: text !== ""
                                objectName: modelData.monospace ? "storageTrustFingerprint" : ""
                                text: modelData.value || ""
                                color: look.bright
                                font.family: "monospace"
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                    Txt {
                        visible: text !== ""
                        text: sw.trust ? sw.trust.selfSigned || "" : ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.topMargin: sw.px(6)
                        spacing: sw.px(24)
                        layoutDirection: Qt.RightToLeft
                        KeyHint {
                            button: true
                            destructive: true
                            action: "wizardTrustConfirm"
                            objectName: "storageTrustConfirm"
                            keys: sw.keyNames.trustConfirm
                            label: sw.trust ? translator.plain(sw.trust.confirm || "") : ""
                            onActivated: sw.act("trustConfirm")
                        }
                        KeyHint {
                            button: true
                            primary: true
                            action: "cancel"
                            keys: "Esc"
                            label: sw.trust ? translator.plain(sw.trust.cancel || "") : ""
                            onActivated: sw.act("trustCancel")
                        }
                    }
                }
            }
        }
    }
}
