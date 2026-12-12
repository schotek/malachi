// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The issue card over the header of a Jira message and over a Jira
// conversation (issue_card.go, IssueCardView): the key, which opens the
// issue on its own site after the link's question; the status pill, which
// is the Change Status menu on an account that changes statuses (with its
// key beside it, and a spinner while a transition runs); the badges of an
// internal comment, of the integration that relayed it and of an edit;
// then Assignee, Priority, Type and Reporter. Everything but the labels is
// the site's and drawn as plain text. `card` is IssueCards::cardMap's.
Rectangle {
    id: root
    property var card: ({})
    // The key of Change Status in this window ("T").
    property string statusKey: ""
    // The issue's summary on the card: over a conversation, whose header
    // has no subject of its own (the message's header shows it).
    property bool showSummary: false
    signal openRequested()
    signal statusRequested()

    function px(n) { return Math.round(n * look.scale) }

    readonly property bool shown: card.shown === true
    visible: shown
    implicitHeight: shown ? content.implicitHeight + px(20) : 0
    radius: theme.radius
    color: look.raised
    border.width: 1
    border.color: look.line

    ColumnLayout {
        id: content
        x: root.px(14)
        y: root.px(10)
        width: parent.width - root.px(28)
        spacing: root.px(6)

        Flow {
            Layout.fillWidth: true
            spacing: root.px(10)

            // The key: a link to the issue on the account's own site, or
            // plain text where it may open nothing.
            Txt {
                objectName: "issueKey"
                text: root.card.key || ""
                color: root.card.openable ? theme.accent : look.bright
                font.bold: true
                font.underline: root.card.openable === true && keyArea.containsMouse
                MouseArea {
                    id: keyArea
                    anchors.fill: parent
                    enabled: root.card.openable === true
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.openRequested()
                }
            }
            // The status: the Change Status menu, or a plain pill.
            StatusPill {
                id: pill
                objectName: "issueStatus"
                visible: text !== ""
                readonly property bool menu: root.card.menu === true
                text: (root.card.status || "") + (menu ? "  ▾" : "")
                statusStyle: root.card.statusStyle || ""
                under: root.color
                opacity: root.card.busy ? 0.55 : 1
                MouseArea {
                    anchors.fill: parent
                    enabled: pill.menu && !root.card.busy
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.statusRequested()
                }
            }
            // A transition runs on the issue.
            Txt {
                objectName: "issueBusy"
                visible: root.card.busy === true
                text: "◐"
                color: look.dim
                RotationAnimator on rotation {
                    running: root.card.busy === true && root.visible
                    from: 0
                    to: 360
                    duration: 900
                    loops: Animation.Infinite
                }
            }
            KeyHint {
                action: "changeStatus"
                objectName: "issueStatusKey"
                visible: root.card.menu === true && !root.card.busy && root.statusKey !== ""
                keys: root.statusKey
                label: root.card.menuLabel || ""
                onActivated: root.statusRequested()
            }
            InternalPill {
                objectName: "issueInternal"
                visible: root.card.internal === true
                text: root.card.internalLabel || ""
                under: root.color
            }
            Txt {
                visible: text !== ""
                text: root.card.via || ""
                color: look.dim
                font.pixelSize: root.px(11)
            }
            Txt {
                visible: text !== ""
                text: root.card.edited || ""
                color: look.dim
                font.pixelSize: root.px(11)
            }
        }
        Txt {
            objectName: "issueSummary"
            visible: root.showSummary && text !== ""
            text: root.card.summary || ""
            color: look.bright
            font.bold: true
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        // Assignee, Priority, Type, Reporter: a label and its value, as
        // many on a line as fit.
        Flow {
            objectName: "issueFields"
            Layout.fillWidth: true
            spacing: root.px(18)
            Repeater {
                model: root.card.rows || []
                delegate: Row {
                    required property var modelData
                    spacing: root.px(6)
                    Txt {
                        text: modelData.label
                        color: look.dim
                        font.pixelSize: root.px(11)
                    }
                    Txt {
                        text: modelData.value
                        color: modelData.missing ? look.dim : theme.foreground
                        font.pixelSize: root.px(11)
                        elide: Text.ElideRight
                        width: Math.min(implicitWidth, root.px(220))
                    }
                }
            }
        }
    }
}
