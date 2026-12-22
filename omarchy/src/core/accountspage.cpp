// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/accountspage.h"

#include "core/apiaccounts.h"
#include "core/apimethods.h"
#include "core/endpointerror.h"
#include "core/foldertree.h"
#include "core/integrations.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"
#include "core/signin.h"
#include "core/syncstatus.h"

#include <QJsonObject>

namespace malachi {

namespace accountspage {

QString accountStatusText(const SyncState &s, const Catalog &tr) {
    switch (syncstatus::certificateOf(s)) {
    case syncstatus::Certificate::Changed:
        return tr.t(QStringLiteral("Certificate changed"));
    case syncstatus::Certificate::Problem:
        return tr.t(QStringLiteral("Certificate problem"));
    case syncstatus::Certificate::None:
        break;
    }
    switch (s.status) {
    case SyncStatus::Disabled:
        return tr.t(QStringLiteral("Paused"));
    case SyncStatus::Syncing:
        return tr.t(QStringLiteral("Syncing…"));
    case SyncStatus::Offline:
        if (s.error)
            return tr.t(QStringLiteral("Offline: %s"), {endpointErrorText(s.error, tr)});
        return tr.t(QStringLiteral("Offline"));
    case SyncStatus::AuthRequired:
        return tr.t(QStringLiteral("Sign-in required"));
    case SyncStatus::Error:
        if (s.error)
            return tr.t(QStringLiteral("Error: %s"), {endpointErrorText(s.error, tr)});
        return tr.t(QStringLiteral("Error"));
    case SyncStatus::Idle:
    case SyncStatus::Unknown:
        break;
    }
    return QString();
}

int insertIndex(int from, int target, bool above) {
    int to = target;
    if (!above)
        to++;
    if (from < to)
        to--;
    return to;
}

QList<Account> moveAccount(const QList<Account> &accounts, int from, int to) {
    QList<Account> out = accounts;
    if (from == to || from < 0 || to < 0 || from >= accounts.size() || to >= accounts.size())
        return out;
    out.move(from, to);
    return out;
}

QList<Account> accountsInOrder(const QList<Account> &accounts, const QStringList &ids) {
    QList<Account> out;
    QSet<QString> placed;
    for (const QString &id : ids) {
        if (placed.contains(id))
            continue;
        for (const Account &a : accounts) {
            if (a.id == id) {
                placed.insert(id);
                out.append(a);
                break;
            }
        }
    }
    for (const Account &a : accounts) {
        if (!placed.contains(a.id))
            out.append(a);
    }
    return out;
}

RemoveQuestion removeQuestion(const Account &account, const Catalog &tr) {
    return {tr.t(QStringLiteral("Remove this account?")), integrations::rowFor(account, tr).removeBody,
            tr.t(QStringLiteral("_Remove")), tr.t(QStringLiteral("Also delete _drafts and downloaded data"))};
}

bool statusNeedsUser(const SyncState &s) {
    return syncstatus::certificateOf(s) != syncstatus::Certificate::None || s.status == SyncStatus::AuthRequired
        || s.status == SyncStatus::Error;
}

} // namespace accountspage

using namespace accountspage;

AccountsPage::AccountsPage(RpcClient *client, const Catalog *catalog, QObject *parent)
    : QAbstractListModel(parent), m_client(client), m_catalog(catalog) {
    connect(m_client, &RpcClient::ready, this, &AccountsPage::reload);
    connect(m_client, &RpcClient::notification, this, &AccountsPage::notified);
    if (m_client->isReady())
        reload();
}

int AccountsPage::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant AccountsPage::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const Account &a = m_rows.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case TitleRole:
        return integrations::rowFor(a, *m_catalog).title;
    case AccountIdRole:
        return a.id;
    case SubtitleRole:
        return integrations::rowFor(a, *m_catalog).subtitle;
    case BadgeRole:
        return foldertree::accountHeaderBadge(a);
    case StatusRole:
        return accountStatusText(a.state, *m_catalog);
    case EnabledRole:
        return a.enabled;
    case OffersSwitchRole:
        return integrations::rowFor(a, *m_catalog).offersSwitch;
    case LineRole:
        return integrations::serviceLine(a, *m_catalog);
    case AttentionRole:
        return statusNeedsUser(a.state);
    case SignInRole:
        return signin::needsBrowserSignIn(a);
    case BusyRole:
        return m_busy.contains(a.id);
    case CanMoveUpRole:
        return index.row() > 0;
    case CanMoveDownRole:
        return index.row() + 1 < m_rows.size();
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> AccountsPage::roleNames() const {
    return {
        {AccountIdRole, "accountId"}, {TitleRole, "title"},         {SubtitleRole, "subtitle"},
        {BadgeRole, "badge"},         {StatusRole, "status"},       {EnabledRole, "enabled"},
        {OffersSwitchRole, "offersSwitch"}, {SignInRole, "signIn"},
        {LineRole, "line"},           {AttentionRole, "attention"}, {BusyRole, "busy"},
        {CanMoveUpRole, "canMoveUp"}, {CanMoveDownRole, "canMoveDown"},
    };
}

QString AccountsPage::errorText(const char *what, const CallError &error) const {
    return reading::rpcErrorText(m_catalog->t(QString::fromUtf8(what)), error, *m_catalog);
}

QList<Account> AccountsPage::accounts() const {
    QList<Account> out = m_all;
    for (Account &a : out) {
        if (const Account *s = shown(a.id))
            a = *s;
    }
    return out;
}

Account *AccountsPage::shown(const QString &accountId) {
    for (QList<Account> *list : {&m_rows, &m_others}) {
        for (Account &a : *list) {
            if (a.id == accountId)
                return &a;
        }
    }
    return nullptr;
}

const Account *AccountsPage::shown(const QString &accountId) const {
    return const_cast<AccountsPage *>(this)->shown(accountId);
}

void AccountsPage::shownChanged(const QString &accountId) {
    const int row = indexOf(accountId);
    if (row >= 0)
        rowChanged(row);
    else if (shown(accountId))
        emit changed();
}

// The capsule of an integration's row. accountHeaderBadge knows the mail
// kinds, Jira and eWay-CRM and says IMAP for everything else, so a CalDAV
// account names its own kind and the others (an AI provider's "API key",
// nothing for a web storage) have integrations.Row's Badge.
static QString integrationBadge(const Account &a, const QString &rowBadge) {
    switch (a.config.kind) {
    case AccountKind::Jira:
    case AccountKind::Eway: return foldertree::accountHeaderBadge(a);
    case AccountKind::CalDav: return QStringLiteral("CALDAV");
    default: return rowBadge;
    }
}

QVariantList AccountsPage::integrationRows() const {
    QVariantList out;
    for (const Account &a : m_others) {
        const integrations::Row r = integrations::rowFor(a, *m_catalog);
        out.append(QVariantMap{{QStringLiteral("accountId"), a.id},
                               {QStringLiteral("title"), r.title},
                               {QStringLiteral("subtitle"), r.subtitle},
                               {QStringLiteral("badge"), integrationBadge(a, r.badge)},
                               {QStringLiteral("line"), integrations::serviceLine(a, *m_catalog)},
                               {QStringLiteral("glyph"), integrations::serviceGlyph(a.config.kind)},
                               {QStringLiteral("attention"), statusNeedsUser(a.state)},
                               {QStringLiteral("status"), accountStatusText(a.state, *m_catalog)},
                               {QStringLiteral("enabled"), a.enabled},
                               {QStringLiteral("offersSwitch"), r.offersSwitch},
                               // Edit is Preferences → Calendar (a CalDAV account).
                               {QStringLiteral("calendarPage"), r.editor == integrations::Editor::CalendarPage},
                               {QStringLiteral("signIn"), signin::needsBrowserSignIn(a)},
                               {QStringLiteral("busy"), m_busy.contains(a.id)}});
    }
    return out;
}

int AccountsPage::indexOf(const QString &accountId) const {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).id == accountId)
            return i;
    }
    return -1;
}

