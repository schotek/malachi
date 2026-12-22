// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Calendar's sidebar (ui/internal/window/calendar_sidebar.go): the
// mini month; Invitations ▸ Unanswered with its count; each account under
// its name and the capsule of its kind, its calendars with their colour
// and a switch that shows or hides them, the line of its state (Sign In…)
// and the offer to sync its calendar (Turn On, Not Now); Add Calendar….
// Drawn as Mail's folders are (Sidebar.qml): headings in spaced capitals,
// rows without frames.
Item {
    id: root
    // state.sidebar and state.texts
    property var model: ({})
    property var texts: ({})
    // Add Calendar…: its two items (the window lists them).
    signal addCalendarRequested()
    // calendar.tasks.sidebar: the Tasks group (W1), its smart groups with
    // their counts and its lists with their colour, capsule and switch;
    // a click on a group or a list shows it in the Tasks view.
    property var tasks: ({})
    property bool tasksShown: false

    function px(n) { return Math.round(n * look.scale) }

    readonly property bool glyphs: actionStyle.iconFamily !== ""
    readonly property var accounts: model && model.accounts ? model.accounts : []

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + root.px(20)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: column
            x: root.px(12)
            y: root.px(10)
            width: flick.width - root.px(24)
            spacing: 0

            // What belongs to calendars — the month, invitations, the accounts
            // and Add Calendar… — is not shown beside the Tasks view: the
            // sidebar is then the tasks' alone.
            ColumnLayout {
                objectName: "calendarSidebarCalendars"
                visible: !root.tasksShown
                Layout.fillWidth: true
                spacing: 0

                MiniMonth {
                    objectName: "miniMonth"
                    Layout.fillWidth: true
                    mini: root.model ? root.model.miniMonth : null
                    texts: root.texts
                }

                // Invitations ▸ Unanswered: a click shows the unanswered
                // invitations (and again goes back to the view).
                Heading {
                    Layout.fillWidth: true
                    Layout.topMargin: root.px(18)
                    Layout.bottomMargin: root.px(6)
                    Layout.leftMargin: root.px(2)
                    text: root.model ? root.model.invitationsTitle || "" : ""
                    elide: Text.ElideRight
                }
                Rectangle {
                    id: unansweredRow
                    objectName: "calendarUnanswered"
                    Layout.fillWidth: true
                    Layout.preferredHeight: root.px(30)
                    radius: theme.radius
                    readonly property bool current: !!(root.model && root.model.unansweredSelected)
                    color: current ? look.selection : unansweredArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"
                    Accessible.role: Accessible.Button
                    Accessible.name: root.model ? root.model.unansweredLabel || "" : ""
                    Accessible.onPressAction: unansweredArea.toggle()
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.px(8)
                        anchors.rightMargin: root.px(8)
                        spacing: root.px(8)
                        Txt {
                            visible: root.glyphs
                            text: ""
                            font.family: actionStyle.iconFamily
                            color: unansweredRow.current ? theme.accent : look.dim
                            Layout.preferredWidth: root.px(16)
                        }
                        Txt {
                            Layout.fillWidth: true
                            text: root.model ? root.model.unansweredTitle || "" : ""
                            color: unansweredRow.current ? look.bright : theme.foreground
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            objectName: "calendarUnansweredCount"
                            visible: !!(root.model && root.model.unanswered > 0)
                            Layout.preferredWidth: Math.max(height, countText.implicitWidth + root.px(12))
                            Layout.preferredHeight: countText.implicitHeight + root.px(2)
                            radius: height / 2
                            color: theme.accent
                            Txt {
                                id: countText
                                anchors.centerIn: parent
                                text: root.model ? String(root.model.unanswered) : ""
                                color: theme.accentForeground
                                font.bold: true
                                font.pixelSize: root.px(11)
                            }
                        }
                    }
                    MouseArea {
                        id: unansweredArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        function toggle() {
                            calendar.action(root.model && root.model.unansweredSelected ? "clearFilter" : "showUnanswered")
                        }
                        onClicked: toggle()
                    }
                }

                // The accounts.
                Repeater {
                    model: root.accounts
                    delegate: ColumnLayout {
                        id: account
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 0

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: root.px(20)
                            Layout.bottomMargin: root.px(6)
                            Layout.leftMargin: root.px(2)
                            spacing: root.px(6)
                            Heading {
                                objectName: "calendarAccountName"
                                text: account.modelData.name
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.maximumWidth: implicitWidth
                            }
                            Pill {
                                visible: account.modelData.badge !== ""
                                text: account.modelData.badge
                                Layout.maximumWidth: root.px(80)
                            }
                            Item { Layout.fillWidth: true }
                        }

                        // A calendar: its colour, its name, its note
                        // ("default", "read only"); the switch shows or hides
                        // it (in the text look the check stands before it).
                        Repeater {
                            model: account.modelData.calendars
                            delegate: Rectangle {
                                id: cal
                                required property var modelData
                                objectName: "calendarRow"
                                Layout.fillWidth: true
                                Layout.preferredHeight: root.px(28)
                                radius: theme.radius
                                color: calArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"
                                readonly property color colour: modelData.color !== "" ? modelData.color : theme.accent
                                function toggle() { calendar.action("setVisible", { calendar: cal.modelData.id, visible: !cal.modelData.visible }) }
                                Accessible.role: Accessible.CheckBox
                                Accessible.name: modelData.tooltip !== "" ? modelData.tooltip : modelData.name
                                Accessible.checkable: true
                                Accessible.checked: modelData.visible
                                Accessible.onToggleAction: toggle()
                                Accessible.onPressAction: toggle()
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: root.px(8)
                                    anchors.rightMargin: root.px(6)
                                    spacing: root.px(8)
                                    Txt {
                                        visible: !actionStyle.icons
                                        text: cal.modelData.visible ? "[x]" : "[ ]"
                                        color: cal.modelData.visible ? theme.accent : look.dim
                                    }
                                    Rectangle {
                                        Layout.alignment: Qt.AlignVCenter
                                        Layout.preferredWidth: root.px(10)
                                        Layout.preferredHeight: root.px(10)
                                        radius: Math.round(2.5 * look.scale)
                                        color: cal.modelData.visible ? cal.colour : "transparent"
                                        border.width: 1
                                        border.color: cal.colour
                                    }
                                    Txt {
                                        text: cal.modelData.name
                                        color: cal.modelData.visible ? theme.foreground : look.dim
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                        Layout.maximumWidth: implicitWidth
                                        Layout.minimumWidth: Math.min(implicitWidth, root.px(48))
                                    }
                                    Txt {
                                        visible: cal.modelData.note !== ""
                                        text: cal.modelData.note
                                        color: look.dim
                                        font.pixelSize: root.px(11)
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                        Layout.maximumWidth: implicitWidth
                                    }
                                    Item { Layout.fillWidth: true }
                                    ToggleSwitch {
                                        objectName: "calendarSwitch"
                                        visible: actionStyle.icons
                                        checked: cal.modelData.visible
                                        clickable: false
                                        Layout.alignment: Qt.AlignVCenter
                                    }
                                }
                                MouseArea {
                                    id: calArea
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: cal.toggle()
                                }
                            }
                        }

                        // The account's state (it cannot be reached, it needs
                        // a sign-in) and Sign In….
                        ColumnLayout {
                            visible: account.modelData.stateLine !== ""
                            Layout.fillWidth: true
                            Layout.topMargin: root.px(6)
                            Layout.leftMargin: root.px(8)
                            spacing: root.px(6)
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: root.px(6)
                                Txt {
                                    text: root.glyphs ? "" : "!"
                                    font.family: root.glyphs ? actionStyle.iconFamily : Qt.application.font.family
                                    color: look.danger
                                    Layout.alignment: Qt.AlignTop
                                }
                                Txt {
                                    objectName: "calendarStateLine"
                                    text: account.modelData.stateLine
                                    color: look.dim
                                    font.pixelSize: root.px(11)
                                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                    Layout.fillWidth: true
                                }
                            }
                            KeyHint {
                                visible: account.modelData.offersSignIn
                                button: true
                                keys: ""
                                label: root.texts.signIn || ""
                                onActivated: calendar.action("signIn", { account: account.modelData.id })
                            }
                        }

                        // The offer to sync the account's calendar.
                        ColumnLayout {
                            visible: account.modelData.syncOffer !== ""
                            Layout.fillWidth: true
                            Layout.topMargin: root.px(6)
                            Layout.leftMargin: root.px(8)
                            spacing: root.px(6)
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: root.px(6)
                                Txt {
                                    visible: root.glyphs
                                    text: ""
                                    font.family: actionStyle.iconFamily
                                    color: look.dim
                                    Layout.alignment: Qt.AlignTop
                                }
                                Txt {
                                    objectName: "calendarSyncOffer"
                                    text: account.modelData.syncOffer
                                    color: look.dim
                                    font.pixelSize: root.px(11)
                                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                    Layout.fillWidth: true
                                }
                            }
                            RowLayout {
                                spacing: root.px(12)
                                KeyHint {
                                    button: true
                                    primary: true
                                    keys: ""
                                    label: root.texts.turnOn || ""
                                    onActivated: calendar.action("turnOnSync", { account: account.modelData.id })
                                }
                                KeyHint {
                                    button: true
                                    keys: ""
                                    label: root.texts.notNow || ""
                                    onActivated: calendar.action("dismissSyncOffer", { account: account.modelData.id })
                                }
                            }
                        }
                    }
                }

                // Add Calendar…
                Rectangle {
                    objectName: "calendarAddCalendar"
                    visible: !!(root.model && root.model.addCalendar)
                    Layout.fillWidth: true
                    Layout.topMargin: root.px(14)
                    Layout.preferredHeight: root.px(30)
                    radius: theme.radius
                    color: addArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"
                    Accessible.role: Accessible.Button
                    Accessible.name: root.model ? root.model.addCalendar || "" : ""
                    Accessible.onPressAction: root.addCalendarRequested()
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.px(8)
                        anchors.rightMargin: root.px(8)
                        spacing: root.px(8)
                        Txt {
                            text: "+"
                            color: theme.accent
                            font.bold: true
                        }
                        Txt {
                            text: root.model ? root.model.addCalendar || "" : ""
                            color: addArea.containsMouse ? look.bright : theme.foreground
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                    MouseArea {
                        id: addArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.addCalendarRequested()
                    }
                }
            }

            // Tasks: the smart groups, then Task Lists.
            Heading {
                objectName: "tasksHeading"
                visible: !!(root.tasks && root.tasks.heading)
                Layout.fillWidth: true
                Layout.topMargin: root.px(root.tasksShown ? 4 : 22)
                Layout.bottomMargin: root.px(6)
                Layout.leftMargin: root.px(2)
                text: root.tasks ? root.tasks.heading || "" : ""
                elide: Text.ElideRight
            }
            Repeater {
                model: root.tasks && root.tasks.groups ? root.tasks.groups : []
                delegate: Rectangle {
                    id: grp
                    required property var modelData
                    objectName: "tasksGroup_" + modelData.scope
                    Layout.fillWidth: true
                    Layout.preferredHeight: root.px(28)
                    radius: theme.radius
                    readonly property bool current: root.tasksShown && modelData.selected
                    color: current ? look.selection : grpArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.title
                    Accessible.onPressAction: calendar.action("tasksShow", { scope: grp.modelData.scope })
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.px(8)
                        anchors.rightMargin: root.px(8)
                        spacing: root.px(8)
                        Txt {
                            Layout.fillWidth: true
                            text: grp.modelData.title
                            color: grp.current ? look.bright : theme.foreground
                            elide: Text.ElideRight
                        }
                        Txt {
                            objectName: "tasksGroupCount"
                            visible: text !== ""
                            text: grp.modelData.count
                            color: grp.modelData.overdue ? look.danger : look.dim
                            font.pixelSize: root.px(11)
                        }
                    }
                    MouseArea {
                        id: grpArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: calendar.action("tasksShow", { scope: grp.modelData.scope })
                    }
                }
            }
            Heading {
                visible: !!(root.tasks && root.tasks.lists && root.tasks.lists.length > 0)
                Layout.fillWidth: true
                Layout.topMargin: root.px(14)
                Layout.bottomMargin: root.px(6)
                Layout.leftMargin: root.px(2)
                text: root.tasks ? root.tasks.listsHeading || "" : ""
                elide: Text.ElideRight
            }
            // A list: [x] or the switch shows or hides it; a click on its
            // name shows it.
            Repeater {
                model: root.tasks && root.tasks.lists ? root.tasks.lists : []
                delegate: Rectangle {
                    id: tl
                    required property var modelData
                    objectName: "tasksList"
                    Layout.fillWidth: true
                    Layout.preferredHeight: root.px(28)
                    radius: theme.radius
                    readonly property bool current: root.tasksShown && modelData.selected
                    readonly property color colour: modelData.color !== "" ? modelData.color : theme.accent
                    color: current ? look.selection : tlArea.containsMouse ? Qt.alpha(theme.foreground, 0.05) : "transparent"
                    function toggle() { calendar.action("tasksSetVisible", { list: tl.modelData.id, visible: !tl.modelData.visible }) }
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.title
                    Accessible.onPressAction: calendar.action("tasksShow", { scope: tl.modelData.scope })
                    Accessible.onToggleAction: toggle()
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.px(8)
                        anchors.rightMargin: root.px(6)
                        spacing: root.px(6)
                        Txt {
                            objectName: "tasksListCheck"
                            visible: !actionStyle.icons
                            text: tl.modelData.visible ? "[x]" : "[ ]"
                            color: tl.modelData.visible ? theme.accent : look.dim
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tl.toggle() }
                        }
                        Rectangle {
                            Layout.alignment: Qt.AlignVCenter
                            Layout.preferredWidth: root.px(10)
                            Layout.preferredHeight: root.px(10)
                            radius: width / 2
                            color: tl.modelData.visible ? tl.colour : "transparent"
                            border.width: 1
                            border.color: tl.colour
                        }
                        Txt {
                            text: tl.modelData.title
                            color: tl.current ? look.bright : tl.modelData.visible ? theme.foreground : look.dim
                            objectName: "tasksListTitle"
                            elide: Text.ElideRight
                            // The name has the row's room before the
                            // capsule: the capsules stand in a column
                            // at the count.
                            Layout.fillWidth: true
                            Layout.minimumWidth: Math.min(implicitWidth, root.px(96))
                        }
                        Pill {
                            visible: tl.modelData.capsule !== ""
                            text: tl.modelData.capsule
                            Layout.maximumWidth: root.px(80)
                        }
                        Txt {
                            visible: text !== ""
                            text: tl.modelData.count
                            color: look.dim
                            font.pixelSize: root.px(11)
                        }
                        ToggleSwitch {
                            objectName: "tasksListSwitch"
                            visible: actionStyle.icons
                            checked: tl.modelData.visible
                            onToggled: tl.toggle()
                            Layout.alignment: Qt.AlignVCenter
                        }
                    }
                    MouseArea {
                        id: tlArea
                        anchors.fill: parent
                        z: -1
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: calendar.action("tasksShow", { scope: tl.modelData.scope })
                    }
                }
            }
        }
    }
}
