// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Contacts window (GTK contacts_window.go and contacts_window.blp, with
// contacts_detail.go, contacts_form.go, contacts_photos.go,
// contacts_consent.go and contacts_sync_offer.go): the sidebar of address
// books by account, the list of the book with its search and its banners
// (Allow… of a consent banner, the offer to sync an account's contacts),
// the status line, and the detail of the contact selected, or its form
// (Edit, New Contact). Everything is the Contacts bridge's (`contacts`,
// contactsbridge.h over gobridge/contacts.go and ui/internal/contactsctl):
// the window draws its state and sends each action and each edit back.
// The form's fields are built anew only when `contacts.formKey` changes
// (a row added or removed, another form, Reload after a conflict), so a
// field being typed in keeps the keyboard, and a typed field is filled
// once, as it is made. Every name, address and note is plain text.
//
// Keyboard first (keytable Section::Contacts): j k and the arrows walk the
// contacts (the row under the cursor is the contact shown), J K the
// books, / the search; e edits, Ctrl+Enter is Done, Esc steps back (the
// question, the picker, the sheet, the form, the search, the window).
// In the mouse's look (Toolbar Display at Icons Only) the actions are
// buttons; in the text look their keys stand beside them.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: cw
    required property var host
    readonly property var st: contacts.state || ({})
    readonly property var texts: cw.st.texts || ({})
    readonly property var d: cw.st.detail || ({})
    readonly property var form: cw.st.form || null
    readonly property bool editing: cw.form !== null
    readonly property bool asking: question.open
    readonly property bool overlay: cw.asking || picker.open || help.open
    // A field has the keyboard: the letters are its text.
    readonly property bool typing: mail.takesTyping(cw.activeFocusItem)
    readonly property bool free: !cw.overlay && !cw.typing
    // The banners the keys a, t and n act on: the first of each kind.
    readonly property var consentBanner: cw.firstBanner("consent", true)
    readonly property var offerBanner: cw.firstBanner("offer", false)
    // The field to take the keyboard once the form is built anew ("emails:2"
    // after Add Email; "" the first name field of a new form).
    property string focusAfter: ""

    width: px(1080)
    height: px(720)
    minimumWidth: px(720)
    minimumHeight: px(420)
    title: translator.plain(cw.st.title || "")
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }
    function firstBanner(kind, signIn) {
        const banners = cw.st.banners || []
        for (let i = 0; i < banners.length; ++i)
            if (banners[i].kind === kind && (!signIn || banners[i].signIn === true))
                return banners[i]
        return null
    }
    function marked(key) {
        return cw.form !== null && (cw.form.marked || []).indexOf(key) >= 0
    }

    // --- moving -------------------------------------------------------------------

    // The next contact that way from the one selected (the first with none
    // selected); past the last one the next page loads.
    function stepRow(delta) {
        const rows = cw.st.rows || []
        let at = -1
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].id !== "" && rows[i].id === cw.st.selected)
                at = i
        let i = at < 0 ? (delta > 0 ? -1 : rows.length) : at
        for (;;) {
            i += delta
            if (i < 0)
                return
            if (i >= rows.length) {
                if (cw.st.hasMore === true)
                    contacts.action("loadMore")
                return
            }
            if (rows[i].id !== "") {
                contacts.action("select", { id: rows[i].id })
                list.positionViewAtIndex(i, ListView.Contain)
                return
            }
        }
    }
    // The next address book of the sidebar that way.
    function stepBook(delta) {
        const books = cw.st.books || []
        let at = -1
        for (let i = 0; i < books.length; ++i)
            if (!books[i].heading && books[i].book === cw.st.book)
                at = i
        for (let i = at + delta; i >= 0 && i < books.length; i += delta) {
            if (!books[i].heading) {
                contacts.action("selectBook", { id: books[i].book })
                return
            }
        }
    }
    function takeSearch() {
        if (cw.editing)
            return
        search.forceActiveFocus()
        search.selectAll()
    }

    // --- actions ------------------------------------------------------------------

    function newContact() {
        if (cw.st.canCreate === true && !cw.overlay)
            contacts.action("newContact")
    }
    function edit() {
        if (cw.d.canEdit === true && !cw.editing)
            contacts.action("edit")
    }
    function save() {
        if (cw.editing && cw.form.busy !== true && !cw.overlay)
            contacts.action("save")
    }
    function remove() {
        if (cw.editing ? cw.form.canDelete === true : cw.d.canDelete === true)
            contacts.action("delete")
    }
    // Write Email: the address, or with several a picker of them
    // (contacts_detail.go writeEmailButton).
    function writeEmail() {
        if (cw.editing || cw.d.writeEmail !== true)
            return
        const emails = cw.d.emails || []
        if (emails.length < 2) {
            contacts.action("writeEmail", { address: "" })
            return
        }
        const items = []
        for (let i = 0; i < emails.length; ++i)
            items.push({ id: emails[i].address, label: emails[i].text, enabled: true })
        picker.show("write", translator.plain(cw.texts.writeEmail || ""), items)
    }
    function showMail() {
        if (!cw.editing && cw.d.showMail === true)
            contacts.action("showMail")
    }
    function copy() {
        if (!cw.editing && cw.d.shown === true)
            contacts.action("copy")
    }
    // The detail's rows that do something, as a picker.
    function rowMenu() {
        if (cw.editing || cw.d.shown !== true)
            return
        const rows = cw.d.rows || []
        const items = []
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].action !== "")
                items.push({ id: String(i), label: rows[i].text, enabled: true })
        picker.show("row", cw.d.title || "", items)
    }
    function allow() {
        if (cw.consentBanner)
            contacts.action("allow", { accountId: cw.consentBanner.accountId })
    }
    function turnOn() {
        if (cw.offerBanner)
            contacts.action("turnOn", { accountId: cw.offerBanner.accountId })
    }
    function notNow() {
        if (cw.offerBanner)
            contacts.action("notNow", { accountId: cw.offerBanner.accountId })
    }
    // Esc: one step back.
    function goBack() {
        if (question.open)
            question.cancel()
        else if (picker.open)
            picker.close()
        else if (help.open)
            help.open = false
        else if (cw.editing)
            contacts.action("cancelEdit")
        else if (search.text !== "") {
            search.text = ""
            contacts.action("search", { text: "" })
        } else if (search.activeFocus)
            list.forceActiveFocus()
        else
            cw.close()
    }

    // The window closed by the desktop or by Esc: the bridge asks first
    // while the form has changes, and lets the window go when it closes.
    onClosing: function (close) {
        close.accepted = false
        if (!contacts.action("close"))
            cw.host.drop()
    }
    Component.onCompleted: list.forceActiveFocus()

    // --- keys (keytable Section::Contacts) ----------------------------------------

    Shortcut { sequence: "/"; enabled: cw.free && !cw.editing; onActivated: cw.takeSearch() }
    Shortcut { sequence: "Ctrl+F"; enabled: !cw.overlay && !cw.editing; onActivated: cw.takeSearch() }
    Shortcut { sequence: "J"; enabled: cw.free && !cw.editing; onActivated: cw.stepRow(1) }
    Shortcut { sequence: "K"; enabled: cw.free && !cw.editing; onActivated: cw.stepRow(-1) }
    Shortcut { sequence: "Down"; enabled: !cw.overlay && !cw.editing; onActivated: cw.stepRow(1) }
    Shortcut { sequence: "Up"; enabled: !cw.overlay && !cw.editing; onActivated: cw.stepRow(-1) }
    // In a picker its rows.
    Shortcut { sequence: "J"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "K"; enabled: picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "Down"; enabled: picker.open; onActivated: picker.move(1) }
    Shortcut { sequence: "Up"; enabled: picker.open; onActivated: picker.move(-1) }
    Shortcut { sequence: "Shift+J"; enabled: cw.free; onActivated: cw.stepBook(1) }
    Shortcut { sequence: "Shift+K"; enabled: cw.free; onActivated: cw.stepBook(-1) }
    Shortcut { sequence: "Ctrl+N"; enabled: !cw.overlay; onActivated: cw.newContact() }
    Shortcut { sequence: "E"; enabled: cw.free && !cw.editing; onActivated: cw.edit() }
    Shortcut { sequence: "Ctrl+Return"; enabled: !cw.overlay && cw.editing; onActivated: cw.save() }
    Shortcut { sequence: "Ctrl+Enter"; enabled: !cw.overlay && cw.editing; onActivated: cw.save() }
    Shortcut { sequence: "Ctrl+S"; enabled: !cw.overlay && cw.editing; onActivated: cw.save() }
    Shortcut { sequence: "Delete"; enabled: cw.free; onActivated: cw.remove() }
    Shortcut { sequence: "W"; enabled: cw.free && !cw.editing; onActivated: cw.writeEmail() }
    Shortcut { sequence: "M"; enabled: cw.free && !cw.editing; onActivated: cw.showMail() }
    Shortcut { sequence: "C"; enabled: cw.free && !cw.editing; onActivated: cw.copy() }
    Shortcut { sequence: "O"; enabled: cw.free && !cw.editing; onActivated: cw.rowMenu() }
    Shortcut { sequence: "A"; enabled: cw.free && !cw.editing; onActivated: cw.allow() }
    Shortcut { sequence: "T"; enabled: cw.free && !cw.editing; onActivated: cw.turnOn() }
    Shortcut { sequence: "N"; enabled: cw.free && !cw.editing; onActivated: cw.notNow() }
    Shortcut { sequence: "Ctrl+,"; enabled: !cw.overlay; onActivated: contacts.action("openPreferences") }
    Shortcut { sequence: "?"; enabled: !cw.asking && !picker.open && !cw.typing; onActivated: help.open = !help.open }
    Shortcut { sequence: "F1"; enabled: !cw.asking && !picker.open; onActivated: help.open = !help.open }
    Shortcut { sequence: "Escape"; onActivated: cw.goBack() }
    // A question's default answer (Cancel of one that destroys), a
    // picker's row; Ctrl+Enter the question's yes.
    Shortcut {
        sequence: "Return"
        enabled: cw.asking || picker.open
        onActivated: cw.asking ? question.accept() : picker.accept()
    }
    Shortcut {
        sequence: "Enter"
        enabled: cw.asking || picker.open
        onActivated: cw.asking ? question.accept() : picker.accept()
    }
    Shortcut { sequence: "Ctrl+Return"; enabled: cw.asking; onActivated: question.answer("confirm") }
    Shortcut { sequence: "Ctrl+Enter"; enabled: cw.asking; onActivated: question.answer("confirm") }

    // The window's questions (Delete Contact…, Discard Changes?, Open This
    // Link?, the conflict's Reload; Quit's Discard Changes?).
    Connections {
        target: contacts
        // A question takes the keyboard from a field (Enter is its
        // default answer there too).
        function onQuestion(q) {
            picker.close()
            help.open = false
            cw.contentItem.forceActiveFocus()
            question.show(q, contacts)
        }
        function onQuestionClosed(id) { question.withdraw(id) }
        // The search as the bridge has it (cleared with another book).
        function onStateChanged() {
            if (!search.activeFocus && search.text !== (cw.st.query || ""))
                search.text = cw.st.query || ""
        }
        function onFormKeyChanged() {
            if (contacts.formKey === "" && !list.activeFocus && !search.activeFocus)
                list.forceActiveFocus()
        }
    }

    // --- pieces ---------------------------------------------------------------------

    // A contact's avatar: its photo when the bridge has it, else its
    // initials (contacts_photos.go).
    component Avatar: Rectangle {
        id: avatar
        property string contactId: ""
        property bool photo: false
        property string initials: ""
        property int size: cw.px(32)
        readonly property string url: avatar.photo ? (contacts.photos[avatar.contactId] || "") : ""
        implicitWidth: size
        implicitHeight: size
        radius: size / 2
        color: look.raised
        clip: true
        Txt {
            anchors.centerIn: parent
            visible: avatar.url === ""
            text: avatar.initials
            color: theme.foreground
            font.pixelSize: Math.round(avatar.size * 0.36)
            font.bold: true
        }
        Image {
            anchors.fill: parent
            visible: avatar.url !== ""
            source: avatar.url
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            smooth: true
        }
    }
    // A problem of the form, in the colour of danger.
    component Problem: Txt {
        visible: text !== ""
        color: look.danger
        font.pixelSize: cw.px(11)
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    // A field of several lines (the street, the note).
    component Area: Rectangle {
        id: area
        property string placeholder: ""
        property bool error: false
        property alias text: edit.text
        signal edited(string text)
        function take() { edit.forceActiveFocus() }
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(cw.px(56), edit.contentHeight + cw.px(14))
        radius: theme.radius
        color: "transparent"
        border.width: edit.activeFocus || area.error ? 2 : 1
        border.color: edit.activeFocus || area.error ? theme.accent : look.line
        TextEdit {
            id: edit
            objectName: area.objectName + "Input"
            anchors.fill: parent
            anchors.margins: cw.px(7)
            font.family: "monospace"
            font.pixelSize: cw.px(13)
            color: look.bright
            selectionColor: look.selection
            selectedTextColor: look.bright
            wrapMode: TextEdit.Wrap
            selectByMouse: true
            activeFocusOnTab: true
            textFormat: TextEdit.PlainText
            onTextChanged: if (activeFocus) area.edited(text)
        }
        Txt {
            anchors.fill: edit
            visible: edit.text === "" && !edit.activeFocus
            text: area.placeholder
            color: look.dim
        }
    }
    // An action of a row of the form (Add Email, Remove): a line to click
    // or to reach with Tab and Space.
    component RowButton: CheckRow {
        Layout.fillWidth: true
        box: false
    }

    // --- the window -----------------------------------------------------------------

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // The sidebar: All Contacts, each account's books under its
            // heading, Recently Used.
            ListView {
                id: books
                objectName: "contactsBooks"
                Layout.preferredWidth: cw.px(230)
                Layout.fillHeight: true
                Layout.topMargin: cw.px(10)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: cw.st.books || []
                delegate: Rectangle {
                    id: bookRow
                    required property var modelData
                    required property int index
                    readonly property bool chosen: !modelData.heading && modelData.book === cw.st.book
                    objectName: modelData.heading ? "contactsBookHeading" + index : "contactsBook_" + modelData.book
                    width: ListView.view.width
                    height: modelData.heading ? cw.px(34) : cw.px(30)
                    color: bookRow.chosen ? look.selection : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: cw.px(14)
                        anchors.rightMargin: cw.px(12)
                        spacing: cw.px(8)
                        Heading {
                            visible: bookRow.modelData.heading
                            text: bookRow.modelData.title
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignBottom
                            elide: Text.ElideRight
                        }
                        Txt {
                            visible: bookRow.modelData.heading && bookRow.modelData.badge !== ""
                            text: bookRow.modelData.badge
                            color: look.dim
                            font.pixelSize: cw.px(10)
                            Layout.alignment: Qt.AlignBottom
                        }
                        Txt {
                            visible: !bookRow.modelData.heading
                            text: bookRow.modelData.title
                            color: bookRow.chosen ? look.bright : theme.foreground
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }
                        Txt {
                            visible: !bookRow.modelData.heading && bookRow.modelData.count >= 0
                            text: String(bookRow.modelData.count)
                            color: look.dim
                            font.pixelSize: cw.px(11)
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !bookRow.modelData.heading
                        cursorShape: Qt.PointingHandCursor
                        onClicked: contacts.action("selectBook", { id: bookRow.modelData.book })
                    }
                }
            }
            Rule { Layout.fillHeight: true; Layout.preferredWidth: 1 }

            // The list: its title and subtitle, the search, the banners,
            // the rows by letter (flat while searching), the status line.
            // Its own width only: a ColumnLayout fills by default and took
            // the detail's room (the detail has no width of its own).
            ColumnLayout {
                Layout.preferredWidth: cw.px(340)
                Layout.fillWidth: false
                Layout.fillHeight: true
                spacing: 0
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: cw.px(16)
                    Layout.rightMargin: cw.px(16)
                    Layout.topMargin: cw.px(12)
                    spacing: cw.px(2)
                    Txt {
                        objectName: "contactsListTitle"
                        text: cw.st.listTitle || ""
                        color: look.bright
                        font.bold: true
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Txt {
                        objectName: "contactsSubtitle"
                        visible: text !== ""
                        text: cw.st.subtitle || ""
                        color: look.dim
                        font.pixelSize: cw.px(11)
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.leftMargin: cw.px(16)
                    Layout.rightMargin: cw.px(16)
                    Layout.topMargin: cw.px(8)
                    Layout.preferredHeight: cw.px(30)
                    radius: theme.radius
                    color: "transparent"
                    border.width: search.activeFocus ? 2 : 1
                    border.color: search.activeFocus ? theme.accent : look.line
                    TextInput {
                        id: search
                        objectName: "contactsSearchInput"
                        anchors.fill: parent
                        anchors.leftMargin: cw.px(10)
                        anchors.rightMargin: cw.px(10)
                        verticalAlignment: TextInput.AlignVCenter
                        clip: true
                        selectByMouse: true
                        enabled: !cw.editing
                        font.family: "monospace"
                        font.pixelSize: cw.px(13)
                        color: look.bright
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        onTextEdited: contacts.action("search", { text: text })
                    }
                    Txt {
                        anchors.fill: search
                        verticalAlignment: Text.AlignVCenter
                        visible: search.text === "" && !search.activeFocus
                        text: (actionStyle.icons ? "" : cw.host.keyOf("contactsSearch") + "  ") + translator.plain(cw.texts.search || "")
                        color: look.dim
                        elide: Text.ElideRight
                    }
                }
                // The banners over the list (contacts_consent.go,
                // contacts_sync_offer.go).
                Repeater {
                    model: cw.st.banners || []
                    delegate: Rectangle {
                        id: banner
                        required property var modelData
                        required property int index
                        objectName: "contactsBanner_" + modelData.kind + "_" + modelData.accountId
                        Layout.fillWidth: true
                        Layout.leftMargin: cw.px(16)
                        Layout.rightMargin: cw.px(16)
                        Layout.topMargin: cw.px(8)
                        implicitHeight: bannerColumn.implicitHeight + cw.px(16)
                        radius: theme.radius
                        color: look.raised
                        ColumnLayout {
                            id: bannerColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: cw.px(10)
                            spacing: cw.px(6)
                            Txt {
                                objectName: "contactsBannerText"
                                text: banner.modelData.text
                                color: theme.foreground
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            Flow {
                                visible: banner.modelData.kind !== "online"
                                Layout.fillWidth: true
                                spacing: cw.px(16)
                                layoutDirection: actionStyle.icons ? Qt.RightToLeft : Qt.LeftToRight
                                KeyHint {
                                    objectName: "contactsAllowHint"
                                    visible: banner.modelData.kind === "consent" && banner.modelData.signIn === true
                                    button: true
                                    primary: true
                                    action: "contactsAllow"
                                    keys: cw.host.keyOf("contactsAllow")
                                    label: translator.plain(cw.texts.allow || "")
                                    onActivated: contacts.action("allow", { accountId: banner.modelData.accountId })
                                }
                                KeyHint {
                                    objectName: "contactsTurnOnHint"
                                    visible: banner.modelData.kind === "offer"
                                    button: true
                                    primary: true
                                    action: "contactsTurnOn"
                                    keys: cw.host.keyOf("contactsTurnOn")
                                    label: translator.plain(cw.texts.turnOn || "")
                                    onActivated: contacts.action("turnOn", { accountId: banner.modelData.accountId })
                                }
                                KeyHint {
                                    objectName: "contactsNotNowHint"
                                    visible: banner.modelData.kind === "offer"
                                    button: true
                                    action: "contactsNotNow"
                                    keys: cw.host.keyOf("contactsNotNow")
                                    label: translator.plain(cw.texts.notNow || "")
                                    onActivated: contacts.action("notNow", { accountId: banner.modelData.accountId })
                                }
                            }
                        }
                    }
                }
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.topMargin: cw.px(8)
                    ListView {
                        id: list
                        objectName: "contactsList"
                        anchors.fill: parent
                        clip: true
                        focus: true
                        activeFocusOnTab: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        model: cw.st.rows || []
                        // The next page as the end comes in sight.
                        onAtYEndChanged: if (atYEnd && cw.st.hasMore === true) contacts.action("loadMore")
                        onContentYChanged: photosNear.restart()
                        onCountChanged: photosNear.restart()
                        onHeightChanged: photosNear.restart()
                        delegate: Rectangle {
                            id: contactRow
                            required property var modelData
                            required property int index
                            readonly property bool heading: modelData.heading !== ""
                            readonly property bool chosen: !heading && modelData.id === cw.st.selected
                            objectName: heading ? ("contactsHeading_" + modelData.heading) : ("contactsRow_" + modelData.id)
                            width: ListView.view.width
                            height: heading ? cw.px(26) : cw.px(48)
                            color: contactRow.chosen ? look.selection : "transparent"
                            Heading {
                                visible: contactRow.heading
                                anchors.left: parent.left
                                anchors.leftMargin: cw.px(16)
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: cw.px(4)
                                text: contactRow.modelData.heading
                            }
                            RowLayout {
                                visible: !contactRow.heading
                                anchors.fill: parent
                                anchors.leftMargin: cw.px(16)
                                anchors.rightMargin: cw.px(16)
                                spacing: cw.px(10)
                                Avatar {
                                    contactId: contactRow.modelData.id
                                    photo: contactRow.modelData.photo === true
                                    initials: contactRow.modelData.initials
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: cw.px(1)
                                    Txt {
                                        objectName: "contactsRowTitle"
                                        text: contactRow.modelData.title
                                        color: contactRow.chosen ? look.bright : theme.foreground
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        visible: text !== ""
                                        text: contactRow.modelData.detail
                                        color: look.dim
                                        font.pixelSize: cw.px(11)
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !contactRow.heading
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    list.forceActiveFocus()
                                    contacts.action("select", { id: contactRow.modelData.id })
                                }
                            }
                        }
                    }
                    // The list's empty state (No Contacts, No Contacts
                    // Found, No Address Books) or its loading.
                    ColumnLayout {
                        anchors.centerIn: parent
                        width: parent.width - cw.px(40)
                        visible: list.count === 0
                        spacing: cw.px(6)
                        BusyIndicator {
                            visible: cw.st.listLoading === true
                            running: visible
                            Layout.alignment: Qt.AlignHCenter
                        }
                        Txt {
                            objectName: "contactsEmptyTitle"
                            visible: cw.st.listLoading !== true && text !== ""
                            text: cw.st.emptyTitle || ""
                            color: look.bright
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: cw.st.listLoading !== true && text !== ""
                            text: cw.st.emptyBody || ""
                            color: look.dim
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }
                    // The rows near the viewport tell the photos which to
                    // ask for (contacts_photos.go listPhotos).
                    Timer {
                        id: photosNear
                        interval: 120
                        onTriggered: {
                            if (list.count === 0)
                                return
                            let first = list.indexAt(0, list.contentY)
                            let last = list.indexAt(0, list.contentY + list.height - 1)
                            if (first < 0)
                                first = 0
                            if (last < 0)
                                last = list.count - 1
                            contacts.action("photosNear", { first: first, last: last })
                        }
                    }
                }
                Txt {
                    objectName: "contactsStatus"
                    visible: text !== ""
                    text: cw.st.status || ""
                    color: look.dim
                    font.pixelSize: cw.px(11)
                    Layout.fillWidth: true
                    Layout.leftMargin: cw.px(16)
                    Layout.rightMargin: cw.px(16)
                    Layout.topMargin: cw.px(6)
                    Layout.bottomMargin: cw.px(6)
                    elide: Text.ElideRight
                }
            }
            Rule { Layout.fillHeight: true; Layout.preferredWidth: 1 }

            // The detail, or the form.
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                // The empty state (No Contact Selected, No Address Books
                // with Open Preferences…) or the contact's loading.
                ColumnLayout {
                    anchors.centerIn: parent
                    width: parent.width - cw.px(60)
                    visible: !cw.editing && cw.d.shown !== true
                    spacing: cw.px(8)
                    BusyIndicator {
                        visible: cw.d.loading === true
                        running: visible
                        Layout.alignment: Qt.AlignHCenter
                    }
                    Txt {
                        objectName: "contactsDetailEmpty"
                        visible: cw.d.loading !== true
                        text: cw.d.emptyTitle || ""
                        color: look.bright
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Txt {
                        visible: cw.d.loading !== true && text !== ""
                        text: cw.d.emptyBody || ""
                        color: look.dim
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    KeyHint {
                        objectName: "contactsOpenPreferencesHint"
                        visible: cw.d.openPrefs === true
                        Layout.alignment: Qt.AlignHCenter
                        button: true
                        action: "contactsPreferences"
                        keys: cw.host.keyOf("contactsPreferences")
                        label: translator.plain(cw.texts.openPreferences || "")
                        onActivated: contacts.action("openPreferences")
                    }
                }

                // The detail of the contact (contacts_detail.go).
                Flickable {
                    id: detail
                    objectName: "contactsDetail"
                    anchors.fill: parent
                    visible: !cw.editing && cw.d.shown === true
                    contentWidth: width
                    contentHeight: detailColumn.implicitHeight + cw.px(40)
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    ColumnLayout {
                        id: detailColumn
                        x: cw.px(28)
                        y: cw.px(22)
                        width: detail.width - cw.px(56)
                        spacing: cw.px(10)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: cw.px(16)
                            Avatar {
                                objectName: "contactsDetailAvatar"
                                size: cw.px(72)
                                contactId: cw.d.id || ""
                                photo: cw.d.photo === true
                                initials: cw.d.initials || ""
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: cw.px(3)
                                Txt {
                                    objectName: "contactsDetailTitle"
                                    text: cw.d.title || ""
                                    color: look.bright
                                    font.pixelSize: cw.px(18)
                                    font.bold: true
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                                Txt {
                                    objectName: "contactsDetailSubtitle"
                                    visible: text !== ""
                                    text: cw.d.subtitle || ""
                                    color: theme.foreground
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                                Txt {
                                    objectName: "contactsDetailSource"
                                    visible: text !== ""
                                    text: cw.d.source || ""
                                    color: look.dim
                                    font.pixelSize: cw.px(11)
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                            }
                        }
                        // The actions: Edit (or Read Only), Write Email,
                        // Show Mail, Copy, Delete Contact….
                        Flow {
                            objectName: "contactsDetailActions"
                            Layout.fillWidth: true
                            Layout.topMargin: cw.px(6)
                            spacing: cw.px(18)
                            KeyHint {
                                objectName: "contactsEditHint"
                                visible: cw.d.readOnly !== true
                                button: true
                                primary: true
                                action: "contactsEdit"
                                keys: cw.host.keyOf("contactsEdit")
                                label: translator.plain(cw.texts.edit || "")
                                enabled_: cw.d.canEdit === true
                                onActivated: cw.edit()
                            }
                            Pill {
                                objectName: "contactsReadOnly"
                                visible: cw.d.readOnly === true
                                text: cw.texts.readOnly || ""
                            }
                            KeyHint {
                                objectName: "contactsWriteHint"
                                button: true
                                action: "contactsWrite"
                                keys: cw.host.keyOf("contactsWrite")
                                label: translator.plain(cw.texts.writeEmail || "")
                                enabled_: cw.d.writeEmail === true
                                onActivated: cw.writeEmail()
                            }
                            KeyHint {
                                objectName: "contactsShowMailHint"
                                button: true
                                action: "contactsShowMail"
                                keys: cw.host.keyOf("contactsShowMail")
                                label: translator.plain(cw.texts.showMail || "")
                                enabled_: cw.d.showMail === true
                                onActivated: cw.showMail()
                            }
                            KeyHint {
                                objectName: "contactsCopyHint"
                                button: true
                                action: "contactsCopy"
                                keys: cw.host.keyOf("contactsCopy")
                                label: translator.plain(cw.texts.copy || "")
                                onActivated: cw.copy()
                            }
                            KeyHint {
                                objectName: "contactsDeleteHint"
                                visible: cw.d.canDelete === true
                                button: true
                                destructive: true
                                action: "contactsDelete"
                                keys: cw.host.keyOf("contactsDelete")
                                label: translator.plain(cw.texts.deleteContact || "")
                                onActivated: cw.remove()
                            }
                        }
                        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.topMargin: cw.px(6) }
                        // The rows: a click writes to an address, copies a
                        // number, opens a website after its question.
                        Repeater {
                            objectName: "contactsDetailRows"
                            model: cw.d.rows || []
                            delegate: Rectangle {
                                id: detailRow
                                required property var modelData
                                required property int index
                                objectName: "contactsDetailRow" + index
                                Layout.fillWidth: true
                                implicitHeight: rowColumn.implicitHeight + cw.px(10)
                                radius: theme.radius
                                color: rowMouse.containsMouse && detailRow.modelData.action !== "" ? look.selection : "transparent"
                                ColumnLayout {
                                    id: rowColumn
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: cw.px(6)
                                    anchors.rightMargin: cw.px(6)
                                    spacing: cw.px(1)
                                    Txt {
                                        visible: text !== ""
                                        text: detailRow.modelData.label
                                        color: look.dim
                                        font.pixelSize: cw.px(11)
                                        Layout.fillWidth: true
                                    }
                                    Txt {
                                        objectName: "contactsDetailValue"
                                        text: detailRow.modelData.value
                                        color: detailRow.modelData.action !== "" ? theme.accent : theme.foreground
                                        wrapMode: Text.Wrap
                                        Layout.fillWidth: true
                                    }
                                }
                                MouseArea {
                                    id: rowMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    enabled: detailRow.modelData.action !== ""
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: contacts.action("activateRow", { index: detailRow.index })
                                }
                            }
                        }
                    }
                }

                // The form (contacts_form.go): built anew with each key, its
                // rows from `contacts.formShape` (the form as it was when
                // the key changed), what changes meanwhile (a label chosen,
                // a problem, the book) from the state.
                Repeater {
                    model: contacts.formKey !== "" ? [contacts.formKey] : []
                    delegate: Flickable {
                        id: formView
                        objectName: "contactsForm"
                        readonly property var shape: contacts.formShape || ({})
                        readonly property var f: cw.form || ({})
                        anchors.fill: parent
                        contentWidth: width
                        contentHeight: formColumn.implicitHeight + cw.px(40)
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        // The field asked for takes the keyboard once it is
                        // made: the new row, else the first name of a new
                        // form.
                        function takes(key) {
                            if (cw.focusAfter !== "")
                                return cw.focusAfter === key
                            return key === "given" && formView.shape.isNew === true
                        }
                        // The rows of a kind as they are now ("emails",
                        // "addresses"…).
                        function live(key) {
                            const rows = formView.f[key]
                            return rows || ({})
                        }
                        ColumnLayout {
                            id: formColumn
                            x: cw.px(28)
                            y: cw.px(20)
                            width: formView.width - cw.px(56)
                            spacing: cw.px(8)
                            Txt {
                                objectName: "contactsFormTitle"
                                text: formView.f.title || ""
                                color: look.bright
                                font.pixelSize: cw.px(18)
                                font.bold: true
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                            // What keeps Done from saving, and a failed save.
                            Repeater {
                                model: formView.f.problems || []
                                delegate: Problem {
                                    required property string modelData
                                    objectName: "contactsFormProblem"
                                    text: modelData
                                }
                            }
                            // The address book of a new contact.
                            ChoiceField {
                                objectName: "contactsFormBook"
                                visible: formView.shape.isNew === true
                                Layout.fillWidth: true
                                title: formView.f.bookLabel || ""
                                choices: formView.f.books || []
                                index: formView.f.book || 0
                                onChosen: function (i) { contacts.action("formBook", { choice: i }) }
                            }
                            // The name parts in GTK's order, the nickname;
                            // then the company and the job title.
                            Repeater {
                                model: (formView.shape.names || []).concat(formView.shape.work || [])
                                delegate: FormField {
                                    id: textField
                                    required property var modelData
                                    objectName: "contactsForm_" + modelData.field
                                    Layout.fillWidth: true
                                    Layout.topMargin: modelData.field === "org" ? cw.px(8) : 0
                                    placeholder: modelData.placeholder
                                    error: cw.marked(modelData.field)
                                    onEdited: function (text) {
                                        contacts.action("formText", { field: textField.modelData.field, text: text })
                                    }
                                    Component.onCompleted: {
                                        textField.text = modelData.value
                                        if (formView.takes(modelData.field))
                                            textField.take()
                                    }
                                }
                            }
                            // Emails, phones, then the postal addresses and
                            // the websites: each row its label and value.
                            Repeater {
                                model: ["emails", "phones", "addresses", "urls"]
                                delegate: ColumnLayout {
                                    id: group
                                    required property string modelData
                                    readonly property string key: modelData
                                    readonly property bool postal: key === "addresses"
                                    readonly property var rows: formView.shape[key] || ({})
                                    readonly property string kind: ({ emails: "email", phones: "phone", addresses: "address", urls: "url" })[key]
                                    Layout.fillWidth: true
                                    Layout.topMargin: cw.px(8)
                                    spacing: cw.px(6)
                                    Repeater {
                                        model: group.rows.rows || []
                                        delegate: ColumnLayout {
                                            id: labelled
                                            required property var modelData
                                            required property int index
                                            readonly property string key: group.key + ":" + index
                                            readonly property var now: (formView.live(group.key).rows || [])[index] || ({})
                                            objectName: "contactsForm_" + key
                                            Layout.fillWidth: true
                                            spacing: cw.px(6)
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: cw.px(10)
                                                ChoiceField {
                                                    objectName: "contactsFormLabel_" + labelled.key
                                                    Layout.preferredWidth: cw.px(150)
                                                    choices: labelled.now.labels || []
                                                    index: labelled.now.label || 0
                                                    onChosen: function (i) {
                                                        contacts.action("formRowLabel", { kind: group.kind, index: labelled.index, choice: i })
                                                    }
                                                }
                                                FormField {
                                                    id: valueField
                                                    objectName: "contactsFormValue_" + labelled.key
                                                    visible: !group.postal
                                                    Layout.fillWidth: true
                                                    placeholder: group.rows.placeholder || ""
                                                    error: cw.marked(labelled.key) || cw.marked(group.key)
                                                    onEdited: function (text) {
                                                        contacts.action("formRowValue", { kind: group.kind, index: labelled.index, text: text })
                                                    }
                                                    Component.onCompleted: {
                                                        if (group.postal)
                                                            return
                                                        valueField.text = labelled.modelData.value
                                                        if (formView.takes(labelled.key))
                                                            valueField.take()
                                                    }
                                                }
                                            }
                                            // A postal address: the street (several
                                            // lines), postcode and city, region and
                                            // country.
                                            Area {
                                                id: street
                                                objectName: "contactsFormStreet_" + labelled.key
                                                visible: group.postal
                                                placeholder: group.rows.street || ""
                                                error: cw.marked(labelled.key) || cw.marked(group.key)
                                                onEdited: function (text) {
                                                    contacts.action("formAddress", { index: labelled.index, part: "street", text: text })
                                                }
                                                Component.onCompleted: {
                                                    if (!group.postal)
                                                        return
                                                    street.text = labelled.modelData.street
                                                    if (formView.takes(labelled.key))
                                                        street.take()
                                                }
                                            }
                                            GridLayout {
                                                visible: group.postal
                                                Layout.fillWidth: true
                                                columns: 2
                                                columnSpacing: cw.px(10)
                                                rowSpacing: cw.px(6)
                                                Repeater {
                                                    model: group.postal ? ["postcode", "city", "region", "country"] : []
                                                    delegate: FormField {
                                                        id: part
                                                        required property string modelData
                                                        objectName: "contactsForm" + modelData + "_" + labelled.key
                                                        Layout.fillWidth: true
                                                        placeholder: group.rows[modelData] || ""
                                                        onEdited: function (text) {
                                                            contacts.action("formAddress", { index: labelled.index, part: part.modelData, text: text })
                                                        }
                                                        Component.onCompleted: part.text = labelled.modelData[modelData] || ""
                                                    }
                                                }
                                            }
                                            RowButton {
                                                objectName: "contactsFormRemove_" + labelled.key
                                                title: translator.plain(formView.shape.removeRow || "")
                                                onToggled: contacts.action("formRemoveRow", { kind: group.kind, index: labelled.index })
                                            }
                                        }
                                    }
                                    RowButton {
                                        objectName: "contactsFormAdd_" + group.kind
                                        title: translator.plain(group.rows.add || "")
                                        editable: formView.live(group.key).canAdd === true
                                        onToggled: {
                                            cw.focusAfter = group.key + ":" + (formView.live(group.key).rows || []).length
                                            contacts.action("formAddRow", { kind: group.kind })
                                        }
                                    }
                                }
                            }
                            // The birthday: the day and the month as
                            // choices, the year typed (none: empty).
                            RowLayout {
                                objectName: "contactsFormBirthday"
                                visible: !!formView.shape.birthday
                                Layout.fillWidth: true
                                Layout.topMargin: cw.px(8)
                                spacing: cw.px(10)
                                ChoiceField {
                                    objectName: "contactsFormBirthdayDay"
                                    Layout.preferredWidth: cw.px(90)
                                    title: formView.f.birthday ? formView.f.birthday.label : ""
                                    choices: formView.f.birthday ? formView.f.birthday.days : []
                                    index: formView.f.birthday ? formView.f.birthday.day : 0
                                    onChosen: function (i) { contacts.action("formBirthdayDay", { choice: i }) }
                                }
                                ChoiceField {
                                    objectName: "contactsFormBirthdayMonth"
                                    Layout.fillWidth: true
                                    title: " "
                                    choices: formView.f.birthday ? formView.f.birthday.months : []
                                    index: formView.f.birthday ? formView.f.birthday.month : 0
                                    onChosen: function (i) { contacts.action("formBirthdayMonth", { choice: i }) }
                                }
                                FormField {
                                    id: year
                                    objectName: "contactsFormBirthdayYear"
                                    Layout.preferredWidth: cw.px(90)
                                    title: " "
                                    numeric: true
                                    error: cw.marked("birthday")
                                    onEdited: function (text) { contacts.action("formBirthdayYear", { text: text }) }
                                    Component.onCompleted: {
                                        year.text = formView.shape.birthday ? formView.shape.birthday.year : ""
                                        if (formView.takes("birthday"))
                                            year.take()
                                    }
                                }
                            }
                            RowButton {
                                objectName: "contactsFormRemoveBirthday"
                                visible: !!formView.shape.birthday
                                title: translator.plain(formView.shape.removeRow || "")
                                onToggled: contacts.action("formRemoveBirthday")
                            }
                            RowButton {
                                objectName: "contactsFormAddBirthday"
                                visible: !formView.shape.birthday
                                Layout.topMargin: cw.px(8)
                                title: translator.plain(formView.shape.addBirthday || "")
                                onToggled: {
                                    cw.focusAfter = "birthday"
                                    contacts.action("formAddBirthday")
                                }
                            }
                            // The note.
                            Area {
                                id: note
                                objectName: "contactsFormNote"
                                Layout.topMargin: cw.px(8)
                                placeholder: formView.shape.noteLabel || ""
                                error: cw.marked("note")
                                onEdited: function (text) { contacts.action("formText", { field: "note", text: text }) }
                                Component.onCompleted: note.text = formView.shape.note || ""
                            }
                            KeyHint {
                                objectName: "contactsFormDeleteHint"
                                visible: formView.f.canDelete === true
                                Layout.topMargin: cw.px(12)
                                button: true
                                destructive: true
                                action: "contactsDelete"
                                keys: cw.host.keyOf("contactsDelete")
                                label: translator.plain(cw.texts.deleteContact || "")
                                enabled_: formView.f.busy !== true
                                onActivated: cw.remove()
                            }
                        }
                        // Made: the next build takes the keyboard where it
                        // is asked again.
                        Component.onCompleted: Qt.callLater(function () { cw.focusAfter = "" })
                    }
                }
            }
        }

        // The window's foot: Done and Cancel of the form; New Contact,
        // the search and the sheet of keys otherwise.
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "contactsKeys"
            Layout.fillWidth: true
            Layout.leftMargin: cw.px(20)
            Layout.rightMargin: cw.px(20)
            Layout.topMargin: cw.px(8)
            Layout.bottomMargin: cw.px(10)
            spacing: cw.px(22)
            layoutDirection: actionStyle.icons ? Qt.RightToLeft : Qt.LeftToRight
            KeyHint {
                objectName: "contactsSaveHint"
                visible: cw.editing
                button: true
                primary: true
                action: "contactsSave"
                keys: cw.host.keyOf("contactsSave")
                label: translator.plain(cw.texts.done || "")
                enabled_: cw.editing && cw.form.busy !== true
                onActivated: cw.save()
            }
            KeyHint {
                objectName: "contactsCancelHint"
                visible: cw.editing
                button: true
                action: "contactsClose"
                keys: "Esc"
                label: translator.plain(cw.texts.cancel || "")
                onActivated: contacts.action("cancelEdit")
            }
            KeyHint {
                objectName: "contactsNewHint"
                visible: !cw.editing
                button: true
                action: "contactsNew"
                keys: cw.host.keyOf("contactsNew")
                label: translator.plain(cw.texts.newContact || "")
                enabled_: cw.st.canCreate === true
                onActivated: cw.newContact()
            }
            KeyHint {
                objectName: "contactsSearchHint"
                visible: !cw.editing
                action: "contactsSearch"
                keys: cw.host.keyOf("contactsSearch")
                label: translator.plain(cw.texts.search || "")
                onActivated: cw.takeSearch()
            }
            KeyHint {
                objectName: "contactsRowHint"
                visible: !cw.editing && cw.d.shown === true && !actionStyle.icons
                action: "contactsRow"
                keys: cw.host.keyOf("contactsRow")
                // Omarchy catalog (omarchy/po)
                label: qsTr("Write to, copy or open a row")
                onActivated: cw.rowMenu()
            }
            KeyHint {
                objectName: "contactsHelpHint"
                action: "contactsHelp"
                keys: cw.host.keyOf("contactsHelp")
                // Omarchy catalog (omarchy/po)
                label: qsTr("Shortcuts")
                onActivated: help.open = true
            }
            KeyHint {
                action: "nextField"
                // Only a key: not in the mouse look.
                visible: cw.editing && !actionStyle.icons
                keys: "Tab"
                // Omarchy catalog (omarchy/po)
                label: qsTr("Next field")
                clickable: false
            }
        }
    }

    Toast {
        source: cw.host
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: cw.px(56)
    }
    Picker {
        id: picker
        objectName: "contactsPicker"
        anchors.fill: parent
        onPicked: function (purpose, id, subject) {
            if (purpose === "write")
                contacts.action("writeEmail", { address: id })
            else if (purpose === "row")
                contacts.action("activateRow", { index: parseInt(id) })
        }
    }
    CalendarQuestion {
        id: question
        anchors.fill: parent
        target: contacts
        confirmKeys: "Ctrl+Enter"
    }
    HelpSheet {
        id: help
        anchors.fill: parent
        sections: help.open ? cw.host.helpSections() : []
    }
}