void AccountsPage::reload() {
    const quint64 generation = ++m_generation;
    m_client->call(this, QLatin1String(method::AccountList), QJsonObject(),
                   [this, generation](const CallResult &result) { listed(result, generation); });
}

void AccountsPage::listed(const CallResult &result, quint64 generation) {
    if (generation != m_generation)
        return; // a later account.list is on its way
    AccountListResult list;
    if (!result.ok || !AccountListResult::fromJson(result.result, &list)) {
        CallError e = result.error;
        if (result.ok)
            e.kind = CallError::Kind::Protocol;
        m_loadError = errorText("Loading accounts", e);
        emit changed();
        return;
    }
    m_loadError.clear();
    m_loaded = true;
    m_busy.clear();
    setRows(list.accounts);
}

void AccountsPage::setRows(const QList<Account> &all) {
    beginResetModel();
    m_all = all;
    const integrations::Split split = integrations::split(all);
    m_rows = split.mail;
    m_others = split.other;
    endResetModel();
    emit changed();
}

void AccountsPage::rowChanged(int row) {
    if (row >= 0 && row < m_rows.size())
        emit dataChanged(index(row), index(row));
}

void AccountsPage::notified(const QString &method, const QJsonObject &params) {
    if (method == QLatin1String(notify::AccountsChanged)) {
        reload();
        return;
    }
    if (method == QLatin1String(notify::SyncState)) {
        SyncStateNotification n;
        if (!SyncStateNotification::fromJson(params, &n))
            return;
        for (Account &a : m_all) {
            if (a.id == n.state.accountId)
                a.state = n.state;
        }
        if (Account *a = shown(n.state.accountId)) {
            a->state = n.state;
            shownChanged(n.state.accountId);
        }
    }
}

