// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The event's detail (calendar_detail.go, event_detail.blp): a card beside
// the occurrence that was clicked, as the GTK client's popover. Its rows
// are `calendar.detail` (app/calendarbridge.h): the calendar with its
// colour and the account's kind, the title, the time, the repeat, the
// place, the video call, the organiser and the attendees with their
// answers and the "You: …" choices, the alerts, the notes with their
// links, Show Invitation in Mail, and Edit, Remove and Find Another Time.
// Every text is plain and the bridge's. The keys are the calendar's own
// (calendar.KeyFor through the page): Enter edits, Delete removes, Escape
// closes; CalendarPage places the card and closes it on a click beside it.
Rectangle {
    id: root
    // calendar.detail
    property var detail: ({})
    // The highest the card may be (the page's room).
    property real maxHeight: 600

    readonly property var texts: detail.texts || ({})
    readonly property bool busy: !!detail.busy
    readonly property bool loaded: !!detail.loaded
    // The keys of calendar.KeyFor in the popover (calendar_keys.go), as
    // the hints show them.
    readonly property var keyNames: ({ edit: "Enter", remove: "Delete", close: "Esc" })

    function px(n) { return Math.round(n * look.scale) }

    implicitWidth: px(460)
    implicitHeight: Math.min(maxHeight, column.implicitHeight + px(28))
    radius: theme.radius
    color: look.raised
    border.width: 1
    border.color: look.line
    clip: true

    // A click on the card is the card's: nothing under it is reached, and
    // the page does not take it for a click beside the card.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function (wheel) { wheel.accepted = true }
    }

    // A row: its icon (a glyph of the icons' font, when there is one)
    // and what it says.
    component DetailRow: RowLayout {
        id: row
        property string glyph: ""
        default property alias content: body.data
        Layout.fillWidth: true
        spacing: Math.round(10 * look.scale)
        Txt {
            visible: actionStyle.iconFamily !== ""
            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: Math.round(16 * look.scale)
            Layout.topMargin: Math.round(1 * look.scale)
            text: row.glyph
            font.family: actionStyle.iconFamily
            color: look.dim
            horizontalAlignment: Text.AlignHCenter
        }
        ColumnLayout {
            id: body
            Layout.fillWidth: true
            spacing: Math.round(4 * look.scale)
        }
    }

    Flickable {
        id: flick
        objectName: "calendarDetailFlick"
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

            // The calendar: its swatch, its name, the account's kind; and
            // the way out.
            RowLayout {
                Layout.fillWidth: true
                spacing: root.px(6)
                Rectangle {
                    visible: (root.detail.color || "") !== ""
                    Layout.preferredWidth: root.px(10)
                    Layout.preferredHeight: root.px(10)
                    Layout.alignment: Qt.AlignVCenter
                    radius: width / 2
                    color: root.detail.color || theme.accent
                }
                Txt {
                    objectName: "calendarDetailCalendar"
                    Layout.fillWidth: true
                    text: root.detail.calendarLine || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                    elide: Text.ElideRight
                }
                Rectangle {
                    visible: (root.detail.badge || "") !== ""
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: badgeText.implicitWidth + root.px(10)
                    Layout.preferredHeight: badgeText.implicitHeight + root.px(2)
                    radius: height / 2
                    color: Qt.alpha(theme.foreground, 0.1)
                    Txt {
                        id: badgeText
                        anchors.centerIn: parent
                        text: root.detail.badge || ""
                        color: look.dim
                        font.pixelSize: root.px(9)
                        font.bold: true
                    }
                }
                KeyHint {
                    objectName: "calendarDetailClose"
                    Layout.alignment: Qt.AlignVCenter
                    action: "calClose"
                    keys: root.keyNames.close
                    label: qsTr("Close")
                    onActivated: calendar.action("closeDetail")
                }
            }

            Txt {
                objectName: "calendarDetailTitle"
                Layout.fillWidth: true
                text: root.detail.title || ""
                color: look.bright
                font.bold: true
                font.pixelSize: root.px(16)
                wrapMode: Text.Wrap
            }

            DetailRow {
                glyph: "" // clock-o
                visible: (root.detail.time || "") !== ""
                Txt {
                    objectName: "calendarDetailTime"
                    Layout.fillWidth: true
                    text: root.detail.time || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
                Txt {
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.detail.time2 || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                }
            }
            DetailRow {
                glyph: "" // repeat
                visible: (root.detail.recurrence || "") !== ""
                Txt {
                    objectName: "calendarDetailRecurrence"
                    Layout.fillWidth: true
                    text: root.detail.recurrence || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
            }
            DetailRow {
                glyph: "" // map-marker
                visible: (root.detail.location || "") !== ""
                TextEdit {
                    objectName: "calendarDetailLocation"
                    Layout.fillWidth: true
                    text: root.detail.location || ""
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
            DetailRow {
                glyph: "" // video-camera
                visible: (root.detail.videoCall || "") !== ""
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    KeyHint {
                        objectName: "calendarDetailJoin"
                        button: true
                        action: "calJoin"
                        keys: ""
                        label: root.texts.joinVideoCall || ""
                        enabled_: !root.busy
                        onActivated: calendar.action("detailJoinVideoCall")
                    }
                    Txt {
                        visible: text !== ""
                        Layout.fillWidth: true
                        text: root.detail.videoHost || ""
                        color: look.dim
                        elide: Text.ElideRight
                    }
                }
            }
            DetailRow {
                glyph: "" // users
                visible: (root.detail.peopleLine || "") !== "" || !!root.detail.canRespond
                Txt {
                    objectName: "calendarDetailPeople"
                    visible: text !== ""
                    Layout.fillWidth: true
                    text: root.detail.peopleLine || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
                // Every attendee with the answer's mark.
                Repeater {
                    model: root.detail.attendees || []
                    delegate: RowLayout {
                        id: person
                        required property var modelData
                        objectName: "calendarDetailAttendee"
                        Layout.fillWidth: true
                        spacing: root.px(6)
                        readonly property var mark: {
                            switch (modelData.response) {
                            case "accepted": return { glyph: "✓", color: theme.colors.green || theme.accent }
                            case "declined": return { glyph: "✕", color: theme.colors.red || look.danger }
                            case "tentative": return { glyph: "?", color: theme.colors.orange || theme.colors.yellow || theme.accent }
                            case "delegated": return { glyph: "→", color: look.dim }
                            }
                            return { glyph: "?", color: look.dim }
                        }
                        Txt {
                            Layout.preferredWidth: root.px(14)
                            text: person.mark.glyph
                            color: person.mark.color
                            font.bold: true
                            horizontalAlignment: Text.AlignHCenter
                            TipArea {
                                anchors.fill: parent
                                tip: person.modelData.responseText || ""
                            }
                        }
                        Txt {
                            Layout.fillWidth: person.modelData.extra === ""
                            Layout.maximumWidth: column.width - root.px(40)
                            text: person.modelData.name
                            color: person.modelData.me ? look.bright : theme.foreground
                            font.bold: !!person.modelData.me
                            elide: Text.ElideRight
                            TipArea {
                                anchors.fill: parent
                                tip: person.modelData.address || ""
                            }
                        }
                        Txt {
                            visible: text !== ""
                            Layout.fillWidth: true
                            text: person.modelData.extra || ""
                            color: look.dim
                            font.pixelSize: root.px(11)
                            elide: Text.ElideRight
                        }
                    }
                }
                KeyHint {
                    objectName: "calendarDetailShowAll"
                    visible: label !== ""
                    button: true
                    action: "calShowAll"
                    keys: ""
                    label: root.detail.showAll || ""
                    onActivated: calendar.action("detailShowAllAttendees")
                }
                // You: Accepted, and the answers to choose (the GTK
                // client's menu button and its items).
                ColumnLayout {
                    objectName: "calendarDetailRespond"
                    visible: !!root.detail.canRespond
                    Layout.fillWidth: true
                    Layout.topMargin: root.px(4)
                    spacing: root.px(6)
                    Txt {
                        objectName: "calendarDetailResponse"
                        Layout.fillWidth: true
                        text: root.detail.responseTitle || ""
                        color: look.bright
                        elide: Text.ElideRight
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: root.px(actionStyle.icons ? 6 : 16)
                        Repeater {
                            model: root.detail.responses || []
                            delegate: CalendarChoice {
                                required property var modelData
                                objectName: "calendarDetailRespond_" + modelData.response
                                text: modelData.title
                                chosen: root.detail.myResponse === modelData.response
                                enabled_: !root.busy
                                onActivated: calendar.action("detailRespond", { response: modelData.response, withoutReply: false })
                            }
                        }
                    }
                    KeyHint {
                        objectName: "calendarDetailDeclineWithoutReply"
                        visible: label !== ""
                        keys: ""
                        label: root.texts.declineWithoutReply || ""
                        enabled_: !root.busy
                        onActivated: calendar.action("detailRespond", { response: "declined", withoutReply: true })
                    }
                }
            }
            DetailRow {
                glyph: "" // bell
                visible: (root.detail.alerts || "") !== ""
                Txt {
                    objectName: "calendarDetailAlerts"
                    Layout.fillWidth: true
                    text: root.detail.alerts || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
            }
            DetailRow {
                glyph: "" // file-text
                visible: (root.detail.notes || "") !== ""
                // The notes: plain text to select, its links (the daemon's
                // ranges, UTF-16) underlined in the accent and opened by a
                // click. No markup is built of the organiser's text.
                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(notes.contentHeight, root.px(220))
                    clip: true
                    Flickable {
                        id: notesFlick
                        anchors.fill: parent
                        contentWidth: width
                        contentHeight: notes.contentHeight
                        interactive: contentHeight > height
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        TextEdit {
                            id: notes
                            objectName: "calendarDetailNotes"
                            width: notesFlick.width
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

                            readonly property var links: root.detail.links || []
                            // Under each link a line per line of text it
                            // spans: [{x, y, width}].
                            property var underlines: []
                            function measure() {
                                const out = []
                                for (let i = 0; i < links.length; ++i) {
                                    const l = links[i]
                                    if (l.start < 0 || l.end > text.length || l.end <= l.start)
                                        continue
                                    let seg = null
                                    for (let p = l.start; p < l.end; ++p) {
                                        const a = positionToRectangle(p)
                                        const b = positionToRectangle(p + 1)
                                        const right = b.y === a.y ? b.x : a.x + a.width
                                        if (seg && seg.y === a.y) {
                                            seg.width = Math.max(seg.width, right - seg.x)
                                        } else {
                                            seg = { x: a.x, y: a.y, width: Math.max(1, right - a.x), bottom: a.y + a.height - 1 }
                                            out.push(seg)
                                        }
                                    }
                                }
                                underlines = out
                            }
                            // The link under a point, -1 none.
                            function linkAt(x, y) {
                                const p = positionAt(x, y)
                                for (let i = 0; i < links.length; ++i) {
                                    const l = links[i]
                                    if (p < l.start || p >= l.end)
                                        continue
                                    const r = positionToRectangle(p)
                                    if (y >= r.y && y <= r.y + r.height)
                                        return i
                                }
                                return -1
                            }
                            property int hovered: -1
                            onTextChanged: Qt.callLater(measure)
                            onLinksChanged: Qt.callLater(measure)
                            onWidthChanged: Qt.callLater(measure)
                            Component.onCompleted: Qt.callLater(measure)

                            Repeater {
                                model: notes.underlines
                                delegate: Rectangle {
                                    required property var modelData
                                    x: modelData.x
                                    y: modelData.bottom
                                    width: modelData.width
                                    height: Math.max(1, root.px(1))
                                    color: theme.accent
                                }
                            }
                            HoverHandler {
                                cursorShape: notes.hovered >= 0 ? Qt.PointingHandCursor : Qt.IBeamCursor
                                onPointChanged: notes.hovered = notes.linkAt(point.position.x, point.position.y)
                                onHoveredChanged: if (!hovered) notes.hovered = -1
                            }
                            TapHandler {
                                onTapped: function (point) {
                                    const i = notes.linkAt(point.position.x, point.position.y)
                                    if (i >= 0 && notes.selectedText === "")
                                        calendar.action("detailOpenLink", { url: notes.links[i].url })
                                }
                            }
                        }
                    }
                }
            }
            DetailRow {
                glyph: "" // envelope
                visible: !!root.detail.showInvitation
                KeyHint {
                    objectName: "calendarDetailInvitation"
                    button: true
                    action: "calInvitation"
                    keys: ""
                    label: root.texts.showInvitation || ""
                    onActivated: calendar.action("detailShowInvitation")
                }
            }

            Txt {
                objectName: "calendarDetailLoading"
                visible: !!root.detail.loading
                text: "…"
                color: look.dim
            }

            // Edit, Remove, ✦ Find Another Time and ✦ Ask about This Event
            // (calendar_detail.go fillAssistant).
            Flow {
                objectName: "calendarDetailFooter"
                visible: !!root.detail.canEdit || !!root.detail.canRemove || calendarDetailAsk.visible
                Layout.fillWidth: true
                Layout.topMargin: root.px(4)
                spacing: root.px(actionStyle.icons ? 8 : 20)
                KeyHint {
                    objectName: "calendarDetailEdit"
                    visible: !!root.detail.canEdit
                    button: true
                    primary: true
                    action: "calEdit"
                    keys: root.keyNames.edit
                    label: root.texts.edit || ""
                    enabled_: !root.busy
                    onActivated: calendar.action("detailEdit")
                }
                KeyHint {
                    objectName: "calendarDetailRemove"
                    visible: !!root.detail.canRemove
                    button: true
                    destructive: true
                    action: "calRemove"
                    keys: root.keyNames.remove
                    label: root.texts.remove || ""
                    enabled_: !root.busy
                    onActivated: calendar.action("detailRemove")
                }
                KeyHint {
                    objectName: "calendarDetailFindTime"
                    visible: !!root.detail.canEdit && label !== ""
                    action: "calFindTime"
                    keys: ""
                    label: root.texts.findAnotherTime || ""
                    enabled_: !root.busy
                    onActivated: calendar.action("detailFindAnotherTime")
                }
                // While the Assistant's panel exists: the panel beside the
                // Calendar with the question about this event in its field.
                KeyHint {
                    id: calendarDetailAsk
                    objectName: "calendarDetailAsk"
                    visible: !!root.detail.canAsk && assistant.panel.shown === true && label !== ""
                    action: "assistant"
                    keys: ""
                    label: root.texts.askAboutEvent || ""
                    enabled_: !root.busy
                    onActivated: calendar.action("detailAsk")
                }
            }

            Txt {
                objectName: "calendarDetailError"
                visible: text !== ""
                Layout.fillWidth: true
                text: root.detail.error || ""
                color: look.danger
                wrapMode: Text.Wrap
            }
        }
    }
}
