// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The web views of one layout of the conversation: at most eight
// (convview::MaxLiveWebViews), made when first needed and kept, each laid
// over the box of a card that the core keeps live (WebBox.qml).
//
// The pool only decides which slot shows which box. A slot's browser view
// is made and let go through the application's one schedule of views
// (webGate, app/webgate.h), shared with the other layout's pool, the
// reading pane and the message windows: several views made or let go in
// the same frames now and then deadlock the engine's compositor for good
// (Qt WebEngine 6.12, measured by the view's own tests), and a switch of
// the layout lets go of one pool's views while the other makes its own.
Item {
    id: pool

    // The item the boxes and the views are positioned in.
    required property Item column
    // The views' wheel events, while their documents fit.
    signal wheel(point angle, point pixel)

    property var boxes: ({})
    // The number of live views (tests).
    property int liveCount: 0

    function register(box) {
        boxes[box.key] = box
        kick()
    }
    function unregister(box) {
        if (boxes[box.key] === box)
            delete boxes[box.key]
        kick()
    }
    function kick() { Qt.callLater(pool.step) }

    function slotOf(key) {
        for (let i = 0; i < slots.count; ++i) {
            const s = slots.itemAt(i)
            if (s && s.key === key)
                return s
        }
        return null
    }
    function wanted(s) {
        const b = boxes[s.key]
        return s.key !== "" && b !== undefined && b === s.target && b.wantWeb && b.html !== ""
    }
    function freeSlot() {
        for (let i = 0; i < slots.count; ++i) {
            const s = slots.itemAt(i)
            if (s && s.key === "" && !s.live && !s.goal)
                return s
        }
        return null
    }
    function step() {
        // A slot whose box went or wants none lets its view go; once the
        // view is gone the slot is free.
        for (let i = 0; i < slots.count; ++i) {
            const s = slots.itemAt(i)
            if (!s || s.key === "")
                continue
            const b = boxes[s.key]
            if (b !== undefined && b.wantWeb && b.html !== "")
                continue // kept, retargeted below when the box is another
            s.setGoal(false)
            if (!s.live) {
                s.target = null
                s.key = ""
            }
        }
        // A box that wants a view gets a slot.
        for (const key in boxes) {
            const b = boxes[key]
            if (!b.wantWeb || b.html === "")
                continue
            let s = slotOf(key)
            if (s) {
                if (s.target !== b)
                    s.target = b
                s.setGoal(true)
                continue
            }
            s = freeSlot()
            if (!s && made.count < 8) {
                made.append({ "n": made.count })
                s = freeSlot()
            }
            if (!s)
                continue
            s.key = key
            s.target = b
            s.setGoal(true)
        }
        let live = 0
        for (let i = 0; i < slots.count; ++i) {
            const s = slots.itemAt(i)
            if (s && s.live)
                ++live
        }
        pool.liveCount = live
    }

    // Grown one slot at a time (an integer model would make every slot
    // again when it grows).
    ListModel { id: made }

    Repeater {
        id: slots
        model: made
        // A slot only once a view is needed: a window that never shows an
        // HTML card never makes a view.
        delegate: WebSlot {
            column: pool.column
            onWheel: function (angle, pixel) { pool.wheel(angle, pixel) }
            onChanged: pool.kick()
        }
    }
}
