// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The mail rules (docs/plans/rules.md R14) through the Go archive
// (gobridge/rules.go): the GTK client's ui/internal/window/
// preferences_rules.go, rules_editor.go and rules_menus.go over
// ui/internal/rulesctl, whose texts are ui/internal/rules'. This object
// only carries the archive's states to the windows (`rules` in QML) and
// their actions back:
//
// - offer(args): what a context menu offers of the rules
//   ({accountId, accountKind, folder: {id, role, selectable, virtual},
//   count} → {createRule, applyRules, applyEnabled}), at once on this
//   thread;
// - `page`: Preferences → Rules while the page shows ({shown, available,
//   loaded, title, description, emptyTitle, emptyDescription, addLabel,
//   editLabel, removeLabel, enabledTip, rows [{id, title, subtitle,
//   conditions, actions, scope, status, problem, outgoing, enabled, busy,
//   canMoveUp, canMoveDown}]}), which PreferencesModel draws;
// - `editor`: the rule editor's state (RuleEditorState of rules.go;
//   {open: false} none), every change; `shape` its structure ({key,
//   conditions, actions}), changed only when the rows are to be built
//   anew, so that a field being typed in keeps the keyboard;
//   editorRequested asks for its window (accountwindows.h
//   RuleEditorHost);
// - question(q) / questionClosed(id): the rules' questions, owner "main"
//   (Apply Rules…), "prefs" (a switch, Remove) or "editor" (Save), in the
//   shape of the calendar's (CalendarQuestion.qml); answered with
//   action("answerQuestion", {id, choice});
// - toast(text) and busy(text) the main window's (Apply Rules…'s result
//   and its progress line, "" when it ended), prefsToast(text)
//   Preferences'.
//
// Actions (action(name, args)): pageEnter, pageLeave, toggle {id, on},
// move {id, delta}, remove {id}, edit {id}, add, createFromMessage
// {message}, apply {accountId, folderId, folderName}, the editor's
// editor* (rules.go editorAction), answerQuestion {id, choice}.
#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

#include <memory>

class GoHost;
class Translator;

namespace malachi {
class Connection;
class Settings;
}

class RulesBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap page READ page NOTIFY pageChanged)
    Q_PROPERTY(QVariantMap editor READ editor NOTIFY editorChanged)
    Q_PROPERTY(QVariantMap shape READ shape NOTIFY shapeChanged)

public:
    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge.
    RulesBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                QObject *parent = nullptr);
    ~RulesBridge() override;

    // Whether this one is the mail rules the archive talks to.
    bool isCurrent() const;

    QVariantMap page() const { return m_page; }
    QVariantMap editor() const { return m_editor; }
    QVariantMap shape() const { return m_shape; }
    bool editorOpen() const { return m_editor.value(QStringLiteral("open")).toBool(); }

    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});
    Q_INVOKABLE QVariantMap offer(const QVariantMap &args) const;

signals:
    void pageChanged();
    void editorChanged();
    void shapeChanged();
    void editorRequested();
    void toast(const QString &text);
    void busy(const QString &text);
    void prefsToast(const QString &text);
    void question(const QVariantMap &question);
    void questionClosed(int id);

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "rules." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    QVariantMap m_page;
    QVariantMap m_editor;
    QVariantMap m_shape;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
