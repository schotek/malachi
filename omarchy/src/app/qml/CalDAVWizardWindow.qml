// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Add CalDAV Calendar (GTK calendar_caldav.go, caldav_sheet.blp, 560×560):
// made while `calendar.caldav` is open and drawn from it only
// (app/calendarbridge.h has its contract); every rule is the GTK client's
// CalDAVWizardController behind the bridge. In the idiom of the Jira
// assistant (JiraWizardWindow.qml): one surface, the actions are keys
// shown at the bottom. The four fields send every change (caldavEdit, all
// four each time; the password is never in the state, it stays in its
// field); Enter is caldavReturn (Discover Calendars until the calendars
// are listed, then Add), Escape closes (caldavClose), Tab walks the rows,
// Space switches a found calendar, ← → choose the mail account. A
// certificate the server's was refused for is asked about over the window
// in the look of the mail assistant's question (WizardWindow.qml): Enter
// and Escape cancel it, Ctrl+Enter trusts it.
//
// What the server sends (its calendars' and address books' names, the
// certificate) is drawn as plain text.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: cw
    objectName: "caldavWizardWindow"
    // A window of its own, not the main window's transient child: the main
    // window's Shortcuts (Escape, Return, the letters) also match in its
    // transient windows (Qt 6.8+), and would take these keys away.
    transientParent: null
    readonly property var cd: calendar.caldav
    readonly property var texts: cd.texts || ({})
    readonly property var trust: cd.trust || null
    readonly property bool trustOpen: cw.trust !== null
    readonly property bool listed: !!cd.listed
    readonly property bool editable: !!cd.fieldsEnabled
    // The keys as the hints show them (those of the mail assistant).
    readonly property var keyNames: ({ trust: "Ctrl+T", trustConfirm: "Ctrl+Enter" })

    width: px(560)
    height: px(560)
    minimumWidth: px(420)
    minimumHeight: px(420)
    visible: true
    title: texts.title || ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }

    // The window's close button is Cancel.
    onClosing: function (close) {
        close.accepted = false
        calendar.action("caldavClose")
    }
    // The row with the keyboard stays in sight.
    onActiveFocusItemChanged: cw.reveal(cw.activeFocusItem)

    // --- what the host calls -------------------------------------------------

    function bringUp() {
        cw.show()
        cw.raise()
        cw.requestActivate()
    }

    // --- the fields ------------------------------------------------------------

    // Every change of a field: all four.
    function sendEdit() {
        calendar.action("caldavEdit", {
            name: nameField.field.text,
            server: serverField.field.text,
            username: usernameField.field.text,
            password: passwordField.field.text
        })
    }
    // The name the server gave goes into an empty Account Name only.
    function fillName() {
        if (nameField.field.text === "" && (cd.name || "") !== "")
            nameField.field.text = cd.name
    }
    Connections {
        target: calendar
        function onCaldavChanged() { cw.fillName() }
    }
    Component.onCompleted: {
        nameField.field.text = cd.name || ""
        serverField.field.text = cd.server || ""
        usernameField.field.text = cd.username || ""
        serverField.take()
        bringUp()
    }

    function reveal(item) {
        if (!item || !scroller.contentItem)
            return
        const at = item.mapToItem(scroller.contentItem, 0, 0)
        const margin = cw.px(12)
        if (at.y - margin < scroller.contentY)
            scroller.contentY = Math.max(0, at.y - margin)
        else if (at.y + item.height + margin > scroller.contentY + scroller.height)
            scroller.contentY = Math.min(Math.max(0, scroller.contentHeight - scroller.height),
                                         at.y + item.height + margin - scroller.height)
    }
    function pressEnter() {
        if (cw.trustOpen)
            calendar.action("caldavTrustCancel") // the question's default
        else
            calendar.action("caldavReturn")
    }
    function pressEscape() {
        if (cw.trustOpen)
            calendar.action("caldavTrustCancel")
        else
            calendar.action("caldavClose")
    }
    function mailIndex() {
        const list = cd.mailAccounts || []
        for (let i = 0; i < list.length; ++i) {
            if (list[i].value === (cd.mailAccount || ""))
                return i
        }
        return 0
    }

    // --- the keys --------------------------------------------------------------
    // The keys every field leaves: the window's item takes them (as
    // EventEditorWindow does).
    Item {
        anchors.fill: parent

        Keys.onPressed: function (event) {
            const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
            const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter
            if (event.key === Qt.Key_Escape) {
                cw.pressEscape()
            } else if (enter && ctrl && cw.trustOpen) {
                calendar.action("caldavTrustConfirm")
            } else if (enter && !ctrl) {
                cw.pressEnter()
            } else if (ctrl && event.key === Qt.Key_T && !cw.trustOpen && !!cw.cd.offersTrust) {
                calendar.action("caldavTrust")
            } else {
                return
            }
            event.accepted = true
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The title, what it speaks to, and the progress of a call.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: cw.px(24)
                Layout.rightMargin: cw.px(24)
                Layout.topMargin: cw.px(18)
                Layout.bottomMargin: cw.px(12)
                spacing: cw.px(6)
                Txt {
                    objectName: "caldavTitle"
                    text: cw.texts.title || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: cw.px(15)
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Txt {
                    visible: text !== ""
                    text: cw.texts.subtitle || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    visible: text !== ""
                    objectName: "caldavProgress"
                    text: cw.cd.progress || ""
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
                contentHeight: column.implicitHeight + cw.px(36)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                ColumnLayout {
                    id: column
                    x: cw.px(24)
                    y: cw.px(18)
                    width: scroller.width - cw.px(48)
                    spacing: cw.px(12)

                    FormField {
                        id: nameField
                        objectName: "caldavName"
                        Layout.fillWidth: true
                        title: translator.plain(cw.texts.name || "")
                        locked: !cw.editable
                        onEdited: cw.sendEdit()
                    }
                    FormField {
                        id: serverField
                        objectName: "caldavServer"
                        Layout.fillWidth: true
                        title: translator.plain(cw.texts.server || "")
                        placeholder: cw.texts.serverPlaceholder || ""
                        error: cw.cd.errorField === "server"
                        locked: !cw.editable
                        onEdited: cw.sendEdit()
                    }
                    Txt {
                        visible: cw.cd.errorField === "server" && text !== ""
                        objectName: "caldavServerError"
                        text: cw.cd.error || ""
                        color: look.danger
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    FormField {
                        id: usernameField
                        objectName: "caldavUsername"
                        Layout.fillWidth: true
                        title: translator.plain(cw.texts.username || "")
                        locked: !cw.editable
                        onEdited: cw.sendEdit()
                    }
                    FormField {
                        id: passwordField
                        objectName: "caldavPassword"
                        Layout.fillWidth: true
                        title: translator.plain(cw.texts.password || "")
                        password: true
                        error: cw.cd.errorField === "password"
                        locked: !cw.editable
                        onEdited: cw.sendEdit()
                    }
                    Txt {
                        visible: cw.cd.errorField === "password" && text !== ""
                        objectName: "caldavPasswordError"
                        text: cw.cd.error || ""
                        color: look.danger
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    // The password goes to the keyring.
                    Txt {
                        visible: text !== ""
                        text: cw.texts.passwordNote || ""
                        color: look.dim
                        font.pixelSize: cw.px(11)
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    // The error card, when it is about no field.
                    Txt {
                        visible: text !== "" && cw.cd.errorField !== "server" && cw.cd.errorField !== "password"
                        objectName: "caldavError"
                        text: cw.cd.error || ""
                        color: look.danger
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    // The calendars are at another host (a redirect).
                    Txt {
                        visible: text !== ""
                        text: cw.cd.serverChanged || ""
                        color: look.dim
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    // The certificate, and Trust Certificate… when it was
                    // refused.
                    ColumnLayout {
                        visible: !!cw.cd.showCertificate
                        Layout.fillWidth: true
                        spacing: cw.px(4)
                        Txt {
                            text: cw.texts.certificate || ""
                            color: look.dim
                            font.pixelSize: cw.px(11)
                            Layout.fillWidth: true
                        }
                        Txt {
                            objectName: "caldavCertificate"
                            text: cw.cd.certificate || ""
                            color: theme.foreground
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        KeyHint {
                            button: true
                            action: "wizardTrust"
                            objectName: "caldavTrust"
                            visible: !!cw.cd.offersTrust
                            keys: cw.keyNames.trust
                            label: translator.plain(cw.texts.trust || "")
                            onActivated: calendar.action("caldavTrust")
                        }
                    }
                    // The calendars found, each with its check box.
                    ColumnLayout {
                        objectName: "caldavCalendars"
                        visible: !!cw.cd.showCalendars
                        Layout.fillWidth: true
                        Layout.topMargin: cw.px(6)
                        spacing: cw.px(2)
                        Heading {
                            text: cw.texts.calendars || ""
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: text !== ""
                            text: cw.cd.found || ""
                            color: look.dim
                            font.pixelSize: cw.px(11)
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        // By count: a row keeps the keyboard while the
                        // choice changes.
                        Repeater {
                            model: cw.cd.showCalendars ? (cw.cd.calendars || []).length : 0
                            delegate: CheckRow {
                                required property int index
                                readonly property var entry: index < (cw.cd.calendars || []).length ? cw.cd.calendars[index] : ({})
                                objectName: "caldavCalendar" + index
                                Layout.fillWidth: true
                                title: entry.name || ""
                                detail: entry.note || ""
                                checked: entry.selected === true
                                editable: entry.enabled !== false
                                onToggled: calendar.action("caldavToggle", { href: entry.href, on: !checked })
                            }
                        }
                    }
                    // The server's address books, without check boxes.
                    ColumnLayout {
                        visible: (cw.cd.addressBooks || []).length > 0
                        Layout.fillWidth: true
                        spacing: cw.px(4)
                        Heading {
                            text: cw.texts.addressBooks || ""
                            Layout.fillWidth: true
                        }
                        Repeater {
                            model: cw.cd.addressBooks || []
                            delegate: RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: cw.px(10)
                                Txt {
                                    text: modelData.name || ""
                                    color: theme.foreground
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Txt {
                                    visible: text !== ""
                                    text: modelData.readOnly || ""
                                    color: look.dim
                                }
                            }
                        }
                    }
                    ChoiceField {
                        objectName: "caldavMailAccount"
                        visible: !!cw.cd.showMailAccount
                        enabled: cw.editable
                        Layout.fillWidth: true
                        title: translator.plain(cw.texts.mailAccount || "")
                        choices: (cw.cd.mailAccounts || []).map(m => m.title)
                        index: cw.mailIndex()
                        onChosen: function (i) { calendar.action("caldavMailAccount", { id: cw.cd.mailAccounts[i].value }) }
                    }
                    Txt {
                        visible: text !== ""
                        text: cw.texts.footer || ""
                        color: look.dim
                        font.pixelSize: cw.px(11)
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
            }

            Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
            // What the keys do: Add (or Discover Calendars) and Cancel, as
            // the sheet's header bar has them.
            Flow {
                objectName: "caldavKeys"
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
                Layout.maximumWidth: parent.width - cw.px(48)
                Layout.leftMargin: cw.px(24)
                Layout.rightMargin: cw.px(24)
                Layout.topMargin: cw.px(10)
                Layout.bottomMargin: cw.px(12)
                spacing: cw.px(22)

                KeyHint {
                    button: true
                    primary: true
                    action: "wizardNext"
                    objectName: "caldavAdd"
                    visible: cw.listed
                    keys: "Enter"
                    label: translator.plain(cw.texts.add || "")
                    enabled_: !!cw.cd.canAdd
                    onActivated: calendar.action("caldavAdd")
                }
                KeyHint {
                    button: true
                    primary: !cw.listed
                    action: "wizardNext"
                    objectName: "caldavDiscover"
                    keys: cw.listed ? "" : "Enter"
                    label: translator.plain(cw.texts.discover || "")
                    enabled_: !!cw.cd.canDiscover
                    onActivated: calendar.action("caldavDiscover")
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
                    action: "close"
                    objectName: "caldavCancel"
                    keys: "Esc"
                    label: translator.plain(cw.texts.cancel || "")
                    onActivated: calendar.action("caldavClose")
                }
            }
        }

        // Trust This Certificate? (an Adw.AlertDialog over the sheet): what
        // the certificate says, its fingerprint in a font where every
        // character can be told apart.
        Item {
            anchors.fill: parent
            visible: cw.trustOpen
            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onClicked: calendar.action("caldavTrustCancel")
                    onWheel: function (wheel) { wheel.accepted = true }
                }
            }
            Rectangle {
                objectName: "caldavTrustQuestion"
                anchors.centerIn: parent
                width: Math.min(parent.width - cw.px(40), cw.px(560))
                height: Math.min(parent.height - cw.px(40), trustColumn.implicitHeight + cw.px(44))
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
                    anchors.margins: cw.px(22)
                    spacing: cw.px(10)
                    Txt {
                        objectName: "caldavTrustHeading"
                        text: cw.trust ? cw.trust.heading || "" : ""
                        color: look.bright
                        font.bold: true
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: text !== ""
                        text: cw.trust ? cw.trust.body || "" : ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: cw.trust ? cw.trust.details || [] : []
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: cw.px(2)
                            Txt {
                                text: modelData.label || ""
                                color: look.dim
                                font.pixelSize: cw.px(11)
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Txt {
                                visible: text !== ""
                                objectName: modelData.monospace ? "caldavTrustFingerprint" : ""
                                text: modelData.value || ""
                                color: look.bright
                                font.family: "monospace"
                                // A fingerprint breaks between its groups.
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                    Txt {
                        visible: text !== ""
                        text: cw.trust ? cw.trust.selfSigned || "" : ""
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.topMargin: cw.px(6)
                        spacing: cw.px(24)
                        layoutDirection: Qt.RightToLeft
                        KeyHint {
                            button: true
                            destructive: true
                            action: "wizardTrustConfirm"
                            objectName: "caldavTrustConfirm"
                            keys: cw.keyNames.trustConfirm
                            label: cw.trust ? translator.plain(cw.trust.confirm || "") : ""
                            onActivated: calendar.action("caldavTrustConfirm")
                        }
                        KeyHint {
                            button: true
                            primary: true
                            action: "cancel"
                            keys: "Esc"
                            label: cw.trust ? translator.plain(cw.trust.cancel || "") : ""
                            onActivated: calendar.action("caldavTrustCancel")
                        }
                    }
                }
            }
        }
    }
}
