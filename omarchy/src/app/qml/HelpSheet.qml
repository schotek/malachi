// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The sheet of shortcuts ("?"): every key the window answers to, by what
// it is for. The rows are the window's (Main.qml), which holds the keys.
Item {
    id: root
    property bool open: false
    // [{title, keys: [{keys, action}]}]
    property var sections: []
    visible: open

    function px(n) { return Math.round(n * look.scale) }

    // The column of keys is as wide as its widest entry, measured in the
    // font the entries are drawn in, so that no key is ever cut short.
    readonly property real keyWidth: {
        let widest = 0
        for (let i = 0; i < measures.count; ++i) {
            const item = measures.itemAt(i)
            if (item)
                widest = Math.max(widest, item.implicitWidth)
        }
        return Math.ceil(widest)
    }
    Item {
        visible: false
        Repeater {
            id: measures
            model: {
                const all = []
                for (const section of root.sections)
                    for (const entry of section.keys)
                        all.push(entry.keys)
                return all
            }
            delegate: Txt {
                required property string modelData
                text: modelData
                font.bold: true
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.45)
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: root.open = false
            onWheel: function (wheel) { wheel.accepted = true }
        }
    }
    Rectangle {
        objectName: "help"
        anchors.centerIn: parent
        width: Math.min(parent.width - root.px(40), root.px(1100))
        height: Math.min(parent.height - root.px(40), flow.implicitHeight + root.px(90))
        radius: theme.radius
        color: look.raised
        border.width: 1
        border.color: look.line
        MouseArea { anchors.fill: parent }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: root.px(24)
            spacing: root.px(16)
            Txt {
                // Omarchy catalog (omarchy/po)
                text: qsTr("Shortcuts")
                color: look.bright
                font.bold: true
                font.pixelSize: root.px(15)
            }
            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: flow.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                Flow {
                    id: flow
                    width: parent.width
                    spacing: root.px(28)
                    Repeater {
                        model: root.sections
                        delegate: ColumnLayout {
                            id: section
                            required property var modelData
                            width: Math.max(root.px(250), (flow.width - 2 * flow.spacing) / 3 - 1)
                            spacing: root.px(5)
                            Heading {
                                text: section.modelData.title
                                Layout.bottomMargin: root.px(4)
                            }
                            Repeater {
                                model: section.modelData.keys
                                delegate: RowLayout {
                                    id: entry
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: root.px(12)
                                    Txt {
                                        objectName: "helpKeys"
                                        text: entry.modelData.keys
                                        color: theme.accent
                                        font.bold: true
                                        // In a section too narrow for the widest entry
                                        // the keys take a second line too.
                                        wrapMode: Text.Wrap
                                        Layout.preferredWidth: Math.min(root.keyWidth, Math.floor(section.width / 2))
                                        Layout.alignment: Qt.AlignTop
                                    }
                                    Txt {
                                        text: entry.modelData.action
                                        color: theme.foreground
                                        // A long action in a long language takes a second
                                        // line; it is never cut short.
                                        wrapMode: Text.Wrap
                                        Layout.fillWidth: true
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
