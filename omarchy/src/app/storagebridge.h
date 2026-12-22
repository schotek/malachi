// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The web storage assistant (docs/plans/web-storage.md §2.2) through the
// Go archive (gobridge/storage.go): ui/internal/storagectl's Controller,
// whose texts it publishes translated. This object only carries the
// archive's state to the window (`webStorage` in QML,
// StorageWizardWindow.qml) and its actions back:
//
// - `state`: the assistant ({open: false} none; StorageState of
//   storage.go: editing, page "server" | "signIn" | "folder", canGoBack,
//   title, pageTitle, progress, busy, error, errorField ("server",
//   "username", "password", "newFolder", ""), offersTrust, pinned,
//   server, serverProblem, canDetect, provider, serverUrl, host, product,
//   loginFlow, browserSignIn, manual, waiting, signedInAs, username,
//   hasPassword (never the password), passwordLabel, passwordPlaceholder,
//   name, namePlaceholder, canContinue, path, crumbs [{name, path}],
//   folders [{name, path}], listed, empty, truncated, canUp, suggest,
//   newFolderName, newFolderProblem, canCreateFolder, folderNote,
//   canUseFolder, useLabel, canSignInAgain, texts {…}, trust (the
//   certificate confirmation, as the CalDAV sheet's; null none));
// - raised(): the assistant was asked for again while open;
// - openUrl(url): the browser sign-in's address (http or https), for the
//   desktop's browser.
//
// Actions (action(name, args)): open {} (a new account) or open
// {accountId, config} (editing that account), server {text}, name
// {text}, credentials {username, password}, manual {on}, newFolderName
// {text}, next, back, signInWithBrowser, cancelSignIn, signInAgain,
// openFolder {path}, up, createFolder, createSuggested, useFolder,
// trust, trustConfirm, trustCancel, close.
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

class StorageBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)

public:
    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge.
    StorageBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                  QObject *parent = nullptr);
    ~StorageBridge() override;

    // Whether this one is the assistant the archive talks to.
    bool isCurrent() const;

    QVariantMap state() const { return m_state; }
    bool isOpen() const { return m_state.value(QStringLiteral("open")).toBool(); }

    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});

signals:
    void stateChanged();
    void raised();
    void openUrl(const QString &url);

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "storage." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    QVariantMap m_state;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
