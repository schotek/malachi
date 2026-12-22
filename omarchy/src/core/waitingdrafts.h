// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/pendingdraft/waiting.go, and the glue of
// ui/internal/window/waiting_drafts.go without its widgets.
//
// The drafts an assistant left for the user (draft.list with assistant,
// docs/api.md §4.5: saved by the MCP bridge, not opened since) are a hint
// at the end of the main window's status bar, in every mode: one names
// its subject and a click opens it in the compose window, several are
// counted and a click shows the Drafts folder of the newest one's
// account. The daemon takes a draft off the list when it is opened,
// edited, sent or deleted, and notify.draftsChanged says when to ask
// again. Every string of a draft is shown as plain text only.
#pragma once

#include "core/apicompose.h"
#include "core/catalog.h"
#include "core/composeparams.h"

#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>

namespace malachi {

class Connection;
class RpcClient;
struct CallResult;

namespace pendingdraft {

// WaitingSubjectRunes caps the subject the hint names (code points).
inline constexpr int WaitingSubjectRunes = 60;

// The hint for the drafts (newest first, as the daemon lists them); ""
// when there are none.
QString waitingText(const QList<Draft> &drafts, const Catalog &tr);
// What a click on the hint does, said as its tooltip.
QString waitingTooltip(const QList<Draft> &drafts, const Catalog &tr);

// What a click on the hint does (WaitingOpens).
struct WaitingOpen {
    bool ok = false;     // false: there are none
    bool single = false; // true: open `draft` in the compose window
    Draft draft;
    QString accountId; // otherwise: the Drafts folder of this account
};
WaitingOpen waitingOpens(const QList<Draft> &drafts);

// A draft's subject for the hint: one line without control and direction
// characters, at most WaitingSubjectRunes code points (an ellipsis says
// that it was cut).
QString waitingSubject(const QString &subject);

} // namespace pendingdraft

// The hint's state: the list asked of the daemon when the accounts are
// known and after every notify.draftsChanged; an answer to an older
// question is dropped. A daemon from before the list refuses the call:
// no hint.
class WaitingDrafts : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString text READ text NOTIFY changed)
    Q_PROPERTY(QString tooltip READ tooltip NOTIFY changed)
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)

public:
    explicit WaitingDrafts(QObject *parent = nullptr);

    // The connection's client, its readiness and its notifications.
    void attach(Connection *connection);
    // Tests: the client alone (notifications go to handleNotification).
    void setClient(RpcClient *client) { m_client = client; }
    void setCatalog(const Catalog *catalog);

    // The accounts the window knows (account.list): the list is asked for
    // when they are first known and whenever the set changes.
    void setAccounts(const QStringList &accountIds);
    // Asks the daemon again.
    void refresh();
    void handleNotification(const QString &method, const QJsonObject &params);

    QString text() const;
    QString tooltip() const;
    bool shown() const { return !m_drafts.isEmpty(); }
    int count() const { return int(m_drafts.size()); }
    const QList<Draft> &drafts() const { return m_drafts; }

    // A click on the hint: composeRequested for one draft, otherwise
    // draftsFolderRequested with the newest one's account.
    Q_INVOKABLE void activate();

signals:
    void changed();
    // Edit of the one draft, read with draft.get by the compose session
    // (a window that edits it already comes forward).
    void composeRequested(const ComposeParams &params);
    // Show Mail with the Drafts folder of this account.
    void draftsFolderRequested(const QString &accountId);

private:
    void answered(const CallResult &result, quint64 generation);
    void show(const QList<Draft> &drafts);

    RpcClient *m_client = nullptr;
    const Catalog *m_catalog = nullptr;
    Catalog m_english;
    bool m_accountsKnown = false;
    QSet<QString> m_accounts;
    quint64 m_generation = 0;
    QList<Draft> m_drafts;
};

} // namespace malachi
