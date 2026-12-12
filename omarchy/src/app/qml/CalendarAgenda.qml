// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Agenda, the Unanswered filter and the search results
// (ui/internal/window/calendar_agenda.go): a heading in place of the view
// ("Results", "Invitations"), the days' headings and the occurrences'
// rows (time, the calendar's colour dot, title, place, the response
// capsule), or the empty text. The Agenda asks for its next page as the
// list scrolls near its end. A click opens a row (its detail).
Item {
    id: root
    // state.agenda or state.results
    property var list: null
    property var metrics: ({})

    function px(n) { return Math.round(n * look.scale) }

    readonly property var entries: list && list.entries ? list.entries : []
    readonly property bool paging: !!(list && list.paging)
    // The entries' count a page was last asked for at (once per new entries).
    property int requestedAt: -1

    function pageOn() {
        if (!paging || requestedAt === entries.length || view.contentHeight <= 0)
            return
        const margin = (metrics.agendaPagingMargin || 200) * look.scale
        if (view.contentY + view.height < view.contentHeight - margin)
            return
        requestedAt = entries.length
        calendar.action("loadMoreAgenda")
    }

    // The selected row comes into sight.
    readonly property string selection: calendar.state.selection || ""
    onSelectionChanged: {
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].key === selection && selection !== "") {
                view.positionViewAtIndex(i, ListView.Contain)
                return
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Txt {
            objectName: "calendarListHeading"
            visible: text !== ""
            text: root.list ? root.list.heading : ""
            color: look.bright
            font.bold: true
            font.pixelSize: root.px(18)
            elide: Text.ElideRight
            Layout.fillWidth: true
            Layout.leftMargin: root.px(20)
            Layout.rightMargin: root.px(20)
            Layout.topMargin: root.px(14)
            Layout.bottomMargin: root.px(4)
        }

        ListView {
            id: view
            objectName: "calendarList"
            visible: !(root.list && root.list.showEmpty)
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.entries
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            // Every state is a new list: the view keeps its place.
            property var seenModel: null
            property real keptY: 0
            onContentYChanged: {
                if (model === seenModel)
                    keptY = contentY
                root.pageOn()
            }
            onModelChanged: {
                seenModel = model
                const y = keptY
                Qt.callLater(function () {
                    view.contentY = Math.max(0, Math.min(y, view.contentHeight - view.height))
                    view.keptY = view.contentY
                })
            }
            onContentHeightChanged: Qt.callLater(root.pageOn)
            onHeightChanged: Qt.callLater(root.pageOn)

            delegate: Item {
                id: entry
                required property var modelData
                required property int index
                readonly property bool heading: modelData.heading !== undefined && modelData.heading !== ""
                readonly property bool struck: modelData.state === "declined" || modelData.state === "cancelled"
                objectName: heading ? "calendarListDay" : "calendarListRow"
                width: ListView.view ? ListView.view.width : 0
                height: heading ? root.px(index > 0 ? 40 : 32) : root.px(30)

                Accessible.role: heading ? Accessible.StaticText : Accessible.ListItem
                Accessible.name: heading ? modelData.heading : (modelData.label || "")
                Accessible.selectable: !heading
                Accessible.selected: !heading && !!modelData.selected

                // A day's heading, in the spaced capitals of the window's
                // sections.
                Heading {
                    visible: entry.heading
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.leftMargin: root.px(20)
                    anchors.rightMargin: root.px(20)
                    anchors.bottomMargin: root.px(4)
                    text: entry.heading ? entry.modelData.heading : ""
                    elide: Text.ElideRight
                }

                Rectangle {
                    visible: !entry.heading
                    anchors.fill: parent
                    anchors.leftMargin: root.px(6)
                    anchors.rightMargin: root.px(6)
                    radius: theme.radius
                    color: entry.modelData.selected ? look.selection : rowArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.px(14)
                        anchors.rightMargin: root.px(14)
                        spacing: root.px(8)
                        Txt {
                            text: entry.heading ? "" : entry.modelData.time
                            color: look.dim
                            elide: Text.ElideRight
                            Layout.preferredWidth: root.px(170)
                        }
                        // The calendar's colour; dashed for an unanswered
                        // invitation, the accent for one in no calendar.
                        CalendarFill {
                            Layout.alignment: Qt.AlignVCenter
                            Layout.preferredWidth: root.px(entry.modelData.state === "unanswered" ? 7 : 8)
                            Layout.preferredHeight: root.px(entry.modelData.state === "unanswered" ? 7 : 8)
                            radius: width / 2
                            tint: entry.heading ? "" : entry.modelData.color
                            filled: false
                            itemState: entry.modelData.state === "unanswered" ? "unanswered" : "normal"
                            Rectangle {
                                anchors.fill: parent
                                visible: entry.modelData.state !== "unanswered"
                                radius: width / 2
                                color: entry.modelData.color ? entry.modelData.color : theme.accent
                            }
                        }
                        Txt {
                            text: entry.heading ? "" : entry.modelData.title
                            color: entry.modelData.selected ? look.bright : theme.foreground
                            font.weight: Font.Medium
                            font.strikeout: entry.struck
                            opacity: entry.modelData.state === "cancelled" ? 0.6 : 1
                            elide: Text.ElideRight
                            Layout.maximumWidth: implicitWidth
                            Layout.fillWidth: true
                        }
                        Txt {
                            text: entry.heading ? "" : entry.modelData.place
                            color: look.dim
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        // The response, "Cancelled" or "Day 2 of 3".
                        Rectangle {
                            visible: !entry.heading && entry.modelData.badge !== ""
                            Layout.alignment: Qt.AlignVCenter
                            Layout.preferredWidth: badgeText.implicitWidth + root.px(16)
                            Layout.preferredHeight: badgeText.implicitHeight + root.px(2)
                            radius: height / 2
                            color: entry.modelData.badgeFilled
                                   ? Qt.tint(theme.background, Qt.alpha(entry.modelData.color ? entry.modelData.color : theme.accent, 0.18))
                                   : Qt.alpha(theme.foreground, 0.1)
                            Txt {
                                id: badgeText
                                anchors.centerIn: parent
                                text: entry.heading ? "" : entry.modelData.badge
                                color: theme.foreground
                                font.pixelSize: root.px(11)
                            }
                        }
                    }
                }
                MouseArea {
                    id: rowArea
                    anchors.fill: parent
                    enabled: !entry.heading
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: calendar.action("open", { key: entry.modelData.key })
                }
            }
        }

        // Nothing to list.
        Item {
            visible: !!(root.list && root.list.showEmpty)
            Layout.fillWidth: true
            Layout.fillHeight: true
            Txt {
                objectName: "calendarListEmpty"
                anchors.centerIn: parent
                width: Math.min(parent.width - root.px(48), root.px(360))
                text: root.list ? root.list.empty : ""
                color: look.dim
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }
}
