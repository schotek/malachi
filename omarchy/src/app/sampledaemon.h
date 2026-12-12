// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QHash>
#include <QTemporaryDir>

#include <functional>

class QLocalSocket;

// MALACHI_OMARCHY_SAMPLES=1: a daemon inside this process that answers the
// client's calls with invented accounts, folders and mail, so that the
// window can be looked at with no malachid, no account and no network.
// The window does not know: it is fed through the same connection, the
// same controllers and the same models as with malachid (docs/api.md §1:
// the handshake, then JSON-RPC lines), which is what makes the look worth
// taking. Marking, starring and moving change the invented mail for the
// run, and so does writing: a saved draft is listed in Drafts and a sent
// one in Sent; nothing is stored and nothing leaves the process. The
// account assistant is answered too: a server is discovered for any
// address (one whose domain has "untrusted" in it refuses its
// certificate), every test connects, and an added account stays for the
// run; Preferences reads and writes an invented set; signing in through
// the browser is refused (no browser is ever opened for the samples).
//
// Every name, address and company in it is made up.
class SampleDaemon : public QObject {
    Q_OBJECT

public:
    explicit SampleDaemon(QObject *parent = nullptr);
    ~SampleDaemon() override;

    // Listens on a socket in a private temporary directory, with its key
    // beside it as malachid leaves it.
    bool start();
    QString socketPath() const { return m_socketPath; }

    // The server refused the invented mail account's password, or the
    // site the invented Jira account's token: the notification malachid
    // sends then (for a look at the banner).
    void refusePassword(bool jira = false);
    // The invented Jira account, for a look at its settings.
    static QString jiraAccountId() { return QStringLiteral("acc_sample_jira"); }

    // The invented mail, for the test that checks it is invented.
    QJsonArray accounts() const { return m_accounts; }
    QJsonArray messages() const { return m_messages; }
    QJsonArray drafts() const {
        QJsonArray out;
        for (const QJsonObject &d : m_drafts)
            out.append(d);
        return out;
    }

private:
    void accept();
    void read(QLocalSocket *peer);
    void handle(QLocalSocket *peer, const QJsonObject &message);
    QJsonObject answer(const QString &method, const QJsonObject &params);
    void fill();
    // The Jira assistant (stage Q4b): an invented site answers for any
    // host of example.com or .invalid ("datacenter" in its name: a Data
    // Center site), and none other; its spaces and statuses are invented,
    // a token with "bad" in it is refused, and an added account has a
    // folder per chosen space and the views.
    QJsonObject detectSite(const QString &url);
    QJsonObject listSpaces(const QJsonObject &params);
    QJsonObject addJira(const QJsonObject &config);
    // The issues of the Jira account (stage Q4b): WEB-42 with a
    // description, an event and a comment, WEB-57, and the service-desk
    // request SD-7 whose comments are public or internal. issue.transitions
    // offers one workflow, its Resolve needing input (refused by
    // issue.transition); a reply on an issue is a comment draft, and a
    // sent comment is an item of its issue, as Jira's are once the outbox
    // sent them.
    void fillIssues(const std::function<void(const char *, const char *, const char *, const QString &, const QString &,
                                             const QString &, const QString &, const QJsonArray &, int, const QString &,
                                             const QJsonArray &)> &add);
    QJsonObject issueAnswer(const QString &method, const QJsonObject &params);
    QJsonObject commentDraft(const QJsonObject &original);
    QJsonObject sendComment(const QJsonObject &draft);

    QJsonArray foldersOf(const QString &account) const;
    QJsonArray listed(const QJsonObject &params) const;
    QJsonObject thread(const QString &id, const QJsonArray &members, const QString &folderId = QString()) const;
    // The thread's own messages in Sent outside folderId, and its drafts.
    QJsonArray sentOf(const QString &thread, const QString &folderId) const;
    QJsonArray draftsOf(const QString &thread) const;
    void draftsChanged();
    QJsonObject find(const QString &id) const;
    void change(const QJsonArray &ids, const std::function<void(QJsonObject *)> &how);

    QTemporaryDir m_dir;
    QLocalServer m_server;
    QString m_socketPath;
    QByteArray m_key;
    QPointer<QLocalSocket> m_peer;
    QByteArray m_buffer;
    QByteArray m_clientNonce, m_daemonNonce;
    bool m_authenticated = false;

    QJsonArray m_accounts;
    QJsonArray m_folders;
    QJsonArray m_messages;
    QHash<QString, QJsonObject> m_bodies;
    QHash<QString, QJsonObject> m_drafts;
    // The unsubscribe offers message.get adds (api.UnsubscribeOffer), by
    // message: the invented newsletter's one-click offer, remembered as
    // used once message.unsubscribe answered.
    QHash<QString, QJsonObject> m_offers;
    int m_serial = 0;

    // The assistant, Preferences and the banners: the daemon's set, the
    // known senders, and what a call answers instead of a result (an
    // error) or after it (notifications).
    QJsonObject m_preferences;
    QJsonArray m_senders;
    QJsonObject m_failure;
    // Notifications sent after the answer: {method, params}.
    QList<QJsonObject> m_notifications;
};
