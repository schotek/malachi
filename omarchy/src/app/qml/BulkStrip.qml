// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The strip above a newsletter, a mailing list's or an automated message
// (GTK bulk.go, window.blp bulk_bar): its kind's icon, a sentence, and
// the button Unsubscribe or Leave List while the message offers one. The
// sentence, the button's label and every rule are bulk mail's
// (ui/internal/bulkmail, through `bulkmail`, app/bulkbridge.h); `source`
// is ReaderController::bulk's map or a conversation card's, empty for
// personal mail. The sentence names the sender's domain or list: plain
// text from the mail. The button asks first (bulkmail.unsubscribe), over
// the window `owner` names; while the request is on its way it waits.
RowLayout {
    id: root
    property var source: ({})
    // Where the question and the toasts go: "main" or "window:<prefix>".
    property string owner: "main"
    // The key of the button ("" none) and its action's id (keytable).
    property string keys: ""
    property string action: "unsubscribe"
    readonly property var strip: {
        bulkmail.revision // asked again after a request and in another language
        return bulkmail.strip(root.source || ({}))
    }
    readonly property bool warning: !!root.strip.warning
    readonly property color tint: root.warning ? (theme.colors.yellow || theme.colors.orange || theme.accent) : look.dim

    function px(n) { return Math.round(n * look.scale) }

    objectName: "bulkStrip"
    visible: !!root.strip.shown
    spacing: root.px(14)

    Txt {
        objectName: "bulkStripIcon"
        visible: actionStyle.iconFamily !== ""
        readonly property string glyphId: ({ newsletter: "bulkNewsletter", list: "bulkList", automated: "bulkAutomated", junk: "bulkJunk", unsubscribed: "bulkUnsubscribed" })[root.strip.kind || ""] || "bulkNewsletter"
        text: actionStyle.glyph(glyphId)
        font.family: actionStyle.iconFamily
        color: root.tint
    }
    Txt {
        objectName: "bulkStripText"
        text: root.strip.text || ""
        color: root.warning ? root.tint : theme.foreground
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    KeyHint {
        objectName: "bulkStripAction"
        button: true
        action: root.action
        visible: (root.strip.action || "") !== ""
        enabled_: !root.strip.busy
        keys: root.keys
        label: root.strip.action || ""
        onActivated: bulkmail.unsubscribe(root.source, root.owner)
    }
}
