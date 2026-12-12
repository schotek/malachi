// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The question of the first start (Omarchy-only): actions as icons (for
// the mouse: icons, buttons, switches), or as their key and name. Two
// samples of the actions under a message, side by side, drawn both ways
// in the theme and the language of the moment; the icons first and chosen
// already, so whoever drives the client with the mouse answers with one
// click on Done. ← → (and h l, ↑ ↓, j k) or a click on a sample choose
// one, and only Enter or the Done button takes it and saves it
// (Preferences → General → Toolbar Display); the pointer over a sample
// only lights it. With the icons chosen the answer is a button, Done,
// with its key (Enter) in its tooltip; with the text it is the question's
// keys as text (← → Change, Enter Done). The question must be answered: unlike
// every other question of this client it has no Escape, and neither
// Escape nor a click beside the sheet closes it or does anything under
// it. The rest of the window keeps its look until the answer is saved.
// The keys are the main window's Shortcuts (Main.qml), which takes the
// keyboard while it is open; the wheel scrolls nothing under it.
Item {
    id: root
    visible: actionStyle.asking
    // 0: icons, 1: text. Icons first and chosen: the mouse needs nothing
    // learnt, the keys stay either way.
    property int current: 0
    readonly property var choices: [
        { display: "icons", name: "Icons", title: qsTr("Icons Only") },
        { display: "text", name: "Text", title: qsTr("Text Only") }
    ]
    readonly property string display: choices[current].display

    function px(n) { return Math.round(n * look.scale) }
    function move(delta) { current = Math.max(0, Math.min(1, current + delta)) }
    function accept() { actionStyle.choose(display) }

    // The samples' actions: the bar under a message.
    readonly property var sample: [
        { action: "reply", label: qsTr("Reply") },
        { action: "replyAll", label: qsTr("Reply All") },
        { action: "forward", label: qsTr("Forward") },
        { action: "archive", label: qsTr("Archive") },
        { action: "trash", label: qsTr("Move to Trash") },
        { action: "moveTo", label: qsTr("Move To") },
        { action: "toggleFlag", icon: "unstarred", label: qsTr("Star") },
        { action: "menu", label: qsTr("More Actions") }
    ]

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            // Beside the sheet a click does nothing: the question waits
            // for its answer, and nothing under it is reached.
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    // What a column needs, measured: the longest action of the text sample
    // (the text wraps between actions, never inside one) and the icons on
    // one line. The language decides: Czech and German names are long.
    Column {
        id: longest
        visible: false
        Repeater {
            model: root.sample
            delegate: KeyHint {
                required property var modelData
                display: "text"
                keys: mail.keyOf(modelData.action)
                label: translator.plain(modelData.label)
                onActivated: {}
            }
        }
    }
    Row {
        id: iconLine
        visible: false
        spacing: root.px(16)
        Repeater {
            model: root.sample
            delegate: KeyHint {
                required property var modelData
                display: "icons"
                action: modelData.action
                icon: modelData.icon || ""
                keys: mail.keyOf(modelData.action)
                label: translator.plain(modelData.label)
                onActivated: {}
            }
        }
    }
    // Around a sample in its column: a choice's margins, the sample's
    // indent and the borders.
    readonly property int choiceRoom: px(16) * 2 + px(14) + 4
    readonly property int gap: px(14)
    readonly property int columnNeed: Math.max(longest.implicitWidth, iconLine.implicitWidth) + choiceRoom
    // The two samples side by side, each column as wide as the other; a
    // window too narrow for two such columns puts one over the other.
    readonly property bool sideBySide: (column.width - gap) / 2 >= columnNeed

    Rectangle {
        objectName: "actionQuestion"
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(48), Math.max(root.px(960), root.columnNeed * 2 + root.gap + root.px(44)))
        height: Math.min(parent.height - root.px(48), column.implicitHeight + root.px(44))
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        clip: true
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: function (wheel) { wheel.accepted = true }
        }

        // A window too low for the sheet scrolls it.
        Flickable {
            id: flick
            objectName: "actionQuestionFlick"
            anchors.fill: parent
            contentWidth: width
            contentHeight: column.implicitHeight + root.px(44)
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: column
                width: flick.width - root.px(44)
                x: root.px(22)
                y: root.px(22)
                spacing: root.px(14)
                Txt {
                    objectName: "actionQuestionHeading"
                    // Omarchy catalog (omarchy/po)
                    text: qsTr("Show actions as icons or as text?")
                    color: look.bright
                    font.bold: true
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "actionQuestionBody"
                    // Omarchy catalog (omarchy/po)
                    text: qsTr("Either way every action keeps its key, and the shortcuts are under ?. You can change this at any time in Preferences → General.")
                    color: theme.foreground
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // The two samples, side by side: equal columns, equally high.
                GridLayout {
                    objectName: "actionChoices"
                    Layout.fillWidth: true
                    columns: root.sideBySide ? 2 : 1
                    columnSpacing: root.gap
                    rowSpacing: root.gap
                    uniformCellWidths: true
                    // Equally high side by side; one over the other each
                    // as high as its sample needs.
                    uniformCellHeights: root.sideBySide
                    Repeater {
                        model: root.choices
                        delegate: Rectangle {
                            id: choice
                            required property var modelData
                            required property int index
                            readonly property bool chosen: root.current === index
                            objectName: "actionChoice" + modelData.name
                            Layout.fillWidth: true
                            Layout.fillHeight: root.sideBySide
                            implicitHeight: inner.implicitHeight + root.px(24)
                            radius: theme.radius
                            color: chosen ? look.selection : "transparent"
                            border.width: chosen ? 2 : 1
                            // The pointer lights a sample, a click chooses it;
                            // only Enter or Done takes it.
                            border.color: chosen ? theme.accent : over.containsMouse ? look.dim : look.line
                            Accessible.role: Accessible.RadioButton
                            Accessible.name: choice.modelData.title
                            Accessible.checkable: true
                            Accessible.checked: choice.chosen
                            Accessible.onPressAction: root.current = choice.index
                            MouseArea {
                                id: over
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.current = choice.index
                            }
                            ColumnLayout {
                                id: inner
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.topMargin: root.px(12)
                                anchors.leftMargin: root.px(16)
                                anchors.rightMargin: root.px(16)
                                spacing: root.px(10)
                                Txt {
                                    objectName: "actionChoiceTitle" + choice.modelData.name
                                    Accessible.ignored: true
                                    text: (choice.chosen ? "› " : "  ") + choice.modelData.title
                                    color: choice.chosen ? look.bright : theme.foreground
                                    font.bold: choice.chosen
                                    Layout.fillWidth: true
                                }
                                // The sample: the actions under a message, as they
                                // would be drawn. Text wraps between actions in
                                // its column; the icons stand on one line.
                                Flow {
                                    objectName: "actionSample" + choice.modelData.name
                                    Layout.fillWidth: true
                                    Layout.leftMargin: root.px(14)
                                    spacing: root.px(16)
                                    Repeater {
                                        model: root.sample
                                        delegate: KeyHint {
                                            required property var modelData
                                            display: choice.modelData.display
                                            action: modelData.action
                                            icon: modelData.icon || ""
                                            keys: mail.keyOf(modelData.action)
                                            label: translator.plain(modelData.label)
                                            onActivated: root.current = choice.index
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // The answer, drawn the way of the sample chosen, at once:
                // with the icons a button with its name (its key in the
                // tooltip), with the text the question's keys as text.
                RowLayout {
                    objectName: "actionQuestionKeys"
                    Layout.fillWidth: true
                    Layout.topMargin: root.px(4)
                    // As high either way: the sheet does not jump.
                    Layout.preferredHeight: Math.max(doneButton.implicitHeight, textKeys.implicitHeight)
                    Item { Layout.fillWidth: true }
                    PushButton {
                        id: doneButton
                        objectName: "actionQuestionDone"
                        visible: root.display === "icons"
                        text: qsTr("Done")
                        keys: "Enter"
                        primary: true
                        onClicked: root.accept()
                    }
                    Flow {
                        id: textKeys
                        objectName: "actionQuestionTextKeys"
                        visible: root.display === "text"
                        spacing: root.px(24)
                        KeyHint {
                            objectName: "actionQuestionChange"
                            display: "text"
                            action: "prefsStep"
                            keys: "← →"
                            // Omarchy catalog (omarchy/po)
                            label: qsTr("Change")
                            onActivated: root.move(root.current === 0 ? 1 : -1)
                        }
                        KeyHint {
                            objectName: "actionQuestionDoneText"
                            display: "text"
                            action: "choose"
                            keys: "Enter"
                            label: qsTr("Done")
                            onActivated: root.accept()
                        }
                    }
                }
            }
        }
    }
}
