// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// A list of texts of a Jira account's settings (GTK jiraaccount/lists.go):
// its title and what it is for, the entries, the entries offered with one
// key, and a field for a new one. Every rule is the controller's
// (core/jiraaccountcontroller.h): what is typed is kept there as it is
// typed, Enter in the field adds it (the window's key calls commit()),
// and why an entry was refused stands under the field. Tab walks the
// entries, the offers and the field; Delete removes the entry with the
// keyboard, Space takes an offer.
ColumnLayout {
    id: root
    // The controller and the list (JiraAccountController.List).
    property var settings: null
    property int list: 0
    // Bumped by the window whenever the controller changed: what a call
    // of it says is read again.
    property int rev: 0
    property string title: ""
    property string subtitle: ""
    property string placeholder: ""
    property string removeLabel: ""
    // The key of Remove, from the window's table (app/keytable.h).
    property string removeKey: ""
    property bool editable: true
    readonly property alias field: line.field

    readonly property var entries: (rev, settings ? settings.entries(list) : [])
    readonly property var offers: (rev, settings ? settings.suggestionList(list) : [])
    readonly property string problem: (rev, settings ? settings.problem(list) : "")

    function px(n) { return Math.round(n * look.scale) }
    function take() { line.take() }
    // Enter in the field: added, and the field emptied; false when the
    // entry was refused (problem says why).
    function commit() {
        if (!root.settings)
            return false
        const ok = root.settings.commit(root.list)
        if (ok)
            line.field.text = ""
        return ok
    }

    spacing: px(4)
    opacity: editable ? 1 : 0.55

    // What was typed goes with Save as well: the field shows what the
    // controller keeps.
    onRevChanged: {
        if (root.settings && line.field.text !== root.settings.pending(root.list))
            line.field.text = root.settings.pending(root.list)
    }

    Txt {
        text: root.title
        color: theme.foreground
        elide: Text.ElideRight
        Layout.fillWidth: true
    }
    Txt {
        visible: text !== ""
        text: root.subtitle
        color: look.dim
        font.pixelSize: root.px(11)
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    Repeater {
        model: root.entries.length
        delegate: Rectangle {
            id: entry
            required property int index
            objectName: root.objectName + "Entry" + index
            Layout.fillWidth: true
            implicitHeight: entryLine.implicitHeight + root.px(8)
            radius: theme.radius
            color: activeFocus ? look.selection : "transparent"
            activeFocusOnTab: true
            Keys.onDeletePressed: {
                if (!root.editable)
                    return
                // The entry's delegate goes with the entry: the editor is
                // held before.
                const editor = root
                editor.settings.removeEntry(editor.list, entry.index)
                editor.take()
            }
            RowLayout {
                id: entryLine
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: root.px(8)
                anchors.rightMargin: root.px(8)
                spacing: root.px(10)
                Txt {
                    text: "•"
                    color: look.dim
                }
                Txt {
                    objectName: root.objectName + "EntryText" + entry.index
                    text: root.entries[entry.index] || ""
                    color: entry.activeFocus ? look.bright : theme.foreground
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                KeyHint {
                    button: true
                    action: "prefsRemove"
                    visible: entry.activeFocus
                    keys: root.removeKey
                    label: root.removeLabel
                    onActivated: if (root.editable) root.settings.removeEntry(root.list, entry.index)
                }
            }
            MouseArea {
                anchors.fill: parent
                z: -1
                onClicked: entry.forceActiveFocus()
            }
        }
    }
    Repeater {
        model: root.offers.length
        delegate: CheckRow {
            required property int index
            readonly property var offer: root.offers[index] || ({})
            objectName: root.objectName + "Offer" + index
            Layout.fillWidth: true
            box: false
            title: offer.label || ""
            editable: root.editable
            onToggled: root.settings.addSuggestion(root.list, offer.value)
        }
    }
    // The field of the account assistant without its title: what it
    // holds is the controller's, told as it is typed.
    FormField {
        id: line
        objectName: root.objectName
        Layout.fillWidth: true
        placeholder: root.placeholder
        error: root.problem !== ""
        locked: !root.editable
        onEdited: function (t) { if (root.settings) root.settings.setPending(root.list, t) }
    }
    Txt {
        visible: text !== ""
        objectName: root.objectName + "Problem"
        text: root.problem
        color: look.danger
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
}
