// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The place of a card's (or a bubble's) HTML in the conversation, and a
// web view of the pool laid over it while the card is near the viewport
// (WebPool.qml). While no view shows the document (far from the viewport,
// beyond the eight live views, or no locked profile at all) the card or
// the bubble shows its text instead, at least as tall as the document was
// last (frozenHeight), so the column does not jump: never an empty box.
// The document's height is the core's governor's (WebHeightGovernor:
// capped, frozen after the view's own growths), told by the reports of the
// view.
Item {
    id: box

    required property var pool
    required property string key
    // The message whose document this is (its links are decided by it).
    property string messageId: ""
    property string html: ""
    property string prefix: ""
    // Grows when the same page is to be loaded again (the message's
    // pictures downloaded since): the slot's view loads it anew.
    property int revision: 0
    // The core wants a live view here (liveCards / chatLive).
    property bool wantWeb: false
    // A bubble's: transparent, the bubble's colour shows.
    property bool bubble: false
    // The height while nothing was measured.
    property real initialHeight: Math.round(120 * look.scale)
    // The governor's height, -1 before its first.
    property real applied: -1
    // The document fits: the wheel goes to the column.
    property bool fits: false
    // How much of the box shows (a shortened bubble clips it): the view is
    // only as tall.
    property real shownHeight: height
    readonly property real documentHeight: applied >= 0 ? applied : initialHeight
    // A view of the pool shows the document now (made, loaded, with the
    // locked profile); the owner shows its text while not.
    property bool webShown: false
    // The least height of the owner's text while no view shows the
    // document (bubbleFrozenHeight).
    readonly property int frozenHeight: conversation.frozenHeight(html !== "", webShown, applied)

    implicitHeight: documentHeight

    // The pool's slot that shows (or no longer shows) this box.
    property Item shownSlot: null
    function shownBy(slot, on) {
        if (on) {
            box.shownSlot = slot
            box.webShown = true
        } else if (box.shownSlot === slot || box.shownSlot === null) {
            box.shownSlot = null
            box.webShown = false
        }
    }

    function measured(h, followsView, widthChanged) {
        const next = conversation.reportHeight(box.key, h, followsView, widthChanged)
        if (next >= 0)
            box.applied = next
        box.fits = conversation.fits(box.key)
    }
    function linkActivated(address) { conversation.activateLink(box.messageId, address) }

    Component.onCompleted: {
        const known = conversation.appliedHeight(box.key)
        if (known >= 0)
            box.applied = known
        box.fits = conversation.fits(box.key)
        pool.register(box)
    }
    Component.onDestruction: pool.unregister(box)
    onWantWebChanged: pool.kick()
    onHtmlChanged: pool.kick()

    Rectangle {
        anchors.fill: parent
        visible: !box.bubble && box.webShown
        // The page's paper, light or dark (pageDarkCSS).
        color: theme.background
        radius: Math.min(theme.radius, 6)
    }
}
