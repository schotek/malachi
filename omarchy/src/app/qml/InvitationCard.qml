// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The invitation card of a message on display (window/invitation_card.go,
// invitation_card.blp): above the headers of the reading pane and of a
// message window (MessageView), under the header row of a conversation's
// card, inside what folds (ConversationCard); never in an attached
// message. It shows the parsed calendar part of message.get, never HTML:
// everything it draws is `calendar.invitation(handle)`
// (app/calendarbridge.h, "Invitation cards in Mail"), translated plain text
// of the GTK client's ui/internal/calendar, and every button is an action
// of the bridge (cardRespond, cardPropose, …).
//
// `source` is the message it shows ({accountId, messageId, loaded, card,
// partId}: ReaderController::invitation, a conversation row's
// `invitation`); the card is opened under `handle` (unique per place:
// "reader", "window:<account>/<message>/", "conv:<message>") while the
// message has a card, kept while the same message's message.get has not
// answered again (GTK showCard), and closed for another message without
// one and when the view goes. `shown`: the bridge's mode is not "none"
// (the window then gives the calendar part no attachment chip).
//
// The answers have no keys: every letter of the reading pane is taken
// (keytable), so they are buttons in the mouse's look and clickable names
// in the text look, as the event detail's answers.
Rectangle {
    id: root
    property string handle: ""
    property var source: ({})

    function px(n) { return Math.round(n * look.scale) }

    // --- the bridge's state of the handle ---------------------------------------------

    property var st: ({})
    function refresh() { root.st = root.handle !== "" ? calendar.invitation(root.handle) : ({}) }
    Connections {
        target: calendar
        function onInvitationChanged(h) {
            if (h === root.handle)
                root.refresh()
        }
    }

    readonly property string mode: root.st.mode || ""
    readonly property bool shown: mode === "full" || mode === "reply" || mode === "cancelled"
    readonly property bool full: mode === "full"
    readonly property bool reply: mode === "reply"
    readonly property bool busy: !!root.st.busy
    readonly property var texts: root.st.texts || ({})
    readonly property var target: root.st.target || ({})
    readonly property var propose: root.st.propose || ({})

    // --- opening and closing (invitationCard.showMessage / clear) ---------------------

    // What cardOpen was sent last ("" while closed) and the message of it.
    property string openKey: ""
    property string openMessage: ""
    property bool ready: false
    function sync() {
        if (!root.ready || root.handle === "")
            return
        const src = root.source || ({})
        const msg = src.accountId && src.messageId ? src.accountId + "/" + src.messageId : ""
        const card = src.card || null
        if (msg !== "" && card && Object.keys(card).length > 0) {
            const args = { handle: root.handle, accountId: src.accountId, messageId: src.messageId, card: card,
                           partId: src.partId || "" }
            const key = JSON.stringify(args)
            if (key === root.openKey)
                return
            root.openKey = key
            root.openMessage = msg
            if (!calendar.action("cardOpen", args))
                root.closeCard()
            return
        }
        // A render before message.get answered again: the card stays.
        if (msg !== "" && msg === root.openMessage && !src.loaded)
            return
        root.closeCard()
    }
    function closeCard() {
        if (root.openKey === "" && root.openMessage === "")
            return
        root.openKey = ""
        root.openMessage = ""
        calendar.action("cardClose", { handle: root.handle })
        root.refresh()
    }
    function act(name, args) {
        const a = args || ({})
        a.handle = root.handle
        calendar.action(name, a)
    }
    onSourceChanged: sync()
    Component.onCompleted: {
        root.ready = true
        root.refresh()
        root.sync()
    }
    Component.onDestruction: {
        if (root.openKey !== "" || root.openMessage !== "")
            calendar.action("cardClose", { handle: root.handle })
    }

    // --- colours (style/calendar_card.go) ---------------------------------------------

    // The pill's colour: an invitation blue, an update orange, a
    // cancellation red, a reply grey (widget/pill.go SetInvitationPill).
    function kindColor(kind) {
        switch (kind) {
        case "update": return theme.colors.orange || theme.colors.yellow || theme.accent
        case "cancelled": return theme.colors.red || look.danger
        case "reply": return look.dim
        }
        return theme.colors.blue || theme.accent
    }
    // @warning_color: a conflict, the organiser warning.
    readonly property color warning: theme.colors.orange || theme.colors.yellow || look.danger

    // --- "YYYY-MM-DDTHH:MM" of the Propose New Time… popover --------------------------

    function two(n) { return (n < 10 ? "0" : "") + n }
    function parts(v) {
        const m = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})$/.exec(v || "")
        return m ? { y: parseInt(m[1], 10), mo: parseInt(m[2], 10), d: parseInt(m[3], 10),
                     h: parseInt(m[4], 10), mi: parseInt(m[5], 10) } : null
    }
    function joined(p) { return p.y + "-" + two(p.mo) + "-" + two(p.d) + "T" + two(p.h) + ":" + two(p.mi) }
    // A day stepped by n (‹ ›), the hour or the minute set.
    function stepped(v, what, n) {
        const p = parts(v)
        if (!p)
            return v
        if (what === "day") {
            const d = new Date(p.y, p.mo - 1, p.d + n)
            p.y = d.getFullYear()
            p.mo = d.getMonth() + 1
            p.d = d.getDate()
        } else if (what === "date") {
            const q = /^(\d{4})-(\d{2})-(\d{2})$/.exec(n)
            if (!q)
                return v
            p.y = parseInt(q[1], 10)
            p.mo = parseInt(q[2], 10)
            p.d = parseInt(q[3], 10)
        } else if (what === "hour") {
            p.h = n
        } else {
            p.mi = n
        }
        return joined(p)
    }
    // Every change of a field: the draft to the bridge (cardProposeDraft).
    function draft(which, value) {
        root.act("cardProposeDraft", { start: which === "start" ? value : (root.propose.start || ""),
                                       end: which === "end" ? value : (root.propose.end || "") })
    }

    visible: shown
    implicitHeight: shown ? row.implicitHeight + px(20) : 0
    radius: theme.radius
    color: look.raised
    border.width: 1
    border.color: look.line

    // --- pieces ----------------------------------------------------------------------

    // A small menu (the Decline split button's, Change Response's, the
    // "Add to:" popup's): rows [{title, checked (undefined: no check
    // column), color, separator}], a click picks one.
    component CardMenu: Popup {
        id: menu
        property var rows: []
        signal picked(int index)
        padding: Math.round(4 * look.scale)
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: theme.radius
            color: look.raised
            border.width: 1
            border.color: look.line
        }
        contentItem: ColumnLayout {
            spacing: 0
            Repeater {
                model: menu.rows
                delegate: Item {
                    id: entry
                    required property var modelData
                    required property int index
                    objectName: "invitationMenuRow"
                    Layout.fillWidth: true
                    implicitWidth: entryLine.implicitWidth + Math.round(20 * look.scale)
                    implicitHeight: modelData.separator ? Math.round(9 * look.scale) : Math.round(28 * look.scale)
                    Rectangle {
                        visible: !!entry.modelData.separator
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        height: 1
                        color: look.line
                    }
                    Rectangle {
                        visible: !entry.modelData.separator
                        anchors.fill: parent
                        radius: theme.radius
                        color: entryArea.containsMouse ? look.selection : "transparent"
                    }
                    RowLayout {
                        id: entryLine
                        visible: !entry.modelData.separator
                        anchors.fill: parent
                        anchors.leftMargin: Math.round(10 * look.scale)
                        anchors.rightMargin: Math.round(10 * look.scale)
                        spacing: Math.round(8 * look.scale)
                        Txt {
                            visible: entry.modelData.checked !== undefined
                            Layout.preferredWidth: Math.round(14 * look.scale)
                            text: entry.modelData.checked ? "✓" : ""
                            color: theme.accent
                            font.bold: true
                        }
                        Rectangle {
                            visible: (entry.modelData.color || "") !== ""
                            Layout.preferredWidth: Math.round(10 * look.scale)
                            Layout.preferredHeight: Math.round(10 * look.scale)
                            radius: width / 2
                            color: entry.modelData.color || "transparent"
                        }
                        Txt {
                            Layout.fillWidth: true
                            text: entry.modelData.title || ""
                            color: entryArea.containsMouse ? look.bright : theme.foreground
                            elide: Text.ElideRight
                        }
                    }
                    MouseArea {
                        id: entryArea
                        enabled: !entry.modelData.separator
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            menu.close()
                            menu.picked(entry.index)
                        }
                    }
                }
            }
        }
    }

    // A grey caption line (fillLines).
    component Caption: Txt {
        Layout.fillWidth: true
        color: look.dim
        font.pixelSize: Math.round(11 * look.scale)
        wrapMode: Text.Wrap
    }

    // The ▾ of a split button (Decline's menu): a narrow button in the
    // mouse's look, the arrow as a hint in the text look.
    component MenuArrow: Item {
        id: arrow
        property bool enabled_: true
        signal activated()
        implicitWidth: actionStyle.icons ? arrowButton.implicitWidth : arrowHint.implicitWidth
        implicitHeight: actionStyle.icons ? arrowButton.implicitHeight : arrowHint.implicitHeight
        PushButton {
            id: arrowButton
            visible: actionStyle.icons
            anchors.fill: parent
            square: true
            text: "▾"
            tip: translator.plain(qsTr("More Actions"))
            enabled: arrow.enabled_
            onClicked: arrow.activated()
        }
        KeyHint {
            id: arrowHint
            visible: !actionStyle.icons
            anchors.fill: parent
            keys: ""
            label: "▾"
            tip: translator.plain(qsTr("More Actions"))
            enabled_: arrow.enabled_
            onActivated: arrow.activated()
        }
    }

    // A start or an end of Propose New Time… (invitation_card.go
    // timePicker): the day between ‹ › (a click on it: the month to pick
    // from), the hour and the minute (step 5), as the event editor's.
    component TimePicker: RowLayout {
        id: picker
        property string which: "start"
        readonly property string value: which === "start" ? (root.propose.start || "") : (root.propose.end || "")
        readonly property string dayLabel: which === "start" ? (root.propose.startDay || "") : (root.propose.endDay || "")
        readonly property var p: root.parts(value)
        spacing: Math.round(4 * look.scale)
        PushButton {
            objectName: "invitationPropose_" + picker.which + "Previous"
            text: "‹"
            square: true
            frameless: true
            implicitHeight: Math.round(30 * look.scale)
            onClicked: root.draft(picker.which, root.stepped(picker.value, "day", -1))
        }
        Txt {
            objectName: "invitationPropose_" + picker.which + "Day"
            Layout.preferredWidth: Math.round(150 * look.scale)
            text: picker.dayLabel
            color: look.bright
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    if (!picker.p)
                        return
                    datePopup.which = picker.which
                    datePopup.date = picker.p.y + "-" + root.two(picker.p.mo) + "-" + root.two(picker.p.d)
                    datePopup.parent = parent
                    datePopup.y = parent.height
                    datePopup.open()
                }
            }
        }
        PushButton {
            objectName: "invitationPropose_" + picker.which + "Next"
            text: "›"
            square: true
            frameless: true
            implicitHeight: Math.round(30 * look.scale)
            onClicked: root.draft(picker.which, root.stepped(picker.value, "day", 1))
        }
        EventNumberField {
            objectName: "invitationPropose_" + picker.which + "Hour"
            value: picker.p ? picker.p.h : 0
            from: 0
            to: 23
            step: 1
            onChosen: function (v) { root.draft(picker.which, root.stepped(picker.value, "hour", v)) }
        }
        Txt {
            text: ":"
            color: look.dim
        }
        EventNumberField {
            objectName: "invitationPropose_" + picker.which + "Minute"
            value: picker.p ? picker.p.mi : 0
            from: 0
            to: 59
            step: 5
            onChosen: function (v) { root.draft(picker.which, root.stepped(picker.value, "minute", v)) }
        }
    }

    // Propose New Time…: a button of the strip, or flat on its own row.
    component ProposeButton: KeyHint {
        id: proposeButton
        objectName: "invitationPropose"
        button: true
        keys: ""
        label: root.texts.proposeNewTime || ""
        enabled_: !root.busy
        onActivated: {
            proposePopup.parent = proposeButton
            proposePopup.y = proposeButton.height + Math.round(4 * look.scale)
            proposePopup.open()
        }
    }

    // --- the card --------------------------------------------------------------------

    RowLayout {
        id: row
        objectName: "invitationCard"
        x: root.px(12)
        y: root.px(10)
        width: root.width - root.px(24)
        spacing: root.px(12)

        // The date tile: the weekday on a band in the pill's colour, the
        // day large, the month under it; none for a reply.
        Rectangle {
            id: tile
            objectName: "invitationTile"
            readonly property var t: root.st.dateTile || null
            visible: t !== null && !root.reply
            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: Math.max(root.px(52), tileColumn.implicitWidth + root.px(8))
            Layout.preferredHeight: tileColumn.implicitHeight
            radius: root.px(8)
            color: theme.background
            border.width: 1
            border.color: Qt.alpha(root.kindColor(t ? t.kind : "invitation"), 0.5)
            clip: true
            ColumnLayout {
                id: tileColumn
                width: parent.width
                spacing: 0
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: band.implicitHeight + root.px(4)
                    color: root.kindColor(tile.t ? tile.t.kind : "invitation")
                    Txt {
                        id: band
                        anchors.centerIn: parent
                        text: (tile.t && tile.t.weekday) || ""
                        color: "white"
                        font.bold: true
                        font.pixelSize: root.px(10)
                    }
                }
                Txt {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: root.px(2)
                    text: (tile.t && tile.t.day) || ""
                    color: look.bright
                    font.pixelSize: root.px(22)
                    font.weight: Font.DemiBold
                }
                Txt {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.bottomMargin: root.px(6)
                    text: (tile.t && tile.t.month) || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: root.px(4)

            // The pill and the title (a reply: its one line), struck
            // through for a cancellation.
            RowLayout {
                Layout.fillWidth: true
                spacing: root.px(8)
                Pill {
                    objectName: "invitationPill"
                    readonly property var pill: root.st.pill || ({})
                    visible: (pill.title || "") !== ""
                    Layout.alignment: Qt.AlignVCenter
                    text: pill.title || ""
                    tint: root.kindColor(pill.kind || "")
                    filled: true
                }
                Txt {
                    objectName: "invitationTitle"
                    Layout.fillWidth: true
                    text: root.reply && (root.st.reply || "") !== "" ? root.st.reply : (root.st.title || "")
                    color: look.bright
                    font.bold: !!root.st.heading
                    font.strikeout: !!root.st.struck
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }

            Txt {
                objectName: "invitationClock"
                visible: text !== "" && !root.reply
                Layout.fillWidth: true
                text: root.st.clock || ""
                color: theme.foreground
                wrapMode: Text.Wrap
            }
            // An update's former values.
            Repeater {
                model: root.full ? (root.st.previous || []) : []
                delegate: Caption {
                    required property string modelData
                    objectName: "invitationPrevious"
                    text: modelData
                }
            }

            // The place, and Join Video Call on its row (its host beside
            // it: the GTK client's tooltip). Where the row is too narrow
            // for the place beside the button, the place goes above it on
            // a line of its own.
            Txt {
                objectName: "invitationLocationAbove"
                visible: root.full && placeRow.narrow
                Layout.fillWidth: true
                text: root.st.location || ""
                color: theme.foreground
                wrapMode: Text.Wrap
            }
            RowLayout {
                id: placeRow
                readonly property var video: root.st.video || ({})
                readonly property bool hasPlace: (root.st.location || "") !== ""
                // Less than this for the place beside the button: above.
                readonly property bool narrow: hasPlace && !!video.shown
                    && width - joinHint.implicitWidth - (hostText.visible ? Math.min(hostText.implicitWidth, root.px(200)) + spacing : 0)
                       - spacing < root.px(220)
                visible: root.full && (hasPlace || !!video.shown)
                Layout.fillWidth: true
                spacing: root.px(8)
                Txt {
                    objectName: "invitationLocation"
                    visible: text !== "" && !placeRow.narrow
                    Layout.fillWidth: true
                    text: root.st.location || ""
                    color: theme.foreground
                    wrapMode: Text.Wrap
                }
                KeyHint {
                    id: joinHint
                    objectName: "invitationJoin"
                    visible: !!parent.video.shown
                    button: true
                    action: "calJoin"
                    keys: ""
                    label: parent.video.label || root.texts.joinVideoCall || ""
                    enabled_: !root.busy
                    onActivated: root.act("cardJoinVideo")
                }
                Txt {
                    id: hostText
                    visible: !!parent.video.shown && text !== ""
                    text: parent.video.host || ""
                    color: look.dim
                    font.pixelSize: root.px(11)
                    elide: Text.ElideRight
                    Layout.maximumWidth: root.px(200)
                    Layout.minimumWidth: 0
                    Layout.fillWidth: placeRow.narrow
                }
                Item {
                    visible: !placeRow.hasPlace
                    Layout.fillWidth: true
                }
            }

            Caption {
                objectName: "invitationPeople"
                visible: root.full && text !== ""
                text: root.st.people || ""
            }

            // Conflicts: the warning in its colour, or "no conflict" dim.
            RowLayout {
                readonly property var conflict: root.st.conflict || ({})
                objectName: "invitationConflict"
                visible: !!conflict.shown
                Layout.fillWidth: true
                Layout.topMargin: root.px(2)
                spacing: root.px(6)
                Txt {
                    Layout.alignment: Qt.AlignTop
                    text: parent.conflict.warning ? "⚠" : "✓"
                    color: parent.conflict.warning ? root.warning : look.dim
                    font.pixelSize: root.px(11)
                }
                Txt {
                    Layout.fillWidth: true
                    text: parent.conflict.text || ""
                    color: parent.conflict.warning ? root.warning : look.dim
                    font.pixelSize: root.px(11)
                    wrapMode: Text.Wrap
                }
            }

            // The mini day strip (drawStrip): the axis faint, the whole
            // hours as hairlines with their times under the bar, the busy
            // spans grey, the invitation's slot in the accent with its
            // time above.
            Item {
                id: strip
                objectName: "invitationDayStrip"
                readonly property var s: root.st.dayStrip || null
                readonly property int labelHeight: root.px(13)
                readonly property int barHeight: root.px(14)
                readonly property int barTop: labelHeight + root.px(2)
                readonly property real axis: Math.max(0, width - 2)
                function at(f) { return 1 + f * strip.axis }
                visible: s !== null
                Layout.fillWidth: true
                Layout.topMargin: root.px(2)
                Layout.bottomMargin: root.px(4)
                Layout.preferredHeight: root.px(44)
                FontMetrics {
                    id: stripFont
                    font.pixelSize: Math.round(10 * look.scale)
                }
                // The tick labels that do not run into the one before.
                readonly property var labels: {
                    const out = []
                    if (!s || width <= 20)
                        return out
                    let lastEnd = -Infinity
                    const ticks = s.ticks || []
                    for (let i = 0; i < ticks.length; ++i) {
                        const w = stripFont.advanceWidth(ticks[i].label)
                        const lx = Math.min(Math.max(at(ticks[i].pos) - w / 2, 0), width - w)
                        if (lx <= lastEnd + 4)
                            continue
                        out.push({ label: ticks[i].label, x: lx })
                        lastEnd = lx + w
                    }
                    return out
                }
                Rectangle {
                    x: 1
                    y: strip.barTop
                    width: strip.axis
                    height: strip.barHeight
                    radius: root.px(3)
                    color: Qt.alpha(theme.foreground, 0.06)
                }
                Repeater {
                    model: strip.s ? strip.s.ticks || [] : []
                    delegate: Rectangle {
                        required property var modelData
                        x: strip.at(modelData.pos) - 0.5
                        y: strip.barTop
                        width: 1
                        height: strip.barHeight
                        color: Qt.alpha(theme.foreground, 0.15)
                    }
                }
                Repeater {
                    model: strip.labels
                    delegate: Txt {
                        required property var modelData
                        x: modelData.x
                        y: strip.barTop + strip.barHeight + root.px(2)
                        text: modelData.label
                        color: Qt.alpha(theme.foreground, 0.45)
                        font.pixelSize: Math.round(10 * look.scale)
                    }
                }
                Repeater {
                    model: strip.s ? strip.s.busy || [] : []
                    delegate: Rectangle {
                        required property var modelData
                        objectName: "invitationBusySpan"
                        x: strip.at(modelData.start)
                        y: strip.barTop + root.px(2)
                        width: Math.max(2, strip.at(modelData.end) - strip.at(modelData.start))
                        height: strip.barHeight - root.px(4)
                        radius: root.px(2)
                        color: Qt.rgba(0.6, 0.6, 0.6, 0.45)
                    }
                }
                Rectangle {
                    id: slot
                    objectName: "invitationSlot"
                    readonly property var p: strip.s ? strip.s.proposed || null : null
                    visible: p !== null
                    x: p ? strip.at(p.start) : 0
                    y: strip.barTop
                    width: p ? Math.max(3, strip.at(p.end) - strip.at(p.start)) : 0
                    height: strip.barHeight
                    radius: root.px(3)
                    color: Qt.alpha(theme.accent, 0.15)
                    border.width: Math.max(1, root.px(1.5))
                    border.color: theme.accent
                }
                Txt {
                    objectName: "invitationSlotLabel"
                    visible: slot.visible && text !== ""
                    x: Math.min(Math.max(slot.x + slot.width / 2 - implicitWidth / 2, 0), strip.width - implicitWidth)
                    y: 0
                    text: strip.s ? strip.s.proposedLabel || "" : ""
                    color: theme.accent
                    font.pixelSize: Math.round(10 * look.scale)
                }
            }

            // An invitation that cannot be answered (you organise it, it is
            // outdated or cancelled), with Show in Calendar on its row.
            RowLayout {
                visible: (root.st.stateLine || "") !== ""
                Layout.fillWidth: true
                spacing: root.px(8)
                Caption {
                    objectName: "invitationStateLine"
                    text: root.st.stateLine || ""
                }
                KeyHint {
                    objectName: "invitationStateShow"
                    visible: !!root.st.stateShowsInCalendar
                    button: true
                    keys: ""
                    label: root.texts.showInCalendar || ""
                    enabled_: !root.busy
                    onActivated: root.act("cardShowInCalendar")
                }
            }

            // The answers: "Add to:", Accept, Tentative, Decline (its ▾:
            // Decline Without Reply).
            Flow {
                objectName: "invitationActions"
                visible: !!root.st.showsResponses
                Layout.fillWidth: true
                Layout.topMargin: root.px(4)
                spacing: root.px(actionStyle.icons ? 8 : 16)
                Txt {
                    visible: !!root.target.shown
                    height: root.px(actionStyle.icons ? 34 : 18)
                    verticalAlignment: Text.AlignVCenter
                    text: root.target.label || root.texts.addTo || ""
                    color: look.dim
                }
                KeyHint {
                    id: targetButton
                    objectName: "invitationTarget"
                    visible: !!root.target.shown && !!root.target.popup
                    button: true
                    keys: ""
                    label: (root.target.title || "") + "  ▾"
                    enabled_: !root.busy && root.target.enabled !== false
                    onActivated: {
                        const choices = root.target.choices || []
                        const rows = []
                        for (let i = 0; i < choices.length; ++i)
                            rows.push({ title: choices[i].title, color: choices[i].color || "",
                                        checked: choices[i].value === root.target.value })
                        targetMenu.rows = rows
                        targetMenu.open()
                    }
                    CardMenu {
                        id: targetMenu
                        y: targetButton.height
                        onPicked: function (i) {
                            const c = (root.target.choices || [])[i]
                            if (c)
                                root.act("cardTarget", { value: c.value })
                        }
                    }
                }
                Txt {
                    objectName: "invitationTargetLabel"
                    visible: !!root.target.shown && !root.target.popup && text !== ""
                    height: root.px(actionStyle.icons ? 34 : 18)
                    width: Math.min(implicitWidth, root.px(220))
                    verticalAlignment: Text.AlignVCenter
                    text: root.target.title || ""
                    color: theme.foreground
                    elide: Text.ElideRight
                }
                Repeater {
                    model: root.st.responses || []
                    delegate: KeyHint {
                        required property var modelData
                        objectName: "invitationRespond_" + modelData.response
                        button: true
                        primary: modelData.response === "accepted"
                        action: "calAnswer"
                        keys: ""
                        label: modelData.title
                        enabled_: !root.busy
                        onActivated: root.act("cardRespond", { response: modelData.response, withoutReply: false })
                    }
                }
                MenuArrow {
                    id: declineArrow
                    objectName: "invitationDeclineMenu"
                    visible: (root.texts.declineWithoutReply || "") !== ""
                    enabled_: !root.busy
                    onActivated: declineMenu.open()
                    CardMenu {
                        id: declineMenu
                        y: declineArrow.height
                        rows: [{ title: root.texts.declineWithoutReply || "" }]
                        onPicked: root.act("cardRespond", { response: "declined", withoutReply: true })
                    }
                }
                Txt {
                    objectName: "invitationBusy"
                    visible: root.busy
                    height: root.px(actionStyle.icons ? 34 : 18)
                    verticalAlignment: Text.AlignVCenter
                    text: "…"
                    color: look.dim
                }
            }

            // After answering: the state on a line of its own, its buttons
            // under it (Change Response, Show in Calendar, and Propose New
            // Time… once answered).
            ColumnLayout {
                visible: !!root.st.showsState
                Layout.fillWidth: true
                Layout.topMargin: root.px(4)
                spacing: root.px(6)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.px(8)
                    Txt {
                        Layout.alignment: Qt.AlignTop
                        text: "✓"
                        color: theme.colors.green || theme.accent
                        font.bold: true
                    }
                    Txt {
                        objectName: "invitationStrip"
                        Layout.fillWidth: true
                        text: root.st.stateStrip || ""
                        color: look.bright
                        font.bold: true
                        wrapMode: Text.Wrap
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: root.px(actionStyle.icons ? 8 : 16)
                    KeyHint {
                        id: changeButton
                        objectName: "invitationChangeResponse"
                        visible: !!root.st.showsChangeResponse
                        button: true
                        keys: ""
                        label: (root.texts.changeResponse || "") + "  ▾"
                        enabled_: !root.busy
                        onActivated: {
                            const rows = []
                            const choices = root.st.changeChoices || []
                            for (let i = 0; i < choices.length; ++i)
                                rows.push({ title: choices[i].title, checked: !!choices[i].checked })
                            rows.push({ separator: true })
                            rows.push({ title: root.texts.declineWithoutReply || "", checked: false })
                            changeMenu.rows = rows
                            changeMenu.open()
                        }
                        CardMenu {
                            id: changeMenu
                            y: changeButton.height
                            onPicked: function (i) {
                                const choices = root.st.changeChoices || []
                                if (i < choices.length)
                                    root.act("cardRespond", { response: choices[i].response, withoutReply: false })
                                else
                                    root.act("cardRespond", { response: "declined", withoutReply: true })
                            }
                        }
                    }
                    KeyHint {
                        objectName: "invitationShowInCalendar"
                        visible: !!root.st.showsInCalendar
                        button: true
                        keys: ""
                        label: root.texts.showInCalendar || ""
                        enabled_: !root.busy
                        onActivated: root.act("cardShowInCalendar")
                    }
                    ProposeButton {
                        visible: !!root.st.showsPropose && !!root.st.proposeInStrip
                    }
                }
            }

            // A cancellation: Remove from Calendar.
            KeyHint {
                objectName: "invitationRemove"
                visible: !!root.st.showsRemove
                Layout.topMargin: root.px(4)
                button: true
                destructive: true
                action: "calRemove"
                keys: ""
                label: root.texts.removeFromCalendar || ""
                enabled_: !root.busy
                onActivated: root.act("cardApplyCancel")
            }

            // The note under the answers; its last line the organiser
            // warning.
            Repeater {
                id: notes
                model: root.st.replyNote || []
                delegate: Caption {
                    required property string modelData
                    required property int index
                    objectName: "invitationNote"
                    text: modelData
                    color: !!root.st.replyNoteWarning && index === notes.count - 1 ? root.warning : look.dim
                }
            }

            // Propose New Time… on its own row while the answers show.
            ProposeButton {
                visible: !!root.st.showsPropose && !root.st.proposeInStrip
            }

            Txt {
                objectName: "invitationError"
                visible: text !== ""
                Layout.fillWidth: true
                text: root.st.error || ""
                color: look.danger
                font.pixelSize: root.px(11)
                wrapMode: Text.Wrap
            }
        }
    }

    // Propose New Time…'s popover, filled afresh at each opening (the draft
    // reset to the invitation's times): Starts and Ends, Cancel and
    // Propose (only with the end after the start).
    Popup {
        id: proposePopup
        objectName: "invitationProposePopup"
        padding: root.px(12)
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onAboutToShow: root.act("cardProposeDraft", { start: "", end: "" })
        background: Rectangle {
            radius: theme.radius
            color: look.raised
            border.width: 1
            border.color: look.line
        }
        contentItem: ColumnLayout {
            spacing: root.px(10)
            Txt {
                text: root.propose.heading || ""
                color: look.bright
                font.bold: true
            }
            GridLayout {
                columns: 2
                rowSpacing: root.px(6)
                columnSpacing: root.px(8)
                Txt {
                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                    text: root.propose.startLabel || ""
                    color: look.dim
                }
                TimePicker { which: "start" }
                Txt {
                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                    text: root.propose.endLabel || ""
                    color: look.dim
                }
                TimePicker { which: "end" }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: root.px(8)
                PushButton {
                    objectName: "invitationProposeCancel"
                    text: root.propose.cancel || ""
                    onClicked: proposePopup.close()
                }
                PushButton {
                    objectName: "invitationProposeConfirm"
                    text: root.propose.confirm || ""
                    primary: true
                    enabled: !!root.propose.canPropose && !root.busy
                    onClicked: {
                        const s = root.propose.start || ""
                        const e = root.propose.end || ""
                        proposePopup.close()
                        root.act("cardPropose", { start: s, end: e })
                    }
                }
            }
        }
    }
    // The month to pick a day of the popover's start or end from (the
    // event editor's).
    EventDatePopup {
        id: datePopup
        property string which: "start"
        onPicked: function (date) {
            const v = datePopup.which === "start" ? (root.propose.start || "") : (root.propose.end || "")
            root.draft(datePopup.which, root.stepped(v, "date", date))
        }
    }
}