void AccountsPage::setEnabled(const QString &accountId, bool enabled) {
    Account *account = shown(accountId);
    if (!account || m_busy.contains(accountId) || account->enabled == enabled ||
        !integrations::rowFor(*account, *m_catalog).offersSwitch)
        return;
    const bool before = account->enabled;
    m_busy.insert(accountId);
    account->enabled = enabled;
    shownChanged(accountId);
    m_client->call(this, QLatin1String(method::AccountSetEnabled), accountSetEnabledParams(accountId, enabled),
                   [this, accountId, enabled, before](const CallResult &result) {
                       m_busy.remove(accountId);
                       Account *a = shown(accountId);
                       if (!result.ok) {
                           if (a) {
                               a->enabled = before;
                               shownChanged(accountId);
                           }
                           emit failed(errorText(enabled ? "Resuming the account" : "Pausing the account",
                                                 result.error));
                           return;
                       }
                       if (a) {
                           a->enabled = enabled;
                           a->state.status = enabled ? SyncStatus::Idle : SyncStatus::Disabled;
                           a->state.statusName = enabled ? QStringLiteral("idle") : QStringLiteral("disabled");
                           shownChanged(accountId);
                       }
                   });
}

bool AccountsPage::moveUp(const QString &accountId) {
    const int from = indexOf(accountId);
    return from >= 0 && move(from, from - 1);
}

bool AccountsPage::moveDown(const QString &accountId) {
    const int from = indexOf(accountId);
    return from >= 0 && move(from, from + 1);
}

bool AccountsPage::move(int from, int to) {
    if (from == to || from < 0 || to < 0 || from >= m_rows.size() || to >= m_rows.size())
        return false;
    const QList<Account> current = accounts();
    QList<Account> rows = moveAccount(m_rows, from, to);
    QStringList ids;
    for (const Account &a : rows)
        ids.append(a.id);
    const QStringList full = integrations::fullOrder(current, integrations::Page::Accounts, ids);
    beginMoveRows(QModelIndex(), from, from, QModelIndex(), to > from ? to + 1 : to);
    m_rows = rows;
    m_all = accountsInOrder(current, full);
    endMoveRows();
    // The neighbours' Move Up / Move Down change with the order.
    emit dataChanged(index(0), index(int(m_rows.size()) - 1), {CanMoveUpRole, CanMoveDownRole});
    m_client->call(this, QLatin1String(method::AccountReorder), accountReorderParams(full),
                   [this](const CallResult &result) {
                       if (result.ok)
                           return;
                       emit failed(errorText("Saving the account order", result.error));
                       // The daemon's order is the truth.
                       reload();
                   });
    return true;
}

QVariantMap AccountsPage::removeQuestion(const QString &accountId) const {
    const Account *account = shown(accountId);
    if (!account)
        return QVariantMap();
    const RemoveQuestion q = accountspage::removeQuestion(*account, *m_catalog);
    return {{QStringLiteral("heading"), q.heading},
            {QStringLiteral("body"), q.body},
            {QStringLiteral("confirm"), q.confirm},
            {QStringLiteral("check"), q.check}};
}

void AccountsPage::remove(const QString &accountId, bool deleteLocalData) {
    if (!shown(accountId) || m_busy.contains(accountId))
        return;
    m_busy.insert(accountId);
    shownChanged(accountId);
    m_client->call(this, QLatin1String(method::AccountRemove), accountRemoveParams(accountId, deleteLocalData),
                   [this, accountId](const CallResult &result) {
                       m_busy.remove(accountId);
                       if (!result.ok) {
                           shownChanged(accountId);
                           emit failed(errorText("Removing the account", result.error));
                           return;
                       }
                       reload();
                   });
}

void AccountsPage::edit(const QString &accountId) {
    if (shown(accountId))
        emit editRequested(accountId);
}

void AccountsPage::add() {
    emit addRequested();
}

void AccountsPage::addJira() {
    emit addJiraRequested();
}

void AccountsPage::addAi(const QString &provider) {
    emit addAiRequested(provider);
}

void AccountsPage::signIn(const QString &accountId) {
    if (shown(accountId))
        emit signInRequested(accountId);
}

} // namespace malachi
