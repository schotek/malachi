// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Signature Details (GTK signature_details.go, an adw.Dialog over the
// window whose badge was clicked): the verdict's heading and explanation,
// the signer and the certificate or key as plain text (label and value,
// a fingerprint monospace), the daemon's notes, the certificate chain's
// sections, the caveat, and the actions the verdict allows (Check
// Revocation, Import Key, Confirm Key…). Everything is signed mail's
// (`signatures.details`, signature.DetailsFor); the window draws it in
// the idiom of the other dialogs: Tab walks the actions, Space does the
// focused one, Escape closes. Confirm This Key? is asked over it.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Malachi

ApplicationWindow {
    id: sw
    required property var host
    readonly property var details: signatures.details || ({})
    readonly property bool asking: question.open

    width: px(560)
    height: px(600)
    minimumWidth: px(420)
    minimumHeight: px(360)
    title: sw.details.title || ""
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }
    function goBack() {
        if (question.open)
            question.cancel()
        else
            sw.host.dismiss()
    }

    onClosing: sw.host.closing()

    Shortcut { sequence: "Escape"; onActivated: sw.goBack() }
    // The question's keys: Enter its default (Cancel), Ctrl+Enter its yes.
    Shortcut { sequence: "Return"; enabled: sw.asking; onActivated: question.accept() }
    Shortcut { sequence: "Enter"; enabled: sw.asking; onActivated: question.accept() }
    Shortcut { sequence: "Ctrl+Return"; enabled: sw.asking; onActivated: question.answer("confirm") }
    Shortcut { sequence: "Ctrl+Enter"; enabled: sw.asking; onActivated: question.answer("confirm") }

    // Signed mail's questions of the dialog (Confirm This Key?).
    Connections {
        target: signatures
        function onQuestion(q) {
            if (q.owner === "details")
                question.show(q, signatures)
        }
        function onQuestionClosed(id) { question.withdraw(id) }
    }

    // A label and its value (signature.DetailRow), the value selectable.
    component DetailRow: ColumnLayout {
        id: detailRow
        required property var modelData
        spacing: sw.px(2)
        Layout.fillWidth: true
        Txt {
            text: detailRow.modelData.label || ""
            color: look.dim
            font.pixelSize: sw.px(11)
            Layout.fillWidth: true
            elide: Text.ElideRight
        }
        TextEdit {
            objectName: "signatureValue"
            text: detailRow.modelData.value || ""
            readOnly: true
            selectByMouse: true
            textFormat: TextEdit.PlainText
            wrapMode: detailRow.modelData.mono ? TextEdit.WrapAnywhere : TextEdit.Wrap
            font.family: "monospace"
            font.pixelSize: sw.px(13)
            color: theme.foreground
            selectionColor: look.selection
            selectedTextColor: look.bright
            activeFocusOnTab: false
            Layout.fillWidth: true
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: sw.px(24)
            Layout.rightMargin: sw.px(24)
            Layout.topMargin: sw.px(18)
            Layout.bottomMargin: sw.px(12)
            spacing: sw.px(6)
            RowLayout {
                spacing: sw.px(8)
                Layout.fillWidth: true
                Txt {
                    visible: actionStyle.iconFamily !== ""
                    readonly property string glyphId: ({ good: "sigGood", goodSeen: "sigGoodSeen", warning: "sigWarning", bad: "sigBad", neutral: "sigNeutral" })[sw.details.icon || "neutral"] || "sigNeutral"
                    text: actionStyle.glyph(glyphId)
                    font.family: actionStyle.iconFamily
                    color: sw.details.severity === "good" ? (theme.colors.green || theme.accent)
                         : sw.details.severity === "warning" ? (theme.colors.yellow || theme.colors.orange || theme.accent)
                         : sw.details.severity === "bad" ? look.danger : look.dim
                }
                Txt {
                    objectName: "signatureHeading"
                    text: sw.details.heading || ""
                    color: look.bright
                    font.bold: true
                    font.pixelSize: sw.px(15)
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
            Txt {
                objectName: "signatureExplanation"
                visible: text !== ""
                text: sw.details.explanation || ""
                color: theme.foreground
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }

        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: form.implicitHeight + sw.px(36)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: form
                x: sw.px(24)
                y: sw.px(18)
                width: scroller.width - sw.px(48)
                spacing: sw.px(10)

                // While message.signature has not answered.
                BusyIndicator {
                    objectName: "signatureLoading"
                    visible: sw.details.loading === true
                    running: visible
                    Layout.alignment: Qt.AlignHCenter
                }
                Repeater {
                    model: sw.details.rows || []
                    delegate: DetailRow {}
                }
                // The daemon's notes, each a line of its own.
                Repeater {
                    model: sw.details.notes || []
                    delegate: Txt {
                        required property var modelData
                        objectName: "signatureNote"
                        text: String(modelData)
                        color: theme.foreground
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
                // The certificate chain's (S/MIME) or the key's sections.
                Repeater {
                    model: sw.details.sections || []
                    delegate: ColumnLayout {
                        id: section
                        required property var modelData
                        spacing: sw.px(8)
                        Layout.fillWidth: true
                        Layout.topMargin: sw.px(6)
                        Heading {
                            text: section.modelData.title || ""
                            Layout.fillWidth: true
                        }
                        Repeater {
                            model: section.modelData.rows || []
                            delegate: DetailRow {}
                        }
                    }
                }
                Txt {
                    objectName: "signatureCaveat"
                    visible: text !== ""
                    text: sw.details.caveat || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    Layout.topMargin: sw.px(6)
                }
                // The actions the verdict allows, in GTK's order.
                Repeater {
                    model: sw.details.buttons || []
                    delegate: CheckRow {
                        required property var modelData
                        objectName: "signatureAction_" + modelData.id
                        Layout.fillWidth: true
                        box: false
                        title: translator.plain(modelData.label || "")
                        editable: modelData.enabled === true && !sw.asking
                        onToggled: signatures.action(modelData.id)
                    }
                }
                // Check Revocation's caption while it runs or after.
                Txt {
                    objectName: "signatureRevocation"
                    visible: text !== ""
                    text: sw.details.revocationCaption || ""
                    color: look.dim
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Txt {
                    objectName: "signatureProblem"
                    visible: text !== ""
                    text: sw.details.problem || ""
                    color: look.danger
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
        }

        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "signatureKeys"
            Layout.fillWidth: true
            Layout.leftMargin: sw.px(24)
            Layout.rightMargin: sw.px(24)
            Layout.topMargin: sw.px(10)
            Layout.bottomMargin: sw.px(12)
            spacing: sw.px(22)
            layoutDirection: actionStyle.icons ? Qt.RightToLeft : Qt.LeftToRight
            KeyHint {
                action: "nextField"
                // Only a key: not in the mouse look.
                visible: !actionStyle.icons && (sw.details.buttons || []).length > 0
                keys: "Tab"
                // Omarchy catalog (omarchy/po)
                label: qsTr("Next field")
                clickable: false
            }
            KeyHint {
                button: true
                action: "cancel"
                objectName: "signatureClose"
                keys: "Esc"
                label: translator.plain(sw.details.close || "")
                onActivated: sw.host.dismiss()
            }
        }
    }

    CalendarQuestion {
        id: question
        anchors.fill: parent
        target: signatures
        confirmKeys: "Ctrl+Enter"
    }

    Toast {
        source: sw.host
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: sw.px(56)
    }
}
