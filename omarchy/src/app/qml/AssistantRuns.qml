// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A block of an answer of the Assistant's panel (AssistantItem.qml) drawn
// from its runs (gobridge/assistant_panel.go PanelRun): plain text only,
// each run a Txt in its style. A block of one style without links is one
// Txt that wraps; any other block is its words in a Flow, a word of a link
// in the accent colour, underlined, its destination in its tooltip, and a
// click on it asks the bridge (panelLink), which checks the answer has
// that link before the window asks "Open This Link?".
Item {
    id: root

    property var runs: []
    property int itemId: 0
    // The block's look: a code block's monospace, a quote's dim colour, a
    // heading's size (0: the text's) and weight.
    property bool mono: false
    property bool dim: false
    property int pixelSize: 0
    property bool bold: false

    readonly property bool whole: root.runs.length === 1 && root.runs[0].whole === true
    readonly property color textColor: root.dim ? look.dim : theme.foreground

    implicitHeight: root.whole ? wholeText.implicitHeight : flow.implicitHeight

    // The window's text, whose family and size a run keeps unless it is
    // code or a heading.
    Txt {
        id: base
        visible: false
        text: ""
    }

    Txt {
        id: wholeText
        objectName: "assistantRun"
        visible: root.whole
        width: root.width
        text: root.whole ? root.runs[0].text : ""
        color: root.textColor
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        font.family: root.mono || (root.whole && root.runs[0].code === true) ? "monospace" : base.font.family
        font.pixelSize: root.pixelSize > 0 ? root.pixelSize : base.font.pixelSize
        font.bold: root.bold || (root.whole && root.runs[0].bold === true)
        font.italic: root.whole && root.runs[0].italic === true
    }

    Flow {
        id: flow
        visible: !root.whole
        width: root.width
        spacing: 0
        Repeater {
            model: root.whole ? [] : root.runs
            delegate: Item {
                id: run
                required property var modelData
                readonly property bool lineBreak: modelData.br === true
                readonly property string link: modelData.link || ""
                width: run.lineBreak ? flow.width : Math.min(word.implicitWidth + (modelData.space === true ? metrics.advanceWidth(" ") : 0), flow.width)
                height: run.lineBreak ? 0 : word.height
                Txt {
                    id: word
                    objectName: "assistantWord"
                    visible: !run.lineBreak
                    width: Math.min(implicitWidth, flow.width)
                    text: run.lineBreak ? "" : run.modelData.text || ""
                    color: run.link !== "" ? theme.accent : root.textColor
                    wrapMode: Text.WrapAnywhere
                    font.family: root.mono || run.modelData.code === true ? "monospace" : base.font.family
                    font.pixelSize: root.pixelSize > 0 ? root.pixelSize : base.font.pixelSize
                    font.bold: root.bold || run.modelData.bold === true
                    font.italic: run.modelData.italic === true
                    font.underline: run.link !== ""
                }
                FontMetrics {
                    id: metrics
                    font: word.font
                }
                MouseArea {
                    visible: run.link !== ""
                    anchors.fill: word
                    cursorShape: Qt.PointingHandCursor
                    onClicked: assistant.action("panelLink", { itemId: root.itemId, url: run.link })
                }
                TipArea {
                    visible: run.link !== ""
                    anchors.fill: word
                    tip: run.link
                }
            }
        }
    }
}
