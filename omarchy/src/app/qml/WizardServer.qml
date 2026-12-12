// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

// The rows of one endpoint on the assistant's Servers page (IMAP or SMTP):
// server, port, security, user name and a pinned certificate. The values
// are the core's endpoint's (core/accountwizard.h WizardEndpoint).
ColumnLayout {
    id: ep
    property string prefix: ""
    property string heading: ""
    property var endpoint: null
    property var choices: []

    function px(n) { return Math.round(n * look.scale) }
    function take() { hostField.take() }

    spacing: px(10)
    Layout.topMargin: px(8)

    Heading { text: ep.heading }
    RowLayout {
        Layout.fillWidth: true
        spacing: ep.px(12)
        FormField {
            id: hostField
            objectName: ep.prefix + "Host"
            Layout.fillWidth: true
            title: qsTr("Server")
            text: ep.endpoint ? ep.endpoint.host : ""
            error: ep.endpoint !== null && ep.endpoint.hostError
            onEdited: function (t) { ep.endpoint.host = t }
        }
        FormField {
            objectName: ep.prefix + "Port"
            // A layout fills by default: the port does not.
            Layout.fillWidth: false
            Layout.preferredWidth: ep.px(90)
            title: qsTr("Port")
            numeric: true
            text: ep.endpoint && ep.endpoint.port > 0 ? String(ep.endpoint.port) : ""
            onEdited: function (t) { ep.endpoint.port = t === "" ? 0 : parseInt(t) }
        }
    }
    ChoiceField {
        objectName: ep.prefix + "Security"
        Layout.fillWidth: true
        title: qsTr("Security")
        choices: ep.choices
        index: ep.endpoint ? ep.endpoint.securityIndex : 0
        onChosen: function (i) { ep.endpoint.securityIndex = i }
    }
    FormField {
        objectName: ep.prefix + "Username"
        Layout.fillWidth: true
        title: qsTr("User Name")
        text: ep.endpoint ? ep.endpoint.username : ""
        error: ep.endpoint !== null && ep.endpoint.usernameError
        onEdited: function (t) { ep.endpoint.username = t }
    }
    ColumnLayout {
        visible: ep.endpoint !== null && ep.endpoint.pinVisible
        Layout.fillWidth: true
        spacing: ep.px(2)
        Txt {
            text: qsTr("Pinned Certificate")
            color: look.dim
            font.pixelSize: ep.px(11)
        }
        Txt {
            objectName: ep.prefix + "Pin"
            text: ep.endpoint ? ep.endpoint.pinFingerprint : ""
            color: look.bright
            font.family: "monospace"
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
}
