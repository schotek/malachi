// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/accountbanner.h"

#include "core/accountwizardrules.h"
#include "core/apiaccounts.h"
#include "core/apimethods.h"
#include "core/connection.h"
#include "core/endpointerror.h"
#include "core/gettextformat.h"
#include "core/jiratexts.h"
#include "core/listformat.h"
#include "core/mailbox.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"

#include <QJsonObject>

namespace malachi {
namespace accountbanner {

namespace {

QString f(const QString &pattern, const QVariantList &args) {
    return GettextFormat::format(pattern, args);
}

} // namespace

QList<AccountStatus> accountStatuses(const Catalog &tr, const QLocale &locale, const QHash<QString, SyncState> &states,
                                     const QList<Account> &accounts, const syncstatus::FolderName &folderName,
                                     const QDateTime &now) {
    QList<AccountStatus> out;
    out.reserve(accounts.size());
    for (const Account &a : accounts) {
        AccountStatus st;
        st.account = a.id;
        st.title = syncstatus::accountTitle(a);
        st.signIn = signin::kindOf(a.config);
        const auto it = states.constFind(a.id);
        const bool cached = it != states.constEnd();
        SyncState s = cached ? *it : a.state;
        if (!a.enabled) {
            if (a.config.kind == AccountKind::Ai)
                continue;
            if (!cached || s.status != SyncStatus::Disabled)
                s = a.state;
            st.detail = tr.t(QStringLiteral("Paused"));
            st.failed = s.failedOutbox;
            out.append(st);
            continue;
        }
        if (!syncstatus::inStatusLine(a, s))
            continue;
        st.detail = accountDetail(tr, locale, a.id, s, folderName, now, &st.action);
        if (st.action == StatusAction::SignIn && s.error)
            st.reason = s.error->code;
        st.failed = s.failedOutbox;
        out.append(st);
    }
    return out;
}

QString accountDetail(const Catalog &tr, const QLocale &locale, const QString &account, const SyncState &s,
                      const syncstatus::FolderName &folderName, const QDateTime &now, StatusAction *action) {
    StatusAction dummy;
    StatusAction &act = action ? *action : dummy;
    switch (s.status) {
    case SyncStatus::Syncing: {
        act = StatusAction::Check;
        QString name;
        if (!s.folderId.isEmpty() && folderName)
            name = folderName(account, s.folderId);
        if (name.isEmpty())
            return tr.t(QStringLiteral("Syncing…"));
        if (s.progress >= 0)
            return f(tr.t(QStringLiteral("Syncing %s… %d %%")), {name, s.progress});
        return f(tr.t(QStringLiteral("Syncing %s…")), {name});
    }
    case SyncStatus::AuthRequired:
        act = StatusAction::SignIn;
        return tr.t(QStringLiteral("Sign-in required"));
    default:
        break;
    }
    if (certtrust::fromSyncState(s, nullptr)) {
        act = StatusAction::Edit;
        return endpointErrorText(s.error, tr);
    }
    if (s.pendingOutbox > 0) {
        act = StatusAction::Check;
        return syncstatus::sendingText(tr, s.pendingOutbox);
    }
    switch (s.status) {
    case SyncStatus::Error:
        act = StatusAction::Retry;
        if (s.error)
            return endpointErrorText(s.error, tr);
        return tr.t(QStringLiteral("Sync error"));
    case SyncStatus::Offline:
        act = StatusAction::Retry;
        if (s.error)
            return endpointErrorText(s.error, tr);
        return tr.t(QStringLiteral("Offline, retrying"));
    default:
        break;
    }
    act = StatusAction::Check;
    if (s.lastSync.isValid())
        return f(tr.t(QStringLiteral("Last synced %s")), {listformat::formatDate(tr, locale, s.lastSync, now)});
    return tr.t(QStringLiteral("Up to date"));
}

bool sameAccounts(const QStringList &order, const QList<AccountStatus> &list) {
    if (order.size() != list.size())
        return false;
    for (int i = 0; i < list.size(); i++) {
        if (order.at(i) != list.at(i).account)
            return false;
    }
    return true;
}

QString statusButtonLabel(const Catalog &tr, const AccountStatus &st) {
    switch (st.action) {
    case StatusAction::Retry:
        return tr.t(QStringLiteral("Try Again"));
    case StatusAction::SignIn:
        return authBannerButton(tr, st.signIn, st.reason);
    case StatusAction::Edit:
        return tr.t(QStringLiteral("_Edit Account…"));
    default:
        return QString();
    }
}

bool statusButtonMnemonic(const AccountStatus &st) {
    return st.action == StatusAction::Edit || (st.action == StatusAction::SignIn && editsPassword(st.signIn, st.reason));
}

QString accountAuthBannerTitle(const Catalog &tr, AccountKind accountKind, signin::Kind kind, ErrorCode reason,
                               const QString &account) {
    const QString text = jira::authBannerText(accountKind, reason, account, tr);
    if (!text.isEmpty())
        return text;
    return authBannerTitle(tr, kind, reason, account);
}

QString authBannerTitle(const Catalog &tr, signin::Kind kind, ErrorCode reason, const QString &account) {
    switch (kind) {
    case signin::Kind::Goa:
        return goaAuthBannerText(tr, reason, account);
    case signin::Kind::OAuth:
        return oauthAuthBannerText(tr, reason, account);
    case signin::Kind::Password:
        break;
    }
    return authBannerText(tr, reason, account);
}

QString authBannerButton(const Catalog &tr, signin::Kind kind, ErrorCode reason) {
    if (kind == signin::Kind::Goa)
        return tr.t(QStringLiteral("Open Online Accounts"));
    if (kind == signin::Kind::OAuth)
        return tr.c(QStringLiteral("button"), QStringLiteral("Sign In"));
    if (editsPassword(kind, reason))
        return tr.t(QStringLiteral("_Edit Account…"));
    return tr.t(QStringLiteral("Open Preferences"));
}

bool editsPassword(signin::Kind kind, ErrorCode reason) {
    return kind == signin::Kind::Password && (reason == ErrorCode::AuthRequired || reason == ErrorCode::AuthFailed);
}

QString oauthAuthBannerText(const Catalog &tr, ErrorCode reason, const QString &account) {
    if (reason == ErrorCode::KeyringError)
        return authBannerText(tr, reason, account);
    return f(tr.t(QStringLiteral("Sign in to %s again in your browser")), {account});
}

QString goaAuthBannerText(const Catalog &tr, ErrorCode reason, const QString &account) {
    if (reason == ErrorCode::Unavailable)
        return f(tr.t(QStringLiteral("GNOME Online Accounts is not available; %s cannot sign in")), {account});
    return f(tr.t(QStringLiteral("Sign in to %s again in Settings → Online Accounts")), {account});
}

QString authBannerText(const Catalog &tr, ErrorCode reason, const QString &account) {
    switch (reason) {
    case ErrorCode::AuthRequired:
        return f(tr.t(QStringLiteral("No password is stored for %s")), {account});
    case ErrorCode::AuthFailed:
        return f(tr.t(QStringLiteral("The server rejected the password of %s")), {account});
    case ErrorCode::KeyringError:
        return f(tr.t(QStringLiteral("The system keyring is unavailable; %s cannot sign in")), {account});
    default:
        return f(tr.t(QStringLiteral("%s needs attention")), {account});
    }
}

bool certProblemAccount(const QHash<QString, SyncState> &states, const QList<Account> &accounts, Account *account,
                        certtrust::Problem *problem) {
    for (const Account &a : accounts) {
        if (!a.enabled)
            continue;
        const auto it = states.constFind(a.id);
        const SyncState s = it != states.constEnd() ? *it : a.state;
        certtrust::Problem p;
        if (certtrust::fromSyncState(s, &p)) {
            if (account)
                *account = a;
            if (problem)
                *problem = p;
            return true;
        }
    }
    return false;
}

QString certBannerText(const Catalog &tr, certtrust::Category category, const QString &account) {
    if (category == certtrust::Category::Changed)
        return f(tr.t(QStringLiteral("The certificate of %s has changed")), {account});
    return f(tr.t(QStringLiteral("The certificate of %s is not trusted")), {account});
}

SignInRoute signInRoute(const Account *account, signin::Kind kind, ErrorCode reason) {
    if (account) {
        // A Jira account's token is entered again in its own assistant; a
        // keyring failure is not the token's fault and opens the
        // preferences like a mail account's.
        if (account->config.kind == AccountKind::Jira && editsPassword(kind, reason))
            return SignInRoute::JiraToken;
        // eWay-CRM's and a web storage's sign-in is their assistant's.
        if (account->config.kind == AccountKind::Eway || account->config.kind == AccountKind::Storage)
            return SignInRoute::EwayEditor;
        if (account->config.kind == AccountKind::Ai)
            return SignInRoute::AIKey;
        if (editsPassword(kind, reason))
            return SignInRoute::Password;
    }
    switch (kind) {
    case signin::Kind::OAuth:
        return SignInRoute::Browser;
    case signin::Kind::Goa:
        return SignInRoute::OnlineAccounts;
    case signin::Kind::Password:
        break;
    }
    return SignInRoute::Preferences;
}

QString withoutMnemonic(const QString &label) {
    QString out;
    out.reserve(label.size());
    for (int i = 0; i < label.size(); i++) {
        if (label.at(i) == QLatin1Char('_')) {
            if (i + 1 < label.size() && label.at(i + 1) == QLatin1Char('_')) {
                out.append(QLatin1Char('_'));
                i++;
            }
            continue;
        }
        out.append(label.at(i));
    }
    return out;
}

} // namespace accountbanner

using namespace accountbanner;

namespace {

QString actionName(StatusAction a) {
    switch (a) {
    case StatusAction::Check:
        return QStringLiteral("check");
    case StatusAction::Retry:
        return QStringLiteral("retry");
    case StatusAction::SignIn:
        return QStringLiteral("signIn");
    case StatusAction::Edit:
        return QStringLiteral("edit");
    case StatusAction::None:
        break;
    }
    return QStringLiteral("none");
}

} // namespace

AccountBanners::AccountBanners(QObject *parent) : QObject(parent) {}

void AccountBanners::attach(Connection *connection) {
    if (!m_client)
        m_client = connection->client();
    connect(connection, &Connection::notification, this, &AccountBanners::handleNotification);
}

void AccountBanners::setMailbox(Mailbox *mailbox) {
    if (m_mailbox)
        disconnect(m_mailbox, nullptr, this, nullptr);
    m_mailbox = mailbox;
    if (mailbox) {
        connect(mailbox, &Mailbox::syncStatesChanged, this, &AccountBanners::refresh);
        connect(mailbox, &Mailbox::rebuilt, this, &AccountBanners::refresh);
        connect(mailbox, &Mailbox::changed, this, &AccountBanners::refresh);
    }
    refresh();
}

void AccountBanners::setCatalog(const Catalog *catalog) {
    m_catalog = catalog;
    // The banner's sentence is the catalog's; the account and the reason
    // stay.
    if (!m_auth.account.isEmpty()) {
        AuthRequiredNotification n;
        n.accountId = m_auth.account;
        n.reason = m_auth.reason;
        n.authUrl = m_auth.url;
        showAuthRequired(n);
    }
    refresh();
}

void AccountBanners::setLocale(const QLocale &locale) {
    m_locale = locale;
    refreshRows();
}

void AccountBanners::setFolderName(syncstatus::FolderName folderName) {
    m_folderName = std::move(folderName);
    refreshRows();
}

void AccountBanners::setSelectedAccount(const QString &accountId) {
    if (m_selected == accountId)
        return;
    const QVariantMap before = banner();
    m_selected = accountId;
    if (banner() != before)
        emit bannersChanged();
}

const Catalog &AccountBanners::tr() const {
    return m_catalog ? *m_catalog : m_english;
}

QList<Account> AccountBanners::accounts() const {
    return m_mailbox ? m_mailbox->accounts() : QList<Account>();
}

QHash<QString, SyncState> AccountBanners::states() const {
    return m_mailbox ? m_mailbox->syncStates() : QHash<QString, SyncState>();
}

const Account *AccountBanners::findAccount(const QString &id) const {
    if (!m_mailbox || id.isEmpty())
        return nullptr;
    for (const Account &a : m_mailbox->accounts()) {
        if (a.id == id)
            return &a;
    }
    return nullptr;
}

QVariantMap AccountBanners::bannerMap(const QString &kind, const QString &account, const QString &title,
                                      const QString &label, const QString &actionId) const {
    return QVariantMap{
        {QStringLiteral("kind"), kind},
        {QStringLiteral("accountId"), account},
        {QStringLiteral("title"), title},
        {QStringLiteral("body"), QString()},
        {QStringLiteral("actionLabel"), withoutMnemonic(label)},
        {QStringLiteral("mnemonic"), label.contains(QLatin1Char('_'))},
        {QStringLiteral("actionId"), actionId},
    };
}

QVariantList AccountBanners::banners() const {
    QVariantList out;
    if (!m_auth.account.isEmpty())
        out.append(bannerMap(QStringLiteral("auth"), m_auth.account, m_auth.title, m_auth.button,
                             QStringLiteral("signIn")));
    if (!m_certAccount.isEmpty())
        out.append(bannerMap(QStringLiteral("cert"), m_certAccount, m_certTitle, tr().t(QStringLiteral("_Edit Account…")),
                             QStringLiteral("editAccount")));
    return out;
}

QVariantMap AccountBanners::banner() const {
    const QVariantList all = banners();
    for (const QVariant &b : all) {
        if (!m_selected.isEmpty() && b.toMap().value(QStringLiteral("accountId")).toString() == m_selected)
            return b.toMap();
    }
    return all.isEmpty() ? QVariantMap() : all.first().toMap();
}

QVariantList AccountBanners::statusRows() const {
    QVariantList out;
    for (const AccountStatus &st : m_rows) {
        const QString label = statusButtonLabel(tr(), st);
        out.append(QVariantMap{
            {QStringLiteral("accountId"), st.account},
            {QStringLiteral("title"), st.title},
            {QStringLiteral("detail"), st.detail},
            {QStringLiteral("action"), actionName(st.action)},
            {QStringLiteral("actionLabel"), withoutMnemonic(label)},
            {QStringLiteral("mnemonic"), statusButtonMnemonic(st)},
            {QStringLiteral("failed"), st.failed},
            {QStringLiteral("failedText"), st.failed > 0 ? syncstatus::notSentText(tr(), st.failed) : QString()},
        });
    }
    return out;
}

void AccountBanners::refresh() {
    refreshCert();
    refreshRows();
}

void AccountBanners::refreshCert() {
    Account a;
    certtrust::Problem p;
    QString account, title;
    if (certProblemAccount(states(), accounts(), &a, &p)) {
        account = a.id;
        title = certBannerText(tr(), certtrust::categoryOf(p), syncstatus::accountTitle(a));
    }
    if (account == m_certAccount && title == m_certTitle)
        return;
    m_certAccount = account;
    m_certTitle = title;
    emit bannersChanged();
}

void AccountBanners::refreshRows() {
    const QDateTime now = m_clock ? m_clock() : QDateTime::currentDateTime();
    const QList<AccountStatus> rows = accountStatuses(tr(), m_locale, states(), accounts(), m_folderName, now);
    if (rows == m_rows)
        return;
    m_rows = rows;
    emit statusRowsChanged();
}

void AccountBanners::handleNotification(const QString &method, const QJsonObject &params) {
    if (method == QLatin1String(notify::AuthRequired)) {
        AuthRequiredNotification n;
        if (AuthRequiredNotification::fromJson(params, &n))
            showAuthRequired(n);
        return;
    }
    if (method == QLatin1String(notify::AccountsChanged)) {
        hideAuthBanner();
        return;
    }
    if (method == QLatin1String(notify::SyncState)) {
        SyncStateNotification n;
        if (SyncStateNotification::fromJson(params, &n) && !m_auth.account.isEmpty() &&
            n.state.accountId == m_auth.account && n.state.status != SyncStatus::AuthRequired)
            hideAuthBanner();
    }
}

void AccountBanners::showAuthRequired(const AuthRequiredNotification &n) {
    if (n.accountId.isEmpty())
        return;
    QString name = n.accountId;
    signin::Kind kind = signin::Kind::Password;
    AccountKind accountKind = AccountKind::Unknown;
    if (const Account *a = findAccount(n.accountId)) {
        name = syncstatus::accountTitle(*a);
        kind = signin::kindOf(a->config);
        accountKind = a->config.kind;
    } else if (!n.authUrl.isEmpty()) {
        // Not listed yet, but only the daemon's own sign-in has a URL.
        kind = signin::Kind::OAuth;
    }
    Auth auth;
    auth.account = n.accountId;
    auth.kind = kind;
    auth.url = n.authUrl;
    auth.reason = n.reason;
    auth.title = accountAuthBannerTitle(tr(), accountKind, kind, n.reason, name);
    auth.button = authBannerButton(tr(), kind, n.reason);
    const bool same = auth.account == m_auth.account && auth.kind == m_auth.kind && auth.url == m_auth.url &&
                      auth.reason == m_auth.reason && auth.title == m_auth.title && auth.button == m_auth.button;
    m_auth = auth;
    if (!same)
        emit bannersChanged();
}

void AccountBanners::hideAuthBanner() {
    if (m_auth.account.isEmpty())
        return;
    m_auth = Auth();
    emit bannersChanged();
}

void AccountBanners::activate(const QString &kind) {
    if (kind == QLatin1String("auth")) {
        if (!m_auth.account.isEmpty())
            signInAgain(m_auth.kind, m_auth.reason, m_auth.account, m_auth.url);
    } else if (kind == QLatin1String("cert")) {
        if (!m_certAccount.isEmpty() && findAccount(m_certAccount))
            emit editAccountRequested(m_certAccount);
    }
}

void AccountBanners::runStatusAction(const QString &accountId) {
    for (const AccountStatus &st : m_rows) {
        if (st.account != accountId)
            continue;
        switch (st.action) {
        case StatusAction::Check:
        case StatusAction::Retry:
            emit checkRequested(accountId);
            break;
        case StatusAction::SignIn:
            // Only the banner's account has the notification's sign-in page.
            signInAgain(st.signIn, st.reason, accountId, accountId == m_auth.account ? m_auth.url : QString());
            break;
        case StatusAction::Edit:
            if (findAccount(accountId))
                emit editAccountRequested(accountId);
            break;
        case StatusAction::None:
            break;
        }
        return;
    }
}

void AccountBanners::signInAgain(signin::Kind kind, ErrorCode reason, const QString &id, const QString &fallback) {
    switch (signInRoute(findAccount(id), kind, reason)) {
    case SignInRoute::JiraToken:
    case SignInRoute::AIKey:
    case SignInRoute::Password:
        emit passwordRequested(id, int(reason));
        return;
    case SignInRoute::EwayEditor:
        emit editAccountRequested(id);
        return;
    case SignInRoute::Browser:
        startBrowserSignIn(id, fallback);
        return;
    case SignInRoute::OnlineAccounts:
        emit onlineAccountsRequested();
        return;
    case SignInRoute::Preferences:
        emit preferencesRequested();
        return;
    }
}

void AccountBanners::startBrowserSignIn(const QString &id, const QString &fallback, bool calendar, bool contacts) {
    const auto open = [this](const QString &uri, const CallError &error) {
        if (uri.isEmpty()) {
            emit toast(reading::rpcErrorText(tr().t(QStringLiteral("Starting the sign-in")), error, tr()));
            return;
        }
        if (!signin::browserUrl(uri)) {
            emit toast(f(tr().t(QStringLiteral("The link could not be opened: %s")),
                         {QStringLiteral("not an https address")}));
            return;
        }
        emit openUrlRequested(uri);
    };
    if (!m_client) {
        CallError e;
        e.kind = CallError::Kind::NotConnected;
        open(fallback, e);
        return;
    }
    m_client->call(
        this, QLatin1String(method::AccountOAuthStart),
        accountOAuthStartParams(id, accountwizard::browserPage(tr()), calendar, contacts),
        [open, fallback](const CallResult &r) {
            AccountOAuthStartResult res;
            if (r.ok && AccountOAuthStartResult::fromJson(r.result, &res)) {
                open(res.authUrl, r.error);
                return;
            }
            // The authUrl carries the session's state: never logged.
            open(fallback, r.error);
        },
        SignInStartTimeoutMs);
}

} // namespace malachi
