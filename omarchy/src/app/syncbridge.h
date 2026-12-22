// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The sync group (docs/plans/instance-sync.md, docs/api.md §4.25)
// through the Go archive (gobridge/syncgroup.go): ui/internal/syncctl's
// Controller, whose texts it publishes translated. It runs from the
// start: the main window's bar follows the group's status whether
// Preferences is open or not. This object only carries the archive's
// state to the windows (`syncGroup` in QML: Preferences → Sync through
// PreferencesModel::setSyncPage, the sheets in SyncSheet.qml, the bar in
// Main.qml) and their actions back:
//
// - `state`: SyncState of syncgroup.go: loaded, phase ("none", "locked",
//   "running", "error"), noStorage, storages [{id, name}], storage,
//   canSetUp, ended, statusLine, deviceName, devices [{id, name, line,
//   this, canRemove}], conflicts, waiting, keyNote, canSyncNow, unlocked,
//   progress, busy, error, sheet ("" | "create" | "join" | "unlock" |
//   "changePassword" | "remove" | "leave" | "conflicts"), form {title,
//   hasPassword, hasAgain, hasCurrent (never a password),
//   passwordProblem, deviceName, remember, initial, newKey, deleteFiles,
//   body, primary, canSubmit}, conflictRows [{id, subject, kind, local,
//   remote, remoteName, remoteDevice, take}], takeAll [{id, name}],
//   canResolve, bar {kind ("" | "locked" | "conflicts" | "ended"), text,
//   action}, texts {…}. Every string is plain text: names of other
//   computers and subjects come from other instances and mail.
//
// Actions (action(name, args)): chooseStorage {id}, setUp, unlock,
// changePassword, remove {id}, leave, lock, syncNow, activated (a window
// became active: a quiet round when the rules allow), resolve, password
// {text}, again {text}, current {text}, deviceName {text}, remember {on},
// initial {value}, newKey {on}, deleteFiles {on}, choose {id, value},
// chooseAll {id}, cancel, submit. A password goes from the sheet's field
// through here to the archive and the daemon's call; this object keeps
// none and logs none.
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

class SyncBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)

public:
    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge.
    SyncBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
               QObject *parent = nullptr);
    ~SyncBridge() override;

    // Whether this one is the sync group the archive talks to.
    bool isCurrent() const;

    QVariantMap state() const { return m_state; }

    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});

signals:
    void stateChanged();

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "sync." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    QVariantMap m_state;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
