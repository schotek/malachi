// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The folders: the Favourites section with All Inboxes, then one section
// per account. Rows come from the one model the sidebar has; what a row
// is, whether it folds and what it counts are the core's decisions
// (foldertree, sidebarmodel), drawn here.
Item {
    id: root

    // A folder was opened by the pointer (a narrow window then shows it).
    signal folderOpened()
    // The menu of a row was asked for (the secondary button).
    signal menuRequested(int row)

    function px(n) { return Math.round(n * look.scale) }

    // The display name of a folder: the translated name of a role folder
    // (whatever the server calls it) and of a fixed view of a Jira account,
    // the server's name otherwise.
    function folderTitle(role, view, name) {
        switch (role) {
        case "inbox": return qsTr("Inbox", "folder")
        case "drafts": return qsTr("Drafts", "folder")
        case "sent": return qsTr("Sent", "folder")
        case "trash": return qsTr("Trash", "folder")
        case "junk": return qsTr("Junk", "folder")
        case "archive": return qsTr("Archive", "folder")
        case "all": return qsTr("All Mail", "folder")
        case "outbox": return qsTr("Outbox", "folder")
        }
        switch (view) {
        case "assignedToMe": return qsTr("Assigned to Me", "folder")
        case "watching": return qsTr("Watching", "folder")
        case "open": return qsTr("Open", "folder")
        }
        return name
    }
    function folderGlyph(role, view) {
        switch (role) {
        case "inbox": return ""
        case "drafts": return ""
        case "sent": return ""
        case "archive": return ""
        case "junk": return ""
        case "trash": return ""
        case "outbox": return ""
        }
        switch (view) {
        case "assignedToMe": return ""
        case "watching": return ""
        case "open": return ""
        }
        return ""
    }

    // Why the sidebar has no rows, as the GTK client says it. While there is
    // no connection the status line says why, and the sidebar stays empty.
    function emptyTitle(reason) {
        switch (reason) {
        case "loading": return connection.status !== "connected" ? "" : qsTr("Loading…")
        case "noAccounts": return qsTr("No Accounts")
        case "noEnabledAccounts": return qsTr("No Enabled Accounts")
        case "foldersUnavailable": return qsTr("Folders Unavailable")
        case "noFolders": return qsTr("No Folders Yet")
        }
        return ""
    }
    function emptyDescription(reason) {
        switch (reason) {
        case "noAccounts": return qsTr("Add a mail account in Preferences to see its folders here.")
        case "noEnabledAccounts": return qsTr("Enable an account in Preferences to see its folders here.")
        case "noFolders": return qsTr("Folders appear after the first synchronisation.")
        }
        return ""
    }

    ListView {
        id: rows
        objectName: "sidebarRows"
        anchors.fill: parent
        anchors.topMargin: root.px(14)
        anchors.bottomMargin: root.px(8)
        model: sidebar
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // Every row exists, whatever part of the sidebar is on show: there
        // are tens of them, and the selected one is scrolled to by row.
        cacheBuffer: 100000
        currentIndex: sidebar.currentRow
        highlightFollowsCurrentItem: false
        onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)

        delegate: Item {
            id: entry
            required property int index
            required property string kind
            required property string name
            required property string badge
            required property string folderRole
            required property string view
            required property int unread
            required property int depth
            required property bool selectable
            required property bool current
            required property bool favourite
            required property bool starred
            required property bool foldable
            required property bool collapsed
            required property bool nested
            required property bool unified
            required property string accountName
            readonly property bool heading: kind !== "folder"
            readonly property bool twoLines: !heading && favourite && !unified && accountName !== ""
            objectName: "sidebar" + index
            width: ListView.view ? ListView.view.width : 0
            height: heading ? root.px(index > 0 ? 50 : 30) : root.px(twoLines ? 44 : 30)

            // The heading of a section: an account's name and the capsule
            // of its kind, or Favourites. A click folds the section.
            RowLayout {
                visible: entry.heading
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: root.px(14)
                anchors.rightMargin: root.px(14)
                anchors.bottomMargin: root.px(8)
                spacing: root.px(6)
                Txt {
                    objectName: "sidebarFold" + entry.index
                    text: entry.collapsed ? "" : ""
                    color: look.dim
                    font.pixelSize: root.px(10)
                    Layout.preferredWidth: root.px(10)
                }
                Heading {
                    objectName: "sidebarHeading" + entry.index
                    text: entry.kind === "favourites" ? qsTr("Favourites") : entry.name
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Pill {
                    objectName: "sidebarBadge" + entry.index
                    visible: entry.badge !== ""
                    text: entry.badge
                    Layout.maximumWidth: root.px(80)
                }
            }

            // A folder: indented by its depth, the arrow of a folder with
            // children, its glyph, its name and what is unread in it.
            Rectangle {
                visible: !entry.heading
                anchors.fill: parent
                anchors.leftMargin: root.px(6)
                anchors.rightMargin: root.px(6)
                radius: theme.radius
                color: entry.current ? look.selection : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: root.px(8) + entry.depth * root.px(14)
                    anchors.rightMargin: root.px(10)
                    spacing: root.px(8)
                    Txt {
                        objectName: "sidebarArrow" + entry.index
                        visible: entry.nested || entry.foldable
                        text: !entry.foldable ? "" : entry.collapsed ? "" : ""
                        color: look.dim
                        font.pixelSize: root.px(10)
                        Layout.preferredWidth: root.px(10)
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -root.px(6)
                            enabled: entry.foldable
                            onClicked: mail.runSidebarItem(entry.index, "fold")
                        }
                    }
                    Txt {
                        text: entry.unified ? "" : root.folderGlyph(entry.folderRole, entry.view)
                        color: entry.current ? theme.accent : look.dim
                        Layout.preferredWidth: root.px(16)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Txt {
                            objectName: "sidebarName" + entry.index
                            text: entry.unified ? qsTr("All Inboxes")
                                                : root.folderTitle(entry.folderRole, entry.view, entry.name)
                            color: !entry.selectable ? look.dim : entry.current ? look.bright : theme.foreground
                            font.bold: entry.unread > 0
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Txt {
                            visible: entry.twoLines
                            text: entry.accountName
                            color: look.dim
                            font.pixelSize: root.px(10)
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                    Txt {
                        objectName: "sidebarCount" + entry.index
                        visible: entry.unread > 0
                        text: entry.unread
                        color: entry.current ? theme.accent : look.dim
                    }
                }
            }

            MouseArea {
                anchors.fill: parent
                // Under the arrow's own area, which folds without opening.
                z: -1
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: entry.heading || entry.selectable ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: function (mouse) {
                    if (mouse.button === Qt.RightButton) {
                        root.menuRequested(entry.index)
                        return
                    }
                    mail.activateSidebarRow(entry.index)
                    if (!entry.heading && entry.selectable)
                        root.folderOpened()
                }
            }
        }
    }

    ColumnLayout {
        visible: sidebar.currentRow < 0 && rows.count === 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: root.px(16)
        spacing: root.px(6)
        Txt {
            objectName: "sidebarEmptyTitle"
            text: root.emptyTitle(mailbox.emptyReason)
            color: look.bright
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Txt {
            objectName: "sidebarEmptyDescription"
            text: root.emptyDescription(mailbox.emptyReason)
            color: look.dim
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
}
