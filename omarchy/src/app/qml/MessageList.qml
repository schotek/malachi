// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The message list: what is listed and how it is filtered on top, the
// search line while a search is on, then the rows, or the page that says
// why there are none. The pages, the rows and the search are the list
// controller's (core/listcontroller.h).
Item {
    id: root

    property alias searchField: field
    signal menuRequested()
    // The keyboard leaves the search field for the rows.
    signal searchLeft()

    function px(n) { return Math.round(n * look.scale) }

    function filterTitle(filter) {
        switch (filter) {
        case "unread": return qsTr("Unread")
        case "flagged": return qsTr("Flagged")
        }
        return qsTr("All")
    }
    function scopeTitle(scope) {
        switch (scope) {
        case "account": return qsTr("Account", "search scope")
        case "all": return qsTr("All Accounts", "search scope")
        }
        return qsTr("Folder", "search scope")
    }

    // The search in the user's own words (GTK search_ownwords.go): the
    // field's words go to the user's Claude Code, which answers with a
    // query in the search syntax; the query replaces the words and is
    // searched for as if typed and Enter pressed. Meanwhile the field says
    // "Converting the search…" and takes no typing; a failure is a toast
    // and the words stay. Only while the one-shot requests of In App can
    // run (`assistant.state.inApp`).
    readonly property bool ownWordsShown: assistant.state.inApp === true
    readonly property bool converting: assistant.state.searching === true
    readonly property bool ownWordsReady: ownWordsShown && !converting && field.text.trim() !== ""
    function searchInOwnWords() {
        if (!root.ownWordsReady)
            return
        const words = field.text
        if (assistant.action("searchConvert", { text: words }))
            field.text = ""
    }
    Connections {
        target: assistant
        // The conversion ended: the query, or the words typed before.
        function onSearchResult(text, search) {
            field.text = text
            list.searchText = text
            if (search) {
                list.activateSearch()
                root.searchLeft()
            }
        }
    }

    function startSearch() {
        if (!list.searchActive) {
            list.searchActive = true
            field.text = list.searchText
        }
        field.forceActiveFocus()
        field.selectAll()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // What is listed, and the filter.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: root.px(16)
            Layout.rightMargin: root.px(16)
            Layout.topMargin: root.px(14)
            Layout.bottomMargin: root.px(8)
            spacing: root.px(10)
            Txt {
                objectName: "listTitle"
                text: list.title
                color: look.bright
                font.bold: true
                elide: Text.ElideRight
                Layout.maximumWidth: root.width * 0.5
            }
            Txt {
                objectName: "listCount"
                text: list.subtitle
                color: look.dim
                font.pixelSize: root.px(11)
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            KeyHint {
                action: "filter"
                objectName: "listFilter"
                visible: !list.searchActive
                keys: mail.keyOf("filter")
                label: root.filterTitle(list.filter)
                tip: qsTr("Filter")
                value: label
                onActivated: mail.cycleFilter()
            }
        }

        // The search: the words, and where they are looked for.
        RowLayout {
            visible: list.searchActive
            // The search closed: a conversion under way ends, and the
            // words come back.
            onVisibleChanged: if (!visible && root.converting) assistant.action("searchCancel")
            Layout.fillWidth: true
            Layout.leftMargin: root.px(16)
            Layout.rightMargin: root.px(16)
            Layout.bottomMargin: root.px(6)
            spacing: root.px(10)
            Txt {
                text: ""
                color: look.dim
            }
            // A line to type on, not a box: the surface stays one.
            Item {
                Layout.fillWidth: true
                implicitHeight: root.px(26)
                TextInput {
                    id: field
                    objectName: "searchField"
                    anchors.fill: parent
                    verticalAlignment: TextInput.AlignVCenter
                    clip: true
                    selectByMouse: true
                    color: look.bright
                    selectionColor: theme.accent
                    selectedTextColor: theme.accentForeground
                    font.family: "monospace"
                    font.pixelSize: root.px(13)
                    readOnly: root.converting
                    // Not bound to list.searchText: the controller trims
                    // what it is given, and a binding would take the space
                    // one has just typed back out of the field.
                    onTextEdited: list.searchText = text
                    Keys.onReturnPressed: { list.activateSearch(); root.searchLeft() }
                    Keys.onEnterPressed: { list.activateSearch(); root.searchLeft() }
                    Keys.onTabPressed: mail.cycleSearchScope()
                    Keys.onDownPressed: { root.searchLeft(); mail.moveCursor(1) }
                    Keys.onEscapePressed: { mail.closeSearch(); root.searchLeft() }
                }
                Txt {
                    objectName: "searchPlaceholder"
                    visible: field.text === ""
                    anchors.fill: parent
                    verticalAlignment: Text.AlignVCenter
                    text: root.converting ? assistant.state.converting : qsTr("Search Mail")
                    color: look.dim
                    elide: Text.ElideRight
                }
                Rule {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: field.activeFocus ? theme.accent : look.line
                }
            }
            // Search in Your Own Words, beside the field (the ✦ of
            // search_own_words).
            KeyHint {
                objectName: "searchOwnWords"
                visible: root.ownWordsShown
                action: "searchOwnWords"
                icon: "assistant"
                keys: mail.keyOf("searchOwnWords")
                label: assistant.state.ownWords || ""
                enabled_: root.ownWordsReady
                onActivated: root.searchInOwnWords()
            }
            KeyHint {
                action: "searchScope"
                objectName: "searchScope"
                keys: "Tab"
                label: root.scopeTitle(list.searchScope)
                tip: qsTr("Search")
                value: label
                onActivated: mail.cycleSearchScope()
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        // The rows.
        ListView {
            id: view
            objectName: "list"
            visible: list.page === "rows"
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: messages
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            currentIndex: mail.cursor
            highlightFollowsCurrentItem: false
            onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
            delegate: MessageRow {
                onMenuRequested: root.menuRequested()
            }
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            // What a search found beyond the rows, and the offer to ask
            // the server for older mail.
            footer: ColumnLayout {
                width: view.width
                spacing: root.px(6)
                Txt {
                    visible: text !== ""
                    objectName: "searchNote"
                    text: list.searchNote
                    color: look.dim
                    font.pixelSize: root.px(11)
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    Layout.fillWidth: true
                    Layout.margins: root.px(12)
                }
                KeyHint {
                    visible: list.serverOffer === "button"
                    objectName: "serverSearch"
                    keys: ""
                    label: qsTr("Search on the Server Too")
                    Layout.alignment: Qt.AlignHCenter
                    Layout.bottomMargin: root.px(12)
                    onActivated: list.searchServer()
                }
                Txt {
                    visible: list.serverOffer === "searching"
                    text: qsTr("Searching on the server")
                    color: look.dim
                    Layout.alignment: Qt.AlignHCenter
                    Layout.bottomMargin: root.px(12)
                }
            }
        }

        // Why there are no rows.
        Item {
            visible: list.page !== "rows"
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - root.px(48), root.px(360))
                spacing: root.px(8)
                Txt {
                    objectName: "pageTitle"
                    text: list.pageTitle
                    color: look.bright
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    Layout.fillWidth: true
                }
                Txt {
                    visible: text !== ""
                    objectName: "pageDescription"
                    text: list.pageDescription
                    color: look.dim
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    Layout.fillWidth: true
                }
                KeyHint {
                    button: true
                    action: "checkMail"
                    visible: list.canRetry
                    objectName: "pageRetry"
                    keys: mail.keyOf("checkMail")
                    label: qsTr("Retry")
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: root.px(6)
                    onActivated: list.retry()
                }
                KeyHint {
                    visible: list.page !== "searching" && list.page !== "loading" && list.serverOffer === "button"
                    keys: ""
                    label: qsTr("Search on the Server Too")
                    Layout.alignment: Qt.AlignHCenter
                    onActivated: list.searchServer()
                }
            }
        }
    }
}
