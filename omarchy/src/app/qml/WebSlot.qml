// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import Malachi.WebView

// One web view of the conversation (WebPool.qml): it shows the document of
// the box of a card or a bubble (`target`, a WebBox), laid over that box,
// while the pool keeps it live. The slot outlives the cards it shows: a
// card that goes (another conversation, a member that left) only lets go
// of its box, and the slot's view is let go through the application's
// schedule of views (webGate). The document is the core's (the
// sanitiser's output in the core's htmlview document), never anything made
// here; a link is the card's to decide (it asks first).
Item {
    id: slot

    // The column the boxes are positioned in.
    property Item column: null
    property Item target: null
    property string key: ""
    // The pool wants the view made (true) or let go (false); the gate says
    // when (gateOn, gateOff).
    property bool goal: false
    readonly property bool loaded: view.loaded
    readonly property bool available: view.available
    readonly property bool live: view.live
    // The view shows the target's document: made, loaded and measured.
    readonly property bool showing: target !== null && view.live && view.loaded && view.available
    signal wheel(point angle, point pixel)
    // The view was made or let go: the pool looks again.
    signal changed()

    function setGoal(on) {
        if (goal === on)
            return
        goal = on
        if (on) {
            if (!view.live)
                webGate.want(slot, true)
            else
                webGate.forget(slot) // an off that waited goes
        } else if (view.live) {
            webGate.want(slot, false)
        } else {
            webGate.forget(slot) // an on that waited goes
        }
    }
    function gateOn() {
        if (!slot.goal || slot.target === null) {
            webGate.done(slot)
            return
        }
        view.live = true
        if (!view.available)
            webGate.done(slot) // nothing is made without the locked profile
        slot.changed()
    }
    function gateOff() {
        if (slot.goal)
            return
        view.live = false
        slot.changed()
    }
    Component.onDestruction: webGate.forget(slot)

    // The target is told whether the view shows its document: until then
    // it shows its text.
    onShowingChanged: if (target) target.shownBy(slot, showing)
    onTargetChanged: {
        if (lastTarget && lastTarget !== target)
            lastTarget.shownBy(slot, false)
        lastTarget = target
        if (target)
            target.shownBy(slot, showing)
    }
    property Item lastTarget: null

    function offsetX(item) {
        let x = 0
        for (let i = item; i && i !== slot.column; i = i.parent)
            x += i.x
        return x
    }
    function offsetY(item) {
        let y = 0
        for (let i = item; i && i !== slot.column; i = i.parent)
            y += i.y
        return y
    }

    x: target ? offsetX(target) : 0
    y: target ? offsetY(target) : 0
    width: target ? target.width : 0
    height: target ? Math.max(0, Math.min(target.height, target.shownHeight)) : 0
    visible: target !== null && view.live && target.visible
    // Until the document shows, the card's text shows through, and the
    // clicks are the card's.
    opacity: showing ? 1 : 0
    enabled: showing
    z: 2

    LockedMailView {
        id: view
        objectName: "conversationWeb"
        anchors.fill: parent
        live: false
        document: slot.target ? slot.target.html : ""
        partPrefix: slot.target ? slot.target.prefix : ""
        backgroundColor: slot.target && slot.target.bubble ? "transparent" : theme.background
        passWheel: slot.target !== null && slot.target.fits
        onLoadedChanged: if (loaded) webGate.done(slot)
        onUnavailable: webGate.done(slot)
        onContentMeasured: function (h, followsView, widthChanged) {
            if (slot.target)
                slot.target.measured(h, followsView, widthChanged)
        }
        onWheelPassed: function (angle, pixel, inverted) { slot.wheel(angle, pixel) }
        // A link is never followed: the card's message decides, and asks
        // first.
        onLinkActivated: function (address) {
            if (slot.target)
                slot.target.linkActivated(address)
        }
        // A picture of a card: the main window's menu of its part.
        onImageMenuRequested: function (url) { mail.showImageMenu(url) }
    }
    // The same page with the pictures downloaded since (the box's
    // revision grew): the document does not change, so the view is told
    // to load it again and ask for its pictures anew.
    Connections {
        target: slot.target
        ignoreUnknownSignals: true
        function onRevisionChanged() { view.changed() }
    }
}
