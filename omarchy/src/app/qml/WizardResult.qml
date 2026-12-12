// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A row of the assistant's results: the endpoint, and what its test said.
// `icon` is the GTK icon the core names (a check, an error, a warning).
RowLayout {
    id: row
    property string title: ""
    property string icon: ""
    property string text: ""
    readonly property bool bad: icon.indexOf("error") >= 0 || icon.indexOf("warning") >= 0

    spacing: Math.round(12 * look.scale)
    Layout.fillWidth: true

    Txt {
        Layout.alignment: Qt.AlignTop
        text: row.icon.indexOf("error") >= 0 ? "✗" : row.icon.indexOf("warning") >= 0 ? "!" : row.icon !== "" ? "✓" : ""
        color: row.bad ? theme.accent : look.bright
        font.bold: true
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: Math.round(2 * look.scale)
        Txt {
            text: row.title
            color: look.bright
            Layout.fillWidth: true
            elide: Text.ElideRight
        }
        Txt {
            text: row.text
            color: theme.foreground
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
}
