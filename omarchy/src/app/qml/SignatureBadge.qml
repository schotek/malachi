// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The signature badge of a message header (GTK signature.go
// renderSignature): a capsule with the verdict's icon and sentence in its
// style's colour, the explanation as its tooltip; a click opens Signature
// Details (signaturebridge.h open). Its text, icon, style and tooltip are
// signed mail's (signature.BadgeFor); `verdict` is
// ReaderController::signature's map or a conversation card's ({messageId,
// from, summary}), empty for none. GTK has no key for it, nor has this.
Rectangle {
    id: root
    property var verdict: ({})
    readonly property var summary: root.verdict && root.verdict.summary ? root.verdict.summary : ({})
    readonly property var badge: {
        signatures.revision // asked again in another language
        return signatures.badge(root.summary)
    }
    readonly property string severity: root.badge.severity || ""
    readonly property color tint: {
        switch (root.severity) {
        case "good": return theme.colors.green || theme.accent
        case "warning": return theme.colors.yellow || theme.colors.orange || theme.accent
        case "bad": return look.danger
        }
        return look.dim
    }

    function px(n) { return Math.round(n * look.scale) }

    objectName: "signatureBadge"
    visible: !!root.badge.shown
    implicitWidth: line.implicitWidth + root.px(16)
    implicitHeight: line.implicitHeight + root.px(6)
    radius: height / 2
    color: Qt.rgba(root.tint.r, root.tint.g, root.tint.b, 0.12)
    Accessible.role: Accessible.Button
    Accessible.name: root.badge.text || ""

    RowLayout {
        id: line
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.width - root.px(16))
        spacing: root.px(6)
        Txt {
            objectName: "signatureBadgeIcon"
            visible: actionStyle.iconFamily !== ""
            readonly property string glyphId: ({ good: "sigGood", goodSeen: "sigGoodSeen", warning: "sigWarning", bad: "sigBad", neutral: "sigNeutral" })[root.badge.icon || "neutral"] || "sigNeutral"
            text: actionStyle.glyph(glyphId)
            font.family: actionStyle.iconFamily
            font.pixelSize: root.px(11)
            color: root.tint
        }
        Txt {
            objectName: "signatureBadgeText"
            Layout.fillWidth: true
            text: root.badge.text || ""
            color: root.tint
            font.pixelSize: root.px(11)
            elide: Text.ElideRight
        }
    }
    TipArea {
        anchors.fill: parent
        tip: root.badge.toolTip || ""
    }
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: signatures.open(root.verdict)
    }
}
