// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The rule editor (GTK rules_editor.go and rules_editor.blp, an
// Adw.Dialog): the rule's name, the account it applies to, how its
// conditions combine, the conditions (field, comparison, value), the
// actions with what each needs (Move To's folder, Forward To's address,
// Reply Automatically's subject and text), Stop processing more rules,
// Rule is on, and Try It over a folder. Everything is the rules bridge's
// (`rules.editor`, rulesctl.Editor); the window draws it and sends each
// edit back. The rows are built anew only when `rules.shape` changes (a
// field chosen, an action added, the account's folders read), so that a
// field being typed in keeps the keyboard, and a typed field is filled
// once, as it is made (the bridge never writes over what is typed).
// Every name and value is plain text: a rule may be made from mail.
// Tab walks the fields, ← → choose, Space switches or does; Enter saves
// (Ctrl+Enter in the reply's text), Escape cancels. Send Mail
// Automatically? is asked over it.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: rw
    required property var host
    readonly property var ed: rules.editor || ({})
    readonly property var shape: rules.shape || ({})
    readonly property bool asking: question.open
    // The reply's text has the keyboard: Enter is a new line there.
    readonly property bool inReply: rw.activeFocusItem !== null && rw.activeFocusItem.objectName === "ruleReplyText"

    // The rows by the structure: a new list (a new key) builds them anew.
    readonly property var conditionSlots: rw.slots(rw.shape.conditions)
    readonly property var actionSlots: rw.slots(rw.shape.actions)

    width: px(640)
    height: px(680)
    minimumWidth: px(460)
    minimumHeight: px(400)
    title: translator.plain(rw.ed.title || "")
    color: theme.background
    font.family: "monospace"
    font.pixelSize: px(13)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    function px(size) { return Math.round(size * look.scale) }
    function slots(n) {
        const key = rw.shape.key || ""
        const out = []
        for (let i = 0; i < (n || 0); ++i)
            out.push(key + "#" + i)
        return out
    }
    function save() {
        if (rw.ed.canSave === true && !rw.asking)
            rules.action("editorSave")
    }
    function goBack() {
        if (question.open)
            question.cancel()
        else
            rw.host.dismiss()
    }
    function goOn() {
        if (question.open)
            question.accept()
        else
            rw.save()
    }
    function confirm() {
        if (question.open)
            question.answer("confirm")
        else
            rw.save()
    }

    onClosing: rw.host.closing()
    Component.onCompleted: nameField.take()

    Shortcut { sequence: "Escape"; onActivated: rw.goBack() }
    Shortcut { sequence: "Return"; enabled: !rw.inReply || rw.asking; onActivated: rw.goOn() }
    Shortcut { sequence: "Enter"; enabled: !rw.inReply || rw.asking; onActivated: rw.goOn() }
    // Save from anywhere, the reply's text too; a question's yes.
    Shortcut { sequence: "Ctrl+Return"; onActivated: rw.confirm() }
    Shortcut { sequence: "Ctrl+Enter"; onActivated: rw.confirm() }

    // The rules' questions of the editor (Send Mail Automatically? of
    // Save, rules_editor.go askRulesQuestion over the dialog).
    Connections {
        target: rules
        function onQuestion(q) {
            if (q.owner === "editor")
                question.show(q, rules)
        }
        function onQuestionClosed(id) { question.withdraw(id) }
    }

    // A problem of the row above it, in the colour of danger.
    component Problem: Txt {
        visible: text !== ""
        color: look.danger
        font.pixelSize: rw.px(11)
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: form.implicitHeight + rw.px(36)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            ColumnLayout {
                id: form
                x: rw.px(24)
                y: rw.px(18)
                width: scroller.width - rw.px(48)
                spacing: rw.px(10)

                FormField {
                    id: nameField
                    objectName: "ruleName"
                    Layout.fillWidth: true
                    title: rw.ed.nameLabel || ""
                    error: (rw.ed.nameProblem || "") !== ""
                    onEdited: function (text) { rules.action("editorName", { text: text }) }
                    // Once: what is typed is the field's.
                    Component.onCompleted: nameField.text = rw.ed.name || ""
                }
                Problem { objectName: "ruleNameProblem"; text: rw.ed.nameProblem || "" }
                ChoiceField {
                    objectName: "ruleAccount"
                    Layout.fillWidth: true
                    title: rw.ed.accountLabel || ""
                    choices: rw.ed.accounts || []
                    index: rw.ed.account || 0
                    onChosen: function (i) { rules.action("editorAccount", { choice: i }) }
                }
                ChoiceField {
                    objectName: "ruleMatch"
                    Layout.fillWidth: true
                    title: rw.ed.matchLabel || ""
                    choices: rw.ed.matches || []
                    index: rw.ed.match || 0
                    onChosen: function (i) { rules.action("editorMatch", { choice: i }) }
                }

                // The conditions, one block each.
                Repeater {
                    objectName: "ruleConditions"
                    model: rw.conditionSlots
                    delegate: ColumnLayout {
                        id: condition
                        required property int index
                        readonly property var c: (rw.ed.conditions || [])[index] || ({})
                        objectName: "ruleCondition" + index
                        Layout.fillWidth: true
                        Layout.topMargin: rw.px(6)
                        spacing: rw.px(6)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: rw.px(10)
                            ChoiceField {
                                objectName: "ruleConditionField" + condition.index
                                Layout.fillWidth: true
                                choices: condition.c.fields || []
                                index: condition.c.field || 0
                                onChosen: function (i) {
                                    rules.action("editorConditionField", { index: condition.index, choice: i })
                                }
                            }
                            ChoiceField {
                                objectName: "ruleConditionOp" + condition.index
                                Layout.fillWidth: true
                                choices: condition.c.ops || []
                                index: condition.c.op || 0
                                onChosen: function (i) {
                                    rules.action("editorConditionOp", { index: condition.index, choice: i })
                                }
                            }
                        }
                        // A bulk kind or attachments: chosen.
                        ChoiceField {
                            objectName: "ruleConditionChoice" + condition.index
                            visible: condition.c.choice === true
                            Layout.fillWidth: true
                            choices: condition.c.choices || []
                            index: condition.c.choiceIndex || 0
                            onChosen: function (i) {
                                rules.action("editorConditionChoice", { index: condition.index, choice: i })
                            }
                        }
                        FormField {
                            id: valueField
                            objectName: "ruleConditionValue" + condition.index
                            visible: condition.c.choice !== true
                            Layout.fillWidth: true
                            placeholder: condition.c.placeholder || ""
                            error: (condition.c.problem || "") !== ""
                            onEdited: function (text) {
                                rules.action("editorConditionValue", { index: condition.index, text: text })
                            }
                            Component.onCompleted: valueField.text = condition.c.value || ""
                        }
                        Problem { text: condition.c.problem || "" }
                        CheckRow {
                            objectName: "ruleRemoveCondition" + condition.index
                            Layout.fillWidth: true
                            box: false
                            title: translator.plain(rw.ed.removeRow || "")
                            onToggled: rules.action("editorRemoveCondition", { index: condition.index })
                        }
                    }
                }
                Problem { objectName: "ruleConditionsProblem"; text: rw.ed.conditionsProblem || "" }
                CheckRow {
                    objectName: "ruleAddCondition"
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(rw.ed.addCondition || "")
                    editable: rw.ed.canAddCondition === true
                    onToggled: rules.action("editorAddCondition")
                }

                Heading {
                    text: rw.ed.actionsHeading || ""
                    Layout.fillWidth: true
                    Layout.topMargin: rw.px(10)
                }
                Repeater {
                    objectName: "ruleActions"
                    model: rw.actionSlots
                    delegate: ColumnLayout {
                        id: action
                        required property int index
                        readonly property var a: (rw.ed.actions || [])[index] || ({})
                        objectName: "ruleAction" + index
                        Layout.fillWidth: true
                        Layout.topMargin: rw.px(4)
                        spacing: rw.px(6)
                        Txt {
                            objectName: "ruleActionTitle" + action.index
                            text: action.a.title || ""
                            color: look.bright
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        // Move To: Choose a Folder, then the account's
                        // folders.
                        ChoiceField {
                            objectName: "ruleActionFolder" + action.index
                            visible: action.a.kind === "move"
                            Layout.fillWidth: true
                            choices: action.a.folders || []
                            index: action.a.folder || 0
                            onChosen: function (i) { rules.action("editorActionFolder", { index: action.index, choice: i }) }
                        }
                        FormField {
                            id: toField
                            objectName: "ruleActionTo" + action.index
                            visible: action.a.kind === "forward"
                            Layout.fillWidth: true
                            placeholder: action.a.toPlaceholder || ""
                            onEdited: function (text) { rules.action("editorActionTo", { index: action.index, text: text }) }
                            Component.onCompleted: toField.text = action.a.to || ""
                        }
                        FormField {
                            id: subjectField
                            objectName: "ruleActionSubject" + action.index
                            visible: action.a.kind === "autoReply"
                            Layout.fillWidth: true
                            placeholder: action.a.subjectPlaceholder || ""
                            onEdited: function (text) { rules.action("editorActionSubject", { index: action.index, text: text }) }
                            Component.onCompleted: subjectField.text = action.a.subject || ""
                        }
                        // Reply Automatically's text: lines of plain text.
                        Rectangle {
                            visible: action.a.kind === "autoReply"
                            Layout.fillWidth: true
                            Layout.preferredHeight: rw.px(96)
                            radius: theme.radius
                            color: "transparent"
                            border.width: replyText.activeFocus ? 2 : 1
                            border.color: replyText.activeFocus ? theme.accent : look.line
                            TextEdit {
                                id: replyText
                                objectName: "ruleReplyText"
                                property bool ready: false
                                anchors.fill: parent
                                anchors.margins: rw.px(8)
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                font.family: "monospace"
                                font.pixelSize: rw.px(13)
                                color: look.bright
                                selectionColor: look.selection
                                selectedTextColor: look.bright
                                selectByMouse: true
                                clip: true
                                activeFocusOnTab: action.a.kind === "autoReply"
                                // Tab leaves the text for the next row.
                                KeyNavigation.priority: KeyNavigation.BeforeItem
                                KeyNavigation.tab: removeAction
                                KeyNavigation.backtab: subjectField.field
                                onTextChanged: {
                                    if (replyText.ready)
                                        rules.action("editorActionText", { index: action.index, text: replyText.text })
                                }
                                Component.onCompleted: {
                                    replyText.text = action.a.text || ""
                                    replyText.ready = true
                                }
                                Txt {
                                    visible: replyText.text === "" && text !== ""
                                    text: action.a.textPlaceholder || ""
                                    color: look.dim
                                    font: replyText.font
                                    elide: Text.ElideRight
                                    width: parent.width
                                }
                            }
                        }
                        // What an action that sends mail does.
                        Txt {
                            visible: text !== ""
                            text: action.a.hint || ""
                            color: look.dim
                            font.pixelSize: rw.px(11)
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        Problem { text: action.a.problem || "" }
                        CheckRow {
                            id: removeAction
                            objectName: "ruleRemoveAction" + action.index
                            Layout.fillWidth: true
                            box: false
                            title: translator.plain(rw.ed.removeRow || "")
                            onToggled: rules.action("editorRemoveAction", { index: action.index })
                        }
                    }
                }
                Problem { objectName: "ruleActionsProblem"; text: rw.ed.actionsProblem || "" }
                // Add Action's menu as rows: the kinds the rule may still
                // take.
                Txt {
                    visible: (rw.ed.available || []).length > 0
                    text: translator.plain(rw.ed.addAction || "")
                    color: look.dim
                    font.pixelSize: rw.px(11)
                    Layout.fillWidth: true
                }
                Repeater {
                    model: rw.ed.available || []
                    delegate: CheckRow {
                        required property var modelData
                        objectName: "ruleAddAction_" + modelData.kind
                        Layout.fillWidth: true
                        box: false
                        title: modelData.title || ""
                        onToggled: rules.action("editorAddAction", { kind: modelData.kind })
                    }
                }

                CheckRow {
                    objectName: "ruleStop"
                    Layout.fillWidth: true
                    Layout.topMargin: rw.px(10)
                    title: rw.ed.stopLabel || ""
                    subtitle: rw.ed.stopHint || ""
                    checked: rw.ed.stop === true
                    onToggled: rules.action("editorStop", { on: rw.ed.stop !== true })
                }
                CheckRow {
                    objectName: "ruleEnabled"
                    Layout.fillWidth: true
                    title: rw.ed.enabledLabel || ""
                    checked: rw.ed.enabled === true
                    onToggled: rules.action("editorEnabled", { on: rw.ed.enabled !== true })
                }

                // Try It: how many stored messages of a folder match.
                ChoiceField {
                    objectName: "ruleTestFolder"
                    visible: (rw.ed.testFolders || []).length > 0
                    Layout.fillWidth: true
                    Layout.topMargin: rw.px(10)
                    title: rw.ed.testLabel || ""
                    choices: rw.ed.testFolders || []
                    index: Math.max(0, rw.ed.testFolder || 0)
                    onChosen: function (i) { rules.action("editorTestFolder", { choice: i }) }
                }
                CheckRow {
                    objectName: "ruleTest"
                    Layout.fillWidth: true
                    box: false
                    title: translator.plain(rw.ed.testButton || "")
                    editable: rw.ed.canTest === true && rw.ed.testing !== true
                    onToggled: rules.action("editorTest")
                }
                BusyIndicator {
                    visible: rw.ed.testing === true
                    running: visible
                    Layout.preferredHeight: rw.px(24)
                    Layout.preferredWidth: rw.px(24)
                }
                Txt {
                    objectName: "ruleTestResult"
                    visible: text !== ""
                    text: rw.ed.testText || ""
                    color: rw.ed.testFailed === true ? look.danger : theme.foreground
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Problem { objectName: "ruleSaveError"; text: rw.ed.error || "" }
            }
        }
        Rule { Layout.fillWidth: true; Layout.preferredHeight: 1 }
        Flow {
            objectName: "ruleKeys"
            Layout.fillWidth: true
            Layout.leftMargin: rw.px(24)
            Layout.rightMargin: rw.px(24)
            Layout.topMargin: rw.px(10)
            Layout.bottomMargin: rw.px(12)
            spacing: rw.px(22)
            layoutDirection: actionStyle.icons ? Qt.RightToLeft : Qt.LeftToRight
            KeyHint {
                button: true
                primary: true
                action: "ruleSave"
                objectName: "ruleSaveHint"
                keys: "Enter"
                label: translator.plain(rw.ed.save || "")
                enabled_: rw.ed.canSave === true && !rw.asking
                onActivated: rw.save()
            }
            KeyHint {
                button: true
                action: "cancel"
                objectName: "ruleCancelHint"
                keys: "Esc"
                label: translator.plain(rw.ed.cancel || "")
                onActivated: rw.host.dismiss()
            }
            KeyHint {
                action: "nextField"
                // Only a key: not in the mouse look.
                visible: !actionStyle.icons
                keys: "Tab"
                // Omarchy catalog (omarchy/po)
                label: qsTr("Next field")
                clickable: false
            }
        }
    }
    CalendarQuestion {
        id: question
        anchors.fill: parent
        target: rules
        confirmKeys: "Ctrl+Enter"
    }
    Toast {
        source: rw.host
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: rw.px(56)
    }
}
