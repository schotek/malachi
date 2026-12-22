// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A task's detail (W3, ui/internal/tasks/detail.go): a card beside the
// task's row or line, as the event's detail. Its rows are
// `calendar.taskDetail` (gobridge/tasks_detail.go): the check and the
// title, the list, the due date, the reminder, the repeat, the notes with
// their links, the message and the Board's case it came from, and Edit,
// Show in Mail and Delete. Every text is plain and the bridge's. The keys
// are tasks.KeyFor's through the page: Enter edits, Delete deletes, Space
// marks it done, Escape closes.
Rectangle {
    id: root
    // calendar.taskDetail
    property var detail: ({})
    property real maxHeight: 600

    readonly property var texts: detail.texts || ({})
    // The keys of tasks.Keys the card names, as the event's detail does.
    readonly property var keyNames: ({ edit: "Enter", remove: "Delete", close: "Esc" })

    function px(n) { return Math.round(n * look.scale) }

    implicitWidth: px(420)
    implicitHeight: Math.min(maxHeight, column.implicitHeight + px(28))
    radius: theme.radius
    color: look.raised
    border.width: 1
    border.color: look.line
    clip: true

    // A click on the card is the card's.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function (wheel) { wheel.accepted = true }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight + root.px(28)
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: column
            x: root.px(14)
            y: root.px(14)
            width: flick.width - root.px(28)
            spacing: root.px(10)

            // The check, the title, and the way out.
            RowLayout {
                Layout.fillWidth: true
                spacing: root.px(10)
                Txt {
                    objectName: "taskDetailCheck"
                    Layout.alignment: Qt.AlignTop
                    text: root.detail.cancelled ? "[-]" : root.detail.checked ? "[x]" : "[ ]"
                    color: root.detail.checked ? theme.accent : theme.foreground
                    opacity: root.detail.canToggle ? 1 : 0.5
                    Accessible.role: Accessible.CheckBox
                    Accessible.checkable: true
                    Accessible.checked: !!root.detail.checked
                    Accessible.name: root.detail.title || ""
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -root.px(4)
                        enabled: !!root.detail.canToggle
                        cursorShape: Qt.PointingHandCursor
                        onClicked: calendar.action("taskDetailToggle")
                    }
                }
                Txt {
                    objectName: "taskDetailTitle"
                    Layout.fillWidth: true
                    text: root.detail.title || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: root.px(15)
                    font.strikeout: !!root.detail.checked || !!root.detail.cancelled
                    wrapMode: Text.Wrap
                }
                KeyHint {
                    objectName: "taskDetailClose"
                    Layout.alignment: Qt.AlignTop
                    action: "calClose"
                    keys: root.keyNames.close
                    label: qsTr("Close")
                    onActivated: calendar.action("taskDetailClose")
                }
            }

            Txt {
                objectName: "taskDetailReadOnly"
                visible: text !== ""
                Layout.fillWidth: true
                text: root.detail.readOnly || ""
                color: look.dim
                font.pixelSize: root.px(11)
                wrapMode: Text.Wrap
            }

            // The rows: a label and what it says.
            Repeater {
                model: root.detail.rows || []
                delegate: RowLayout {
                    required property var modelData
                    objectName: "taskDetailRow"
                    Layout.fillWidth: true
                    spacing: root.px(10)
                    Txt {
                        Layout.preferredWidth: root.px(100)
                        Layout.alignment: Qt.AlignTop
                        text: modelData.label
                        color: look.dim
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        visible: modelData.color !== ""
                        Layout.alignment: Qt.AlignVCenter
                        Layout.preferredWidth: root.px(8)
                        Layout.preferredHeight: root.px(8)
                        radius: width / 2
                        color: modelData.color !== "" ? modelData.color : "transparent"
                    }
                    Txt {
                        Layout.fillWidth: true
                        text: modelData.value
                        color: modelData.warn ? look.danger : theme.foreground
                        wrapMode: Text.Wrap
                    }
                }
            }

            Txt {
                visible: text !== ""
                Layout.fillWidth: true
                text: root.detail.subtasks || ""
                color: look.dim
                wrapMode: Text.Wrap
            }

            // The notes, as plain text that can be selected; its links
            // under them.
            ColumnLayout {
                visible: (root.detail.notes || "") !== ""
                Layout.fillWidth: true
                spacing: root.px(4)
                Txt {
                    text: root.detail.notesLabel || ""
                    color: look.dim
                }
                Flickable {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(notes.implicitHeight, root.px(200))
                    contentWidth: width
                    contentHeight: notes.implicitHeight
                    clip: true
                    interactive: contentHeight > height
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    TextEdit {
                        id: notes
                        objectName: "taskDetailNotes"
                        width: parent.width
                        text: root.detail.notes || ""
                        textFormat: TextEdit.PlainText
                        readOnly: true
                        selectByMouse: true
                        activeFocusOnPress: false
                        wrapMode: TextEdit.Wrap
                        color: theme.foreground
                        selectionColor: look.selection
                        selectedTextColor: look.bright
                        font.family: "monospace"
                        font.pixelSize: root.px(13)
                    }
                }
                Repeater {
                    model: root.detail.links || []
                    delegate: Txt {
                        required property var modelData
                        objectName: "taskDetailLink"
                        Layout.fillWidth: true
                        text: modelData
                        color: theme.accent
                        font.underline: linkArea.containsMouse
                        elide: Text.ElideMiddle
                        MouseArea {
                            id: linkArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: calendar.action("taskDetailOpenLink", { url: modelData })
                        }
                    }
                }
            }

            // The message it came from.
            ColumnLayout {
                objectName: "taskDetailMessage"
                visible: !!root.detail.message
                Layout.fillWidth: true
                spacing: root.px(2)
                Txt {
                    text: root.detail.message ? root.detail.message.label : ""
                    color: look.dim
                }
                Txt {
                    Layout.fillWidth: true
                    text: root.detail.message ? root.detail.message.subject : ""
                    color: theme.foreground
                    elide: Text.ElideRight
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.detail.message ? root.detail.message.line : ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                    elide: Text.ElideRight
                }
                // Malachi Mail keeps no copy of the message: Show in Mail
                // is not offered, and this says why.
                Txt {
                    objectName: "taskDetailMessageNote"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.detail.message ? (root.detail.message.note || "") : ""
                    color: look.dim
                    font.italic: true
                    font.pixelSize: root.px(11)
                    wrapMode: Text.Wrap
                }
            }
            // The Board's case it belongs to.
            ColumnLayout {
                objectName: "taskDetailCase"
                visible: !!root.detail.case
                Layout.fillWidth: true
                spacing: root.px(2)
                Txt {
                    text: root.detail.case ? root.detail.case.label : ""
                    color: look.dim
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Pill {
                        visible: text !== ""
                        text: root.detail.case ? root.detail.case.state : ""
                    }
                    Txt {
                        Layout.fillWidth: true
                        text: root.detail.case ? root.detail.case.subject : ""
                        color: root.detail.case && root.detail.case.done ? look.dim : theme.foreground
                        elide: Text.ElideRight
                    }
                }
            }

            Txt {
                visible: !!root.detail.loading
                text: "…"
                color: look.dim
            }
            Txt {
                objectName: "taskDetailFailed"
                visible: text !== ""
                Layout.fillWidth: true
                text: root.detail.failed || ""
                color: look.danger
                wrapMode: Text.Wrap
            }

            Flow {
                objectName: "taskDetailFooter"
                Layout.fillWidth: true
                Layout.topMargin: root.px(4)
                spacing: root.px(actionStyle.icons ? 8 : 20)
                KeyHint {
                    objectName: "taskDetailEdit"
                    visible: !!root.detail.canEdit
                    button: true
                    primary: true
                    action: "calEdit"
                    keys: root.keyNames.edit
                    label: root.texts.edit || ""
                    onActivated: calendar.action("taskDetailEdit")
                }
                KeyHint {
                    objectName: "taskDetailShowInMail"
                    visible: !!root.detail.canShowInMail
                    button: true
                    action: "calInvitation"
                    keys: ""
                    label: root.texts.showInMail || ""
                    onActivated: calendar.action("taskDetailShowInMail")
                }
                KeyHint {
                    objectName: "taskDetailDelete"
                    visible: !!root.detail.canDelete
                    button: true
                    destructive: true
                    action: "calRemove"
                    keys: root.keyNames.remove
                    label: root.texts.delete || ""
                    onActivated: calendar.action("taskDetailDelete")
                }
            }
        }
    }
}
