// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/accounts_page.go and accounts_reorder.go
// (accountStatusText, accountRowTitle/Subtitle, insertIndex, moveAccount,
// accountsInOrder, the rows' switch, reorder and remove) with
// accounts_page_test.go; the endpoint sentences are endpointerror.h's.
//
// Preferences → Accounts: the mail accounts (integrations::showsInAccounts)
// in the daemon's order. A row says the account's name, address, kind
// (the sidebar's capsule), status and whether it is enabled; it can be
// paused or resumed, moved up or down (account.reorder with the whole
// order: the mail accounts, then the integrations in their order), edited,
// signed in again and removed. Editing, adding and signing in are the
// account assistant's: the page only asks for them by its signals.
//
// The other accounts (Jira, CalDAV, eWay-CRM, AI: integrations::
// showsInIntegrations) are Preferences → Integrations → Connected
// Services (integrationRows), where they can be paused, edited and
// removed like a mail account but not moved (integrations.go's own order
// of that page is not ported).
//
// Not ported: the drag and drop of the rows (moveUp and moveDown are its
// keyboard path, Ctrl+Up and Ctrl+Down there), the provider icons of
// GNOME Online Accounts (the capsule names the kind instead), the rest of
// the Integrations page (its catalogue and local integrations) and the
// editors of other kinds than mail and Jira.
#pragma once

#include "core/apitypes.h"
#include "core/catalog.h"

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace malachi {

class RpcClient;
struct CallError;
struct CallResult;

namespace accountspage {

// The status beside an account; empty for the unremarkable idle state. A
// refused or changed server certificate is named instead of "Offline";
// an offline or failed account says why when its state carries an error.
QString accountStatusText(const SyncState &state, const Catalog &tr);

// A state only the user can end: a sign-in, a certificate, an error.
bool statusNeedsUser(const SyncState &state);

// The slot a row dragged from `from` takes when dropped on the row at
// `target` (above: in its upper half), counted with the dragged row taken
// out: `from` means no change.
int insertIndex(int from, int target, bool above);

// accounts with the entry at `from` moved to `to`; out of range or equal:
// unchanged.
QList<Account> moveAccount(const QList<Account> &accounts, int from, int to);

// accounts in the order of ids: unknown and repeated ids skipped, accounts
// ids omits last in their order.
QList<Account> accountsInOrder(const QList<Account> &accounts, const QStringList &ids);

// What account.remove asks first. `body` is integrations::Row::removeBody;
// `check` is the check box that decides deleteLocalData (on by default).
struct RemoveQuestion {
    QString heading;
    QString body;
    QString confirm;
    QString check;
};
RemoveQuestion removeQuestion(const Account &account, const Catalog &tr);

} // namespace accountspage

class AccountsPage : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString loadError READ loadError NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)

public:
    enum Role {
        AccountIdRole = Qt::UserRole + 1,
        TitleRole,        // the name as typed, else the address
        SubtitleRole,     // the address
        BadgeRole,        // the sidebar's capsule: GOOGLE, M365, IMAP
        StatusRole,       // accountStatusText; empty when idle
        EnabledRole,      // the switch
        OffersSwitchRole, // the row has the switch
        LineRole,         // the service in words and its address (integrations::serviceLine)
        AttentionRole,    // the status waits for the user
        SignInRole,       // waits for the browser sign-in: offer Sign In…
        BusyRole,         // a change of this row is under way
        CanMoveUpRole,
        CanMoveDownRole,
    };
    Q_ENUM(Role)

    // `client` and `catalog` outlive this. The page loads when the
    // connection is ready and again on notify.accountsChanged; a
    // notify.syncState updates its row's status.
    AccountsPage(RpcClient *client, const Catalog *catalog, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool loaded() const { return m_loaded; }
    // Why account.list failed ("Loading accounts"); empty otherwise.
    QString loadError() const { return m_loadError; }
    int count() const { return int(m_rows.size()); }
    // Every account of the last account.list as the rows show them, in
    // the daemon's order (integrations included).
    QList<Account> accounts() const;
    // The row of an account; -1 when it is not listed.
    Q_INVOKABLE int indexOf(const QString &accountId) const;
    // The integrations (every account that is not a mail account) in the
    // daemon's order, as maps by the names of roleNames() without
    // canMoveUp and canMoveDown (an integration is not moved here), and
    // calendarPage: its Edit is Preferences → Calendar (CalDAV).
    Q_INVOKABLE QVariantList integrationRows() const;

    Q_INVOKABLE void reload();
    // account.setEnabled: the switch shows the change at once and flips
    // back, with failed(), when the daemon refuses.
    Q_INVOKABLE void setEnabled(const QString &accountId, bool enabled);
    // Moves the account one row; false at the ends (the key then belongs
    // to someone else). The rows move at once; a refused account.reorder
    // says why and loads the daemon's order again.
    Q_INVOKABLE bool moveUp(const QString &accountId);
    Q_INVOKABLE bool moveDown(const QString &accountId);
    Q_INVOKABLE bool move(int from, int to);
    // The question before remove(): heading, body, confirm, check.
    Q_INVOKABLE QVariantMap removeQuestion(const QString &accountId) const;
    // account.remove; the page loads again after it, a refusal says why.
    Q_INVOKABLE void remove(const QString &accountId, bool deleteLocalData);
    // Ask the window for the account assistant (edit and signIn: of a
    // mail account or an integration).
    Q_INVOKABLE void edit(const QString &accountId);
    Q_INVOKABLE void add();
    // "Add Jira Account…" (the Jira assistant).
    Q_INVOKABLE void addJira();
    // Add… of an AI provider in Preferences → Integrations: its dialog
    // (provider: "anthropic", "openai", "openaiCompatible").
    Q_INVOKABLE void addAi(const QString &provider);
    Q_INVOKABLE void signIn(const QString &accountId);

signals:
    void changed();
    void editRequested(const QString &accountId);
    void addRequested();
    void addJiraRequested();
    void addAiRequested(const QString &provider);
    void signInRequested(const QString &accountId);
    // A change the daemon refused: a sentence for a toast.
    void failed(const QString &text);

private:
    void listed(const CallResult &result, quint64 generation);
    void setRows(const QList<Account> &all);
    void notified(const QString &method, const QJsonObject &params);
    void rowChanged(int row);
    // A shown account (a row or an integration); null for another id.
    Account *shown(const QString &accountId);
    const Account *shown(const QString &accountId) const;
    // What changed of the account: its row's data, or for an integration
    // changed().
    void shownChanged(const QString &accountId);
    QString errorText(const char *what, const CallError &error) const;

    RpcClient *m_client;
    const Catalog *m_catalog;
    QList<Account> m_all;  // the daemon's order
    QList<Account> m_rows; // the mail accounts, as shown
    QList<Account> m_others; // the integrations, as shown
    QSet<QString> m_busy;
    bool m_loaded = false;
    QString m_loadError;
    quint64 m_generation = 0;
};

} // namespace malachi
