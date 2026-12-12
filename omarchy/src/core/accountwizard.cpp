// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/accountwizard.h"

#include "core/apimethods.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"

#include <QProcess>

namespace malachi {

using namespace accountwizard;

namespace {

// The result of a call read into T; a result that does not read is the
// daemon's fault, like an answer that is not one of the protocol.
template <typename T>
bool readResult(const CallResult &r, T *out, CallError *error) {
    if (!r.ok) {
        *error = r.error;
        return false;
    }
    QString problem;
    if (!T::fromJson(r.result, out, &problem)) {
        error->kind = CallError::Kind::Protocol;
        error->error.message = problem;
        return false;
    }
    return true;
}

CallError protocolError(const QString &message) {
    CallError e;
    e.kind = CallError::Kind::Protocol;
    e.error.message = message;
    return e;
}

} // namespace

// --- WizardEndpoint ----------------------------------------------------------

WizardEndpoint::WizardEndpoint(AccountWizard *wizard, Endpoint kind)
    : QObject(wizard), m_wizard(wizard), m_kind(kind), m_security(QString::fromLatin1(security::Tls)) {
    m_port = defaultPort(kind, m_security);
}

QString WizardEndpoint::pinFingerprint() const {
    return certtrust::formatFingerprint(read().certificateSha256);
}

ServerFields WizardEndpoint::read() const {
    ServerFields f;
    f.host = m_host;
    f.port = m_port;
    f.security = m_security;
    f.username = m_username;
    if (m_pinned)
        f.certificateSha256 = certtrust::keepPin(*m_pinned, serverConfig(f));
    return f;
}

void WizardEndpoint::setHost(const QString &host) {
    if (host == m_host && !m_hostError)
        return;
    m_host = host;
    m_hostError = false;
    emit changed();
}

void WizardEndpoint::setPort(int port) {
    if (port == m_port)
        return;
    m_port = port;
    emit changed();
}

void WizardEndpoint::setSecurityIndex(int index) {
    const QString to = securityAt(index);
    if (to == m_security)
        return;
    m_port = portForSecurityChange(m_kind, m_port, m_security, to);
    m_security = to;
    emit changed();
}

void WizardEndpoint::setUsername(const QString &username) {
    if (username == m_username && !m_usernameError)
        return;
    m_username = username;
    m_usernameError = false;
    emit changed();
}

void WizardEndpoint::trust() {
    m_wizard->askTrust(m_kind == Endpoint::Imap ? 0 : 1);
}

void WizardEndpoint::forget() {
    if (!m_pinned)
        return;
    m_pinned.reset();
    emit changed();
}

void WizardEndpoint::apply(const std::optional<ServerConfig> &sc) {
    if (!sc)
        return;
    m_host = sc->host;
    m_port = sc->port;
    m_security = securityAt(indexOfSecurity(sc->security));
    m_username = sc->username;
    m_hostError = m_usernameError = false;
    m_pinned.reset();
    if (!sc->certificateSha256.isEmpty())
        m_pinned = *sc;
    emit changed();
}

// --- AccountWizard -----------------------------------------------------------

AccountWizard::AccountWizard(RpcClient *client, const Catalog *catalog, QObject *parent)
    : QObject(parent), m_client(client), m_tr(catalog), m_imap(this, Endpoint::Imap), m_smtp(this, Endpoint::Smtp) {
    m_launcher = [] {
        return QProcess::startDetached(QStringLiteral("gnome-control-center"), {QStringLiteral("online-accounts")});
    };
    connect(&m_imap, &WizardEndpoint::changed, this, &AccountWizard::changed);
    connect(&m_smtp, &WizardEndpoint::changed, this, &AccountWizard::changed);
}

AccountWizard::~AccountWizard() {
    // A sign-in still waiting in the daemon is no longer anyone's.
    if (!m_closed)
        cancelSession();
    m_password.clear();
}

QDateTime AccountWizard::now() const {
    return m_clock ? m_clock() : QDateTime::currentDateTime();
}

Identity AccountWizard::identity() const {
    return Identity{m_displayName, m_email, m_password};
}

// --- navigation ----------------------------------------------------------------

void AccountWizard::setStack(const QList<Tag> &tags) {
    m_stack = tags;
    emit changed();
}

void AccountWizard::push(Tag tag) {
    m_stack.append(tag);
    emit changed();
}

void AccountWizard::popTo(Tag tag) {
    const qsizetype i = m_stack.indexOf(tag);
    if (i < 0)
        return;
    m_stack.resize(i + 1);
    emit changed();
}

AccountWizard::Page AccountWizard::page() const {
    if (m_done)
        return Page::Done;
    switch (top()) {
    case Tag::Identity:
        return m_discovering ? Page::Discovering : Page::Identity;
    case Tag::Servers:
        return Page::Servers;
    case Tag::Goa:
        return Page::OnlineAccounts;
    case Tag::OAuth:
        switch (m_oauthStack) {
        case OAuthStack::Waiting:
            return Page::SignInWaiting;
        case OAuthStack::Unavailable:
            return Page::SignInUnavailable;
        case OAuthStack::Prompt:
            break;
        }
        return Page::SignIn;
    case Tag::Testing:
        return m_testing ? Page::Testing : Page::Results;
    }
    return Page::Identity;
}

bool AccountWizard::canGoBack() const {
    if (m_closed || m_done)
        return false;
    if (m_discovering)
        return true;
    if (m_stack.size() < 2 || m_saving)
        return false;
    // Back would leave the sign-in running behind the wizard.
    return !(top() == Tag::OAuth && m_oauthStack == OAuthStack::Waiting);
}

void AccountWizard::back() {
    if (!canGoBack())
        return;
    if (m_discovering) {
        // The navigation stays where it is; the discovery is dropped.
        ++m_op;
        m_discovering = false;
        emit changed();
        return;
    }
    if (top() == Tag::Testing && m_testing)
        ++m_op; // the test's answer is for a page that is gone
    m_trust.reset();
    m_stack.removeLast();
    emit changed();
}

void AccountWizard::cancel() {
    if (m_closed)
        return;
    m_closed = true;
    ++m_op;
    cancelSession();
    // The typed password goes with the assistant (and with its property).
    m_password.clear();
    m_trust.reset();
    emit changed();
    emit closed();
}

QString AccountWizard::title() const {
    if (!m_editing)
        return m_tr->t(QStringLiteral("Add Account"));
    if (m_signInOnly)
        return m_tr->t(QStringLiteral("Sign In"));
    return m_tr->t(QStringLiteral("Edit Account"));
}

// --- starting ------------------------------------------------------------------

void AccountWizard::startNew() {
    setStack({Tag::Identity});
    loadLinked(nullptr);
}

void AccountWizard::startEdit(const Account &account) {
    m_editing = account;
    m_displayName = account.config.displayName;
    m_email = account.config.email;
    const AccountInput config = AccountInput::fromConfig(account.config);
    if (signin::kindOf(account.config) != signin::Kind::Password) {
        // The address and the sign-in belong to GNOME Online Accounts or
        // to the daemon's own browser sign-in: only the name can change
        // here, and the test re-checks the stored sign-in.
        m_linkedCfg = config;
        setStack({Tag::Identity});
        return;
    }
    applyConfig(config);
    setStack({Tag::Identity, Tag::Servers});
}

void AccountWizard::startSignIn(const Account &account) {
    startEdit(account);
    if (signin::kindOf(account.config) != signin::Kind::OAuth)
        return;
    m_signInOnly = true;
    showOAuthPrompt(signin::provider(account.config), std::nullopt, std::nullopt);
}

void AccountWizard::requestPassword(ErrorCode reason) {
    if (!m_editing || m_linkedCfg)
        return;
    setStack({Tag::Identity});
    askPassword(reason);
}

// --- the identity page -----------------------------------------------------------

void AccountWizard::clearIdentityMarks() {
    m_emailError = false;
    m_passwordError = false;
    m_banner.clear();
}

void AccountWizard::setDisplayName(const QString &v) {
    if (v == m_displayName)
        return;
    m_displayName = v;
    emit changed();
}

void AccountWizard::setEmail(const QString &v) {
    if (v == m_email && !m_emailError && m_banner.isEmpty())
        return;
    m_email = v;
    clearIdentityMarks();
    emit changed();
}

void AccountWizard::setPassword(const QString &v) {
    if (v == m_password && !m_passwordError && m_banner.isEmpty())
        return;
    m_password = v;
    clearIdentityMarks();
    emit changed();
}

void AccountWizard::setAccountName(const QString &v) {
    if (v == m_accountName)
        return;
    m_accountName = v;
    emit changed();
}

QString AccountWizard::passwordLabel() const {
    if (m_editing)
        return m_tr->t(QStringLiteral("New Password (leave empty to keep)"));
    return m_tr->t(QStringLiteral("Password"));
}

QString AccountWizard::nextLabel() const {
    if (m_editing && m_linkedCfg)
        return m_tr->t(QStringLiteral("_Test Connection"));
    return m_tr->t(QStringLiteral("_Next"));
}

void AccountWizard::askPassword(ErrorCode reason) {
    m_passwordError = true;
    m_banner = passwordBannerText(reason, m_imap.read().host, *m_tr);
    emit changed();
    emit passwordWanted();
}

bool AccountWizard::requirePassword(const QString &banner) {
    if (m_editing || !m_password.isEmpty())
        return true;
    m_passwordError = true;
    m_banner = banner;
    emit changed();
    emit passwordWanted();
    return false;
}

void AccountWizard::next() {
    if (m_closed || m_done)
        return;
    switch (page()) {
    case Page::Identity:
        break;
    case Page::Servers:
        test();
        return;
    case Page::SignIn:
        signIn();
        return;
    case Page::Results:
        if (addShown())
            add();
        else if (retryShown())
            retry();
        else if (changePasswordShown())
            changePassword();
        return;
    default:
        return;
    }

    Identity id = identity();
    if (validateIdentity(id, false).any()) {
        m_emailError = true;
        emit changed();
        emit emailWanted();
        return;
    }
    validateEmail(id.email, &id.email);
    if (m_editing) {
        if (m_linkedCfg) {
            setStack({Tag::Identity, Tag::Testing});
            runTest();
            return;
        }
        // The servers are known; only the identity may have changed.
        push(Tag::Servers);
        return;
    }
    // Omarchy's own: back from a refused sign-in (changePassword) with the
    // same address, the servers typed and the certificate trusted stay;
    // Next goes to them instead of discovering again.
    if (!m_linkedCfg && !m_serversEmail.isEmpty() && m_serversEmail.compare(id.email, Qt::CaseInsensitive) == 0) {
        if (!requirePassword(m_tr->t(QStringLiteral("Enter the password for this account"))))
            return;
        push(Tag::Servers);
        return;
    }
    m_serversEmail.clear();
    // A new account's way is decided afresh: a sign-in of an earlier
    // attempt is dropped.
    m_linkedCfg.reset();
    cancelSession();
    clearServices();
    if (m_appPassword) {
        if (m_appPassword->email.compare(id.email, Qt::CaseInsensitive) == 0) {
            if (requirePassword(m_tr->t(QStringLiteral("Enter the app password for this account"))))
                continueWithAppPassword();
            return;
        }
        m_appPassword.reset();
    }
    LinkedAccount linked;
    if (linkedMatch(m_linked, id.email, &linked) && !linked.configured) {
        useLinkedAccount(linked);
        return;
    }
    if (!m_client)
        return;
    m_discovering = true;
    emit changed();
    const int op = ++m_op;
    // The answer needs the name and the address, never the password.
    const Identity named{id.displayName, id.email, QString()};
    m_client->call(
        this, QLatin1String(method::AccountDiscover), accountDiscoverParams(id.email),
        [this, op, id = named](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            m_discovering = false;
            AccountDiscoverResult res;
            CallError error;
            readResult(r, &res, &error);
            const signin::Discovery d = signin::classifyDiscovery(res, error);
            switch (d.path) {
            case signin::Path::Goa:
                // Signed in through GNOME Online Accounts: the daemon's
                // account is complete.
                startLinked(*d.config);
                return;
            case signin::Path::GoaHint:
                showGoaHint(d, res.providerName);
                return;
            case signin::Path::OAuth:
                showOAuthPrompt(d.provider, d.config, d.passwordAlt);
                return;
            case signin::Path::Password:
                break;
            }
            emit changed();
            if (!requirePassword(m_tr->t(QStringLiteral("Enter the password for this account"))))
                return;
            m_serversEmail = id.email;
            if (!d.config) {
                applyConfig(mergeIdentity(guessConfig(id.email), id));
                push(Tag::Servers);
                return;
            }
            applyConfig(mergeIdentity(*d.config, id));
            setStack({Tag::Identity, Tag::Servers, Tag::Testing});
            runTest();
        },
        m_timeouts.discover);
}

// --- linked accounts ---------------------------------------------------------------

QVariantList AccountWizard::linkedAccounts() const {
    QVariantList out;
    if (m_editing)
        return out;
    for (const LinkedAccount &l : m_linked) {
        out.append(QVariantMap{
            {QStringLiteral("title"), l.name.isEmpty() ? l.email : l.name},
            {QStringLiteral("email"), l.email},
            {QStringLiteral("provider"), l.provider},
            {QStringLiteral("configured"), l.configured},
            {QStringLiteral("label"), l.configured ? m_tr->t(QStringLiteral("Added")) : m_tr->t(QStringLiteral("Use"))},
        });
    }
    return out;
}

void AccountWizard::loadLinked(std::function<void(const QList<LinkedAccount> &)> then) {
    if (!m_client)
        return;
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountLinked), QJsonObject(),
        [this, op, then](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            AccountLinkedResult res;
            CallError error;
            if (!readResult(r, &res, &error))
                res.accounts.clear(); // the list is a convenience
            m_linked = res.accounts;
            emit changed();
            if (then)
                then(res.accounts);
        },
        m_timeouts.rpc);
}

void AccountWizard::useLinked(int index) {
    if (m_closed || m_editing || index < 0 || index >= m_linked.size() || m_linked.at(index).configured)
        return;
    useLinkedAccount(m_linked.at(index));
}

void AccountWizard::useLinkedAccount(const LinkedAccount &l) {
    if (!l.config) {
        // A daemon older than the config field.
        emit toast(m_tr->t(QStringLiteral("The mail service does not describe this account; update it and try again")));
        return;
    }
    m_email = l.email;
    if (m_displayName.trimmed().isEmpty())
        m_displayName = l.name;
    clearIdentityMarks();
    startLinked(*l.config);
}

void AccountWizard::startLinked(const AccountInput &config) {
    cancelSession();
    m_appPassword.reset();
    m_linkedCfg = withIdentity(config, identity());
    offerServicesForLinked(*m_linkedCfg);
    m_password.clear();
    setStack({Tag::Identity, Tag::Testing});
    runTest();
}

void AccountWizard::showGoaHint(const signin::Discovery &d, const QString &providerName) {
    m_goaDiscovery = d;
    QString name = signin::providerName(d.provider);
    if (name.isEmpty())
        name = providerName;
    if (name.isEmpty())
        name = signin::providerName(QString::fromLatin1(signin::ProviderMicrosoft365));
    m_goaText = m_tr->t(
        QString::fromUtf8("This address belongs to a %s account. Add it under Settings → Online Accounts, then come "
                          "back here."),
        {name});
    push(Tag::Goa);
}

void AccountWizard::useBrowserInstead() {
    if (m_closed || top() != Tag::Goa || !m_goaDiscovery.oauthAlt)
        return;
    const AccountInput alt = *m_goaDiscovery.oauthAlt;
    showOAuthPrompt(signin::provider(alt), alt, m_goaDiscovery.passwordAlt);
}

void AccountWizard::openOnlineAccounts() {
    if (m_closed)
        return;
    if (!m_launcher || !m_launcher())
        emit toast(m_tr->t(QStringLiteral("Could not open Online Accounts; open GNOME Settings yourself")));
}

void AccountWizard::recheckOnlineAccounts() {
    if (m_closed || m_rechecking)
        return;
    m_rechecking = true;
    emit changed();
    QString email;
    validateEmail(m_email, &email);
    loadLinked([this, email](const QList<LinkedAccount> &linked) {
        m_rechecking = false;
        emit changed();
        LinkedAccount l;
        if (linkedMatch(linked, email, &l) && !l.configured) {
            useLinkedAccount(l);
            return;
        }
        emit toast(m_tr->t(QStringLiteral("This address is not signed in yet")));
    });
}

// --- the browser sign-in -------------------------------------------------------------

QString AccountWizard::signInText() const {
    return m_tr->t(QStringLiteral("Your browser will open so you can sign in to %s. Malachi Mail never sees your "
                                  "password; it only receives permission to read and send your mail."),
                   {m_oauth.name});
}

QString AccountWizard::signInLabel() const {
    return m_tr->t(QStringLiteral("_Sign In with %s"), {m_oauth.name});
}

QString AccountWizard::signInUnavailableText() const {
    return m_tr->t(QStringLiteral("No OAuth client is configured for %s on this computer. Add a client ID to the "
                                  "mail backend's configuration and try again."),
                   {m_oauth.name});
}

void AccountWizard::showOAuthPrompt(const QString &provider, const std::optional<AccountInput> &config,
                                    const std::optional<AccountInput> &passwordAlt) {
    cancelSession();
    const QString email = config ? config->email : m_email;
    m_oauth = OAuthState();
    m_oauth.name = providerLabel(provider, email);
    m_oauth.config = config;
    m_oauth.passwordAlt = passwordAlt;
    offerServicesForSignIn(config);
    m_oauthStack = OAuthStack::Prompt;
    m_signInBusy = false;
    if (m_signInOnly)
        setStack({Tag::OAuth});
    else
        setStack({Tag::Identity, Tag::OAuth});
}

void AccountWizard::signIn() {
    if (m_closed || !oauthShown() || m_oauthStack != OAuthStack::Prompt || m_signInBusy || !m_client)
        return;
    cancelSession();
    m_services.started();
    QJsonObject params;
    if (m_editing) {
        params = accountOAuthStartParams(m_editing->id, browserPage(*m_tr));
    } else if (m_oauth.config) {
        // The daemon asks for the scopes of the services switched on here
        // itself, so one consent covers them all.
        params = accountOAuthStartParams(m_services.apply(withIdentity(*m_oauth.config, identity())),
                                         browserPage(*m_tr));
    } else {
        return;
    }
    m_signInBusy = true;
    emit changed();
    const int op = ++m_op;
    // Not bound to the wizard: a session that comes after the wizard went
    // is cancelled, not left waiting in the daemon.
    const QPointer<AccountWizard> self(this);
    const QPointer<RpcClient> client(m_client);
    const int cancelTimeout = m_timeouts.rpc;
    m_client->call(
        QLatin1String(method::AccountOAuthStart), params,
        [self, client, op, cancelTimeout](const CallResult &r) {
            AccountOAuthStartResult res;
            CallError error;
            const bool ok = readResult(r, &res, &error);
            if (!self || self->m_closed || op != self->m_op || !self->oauthShown()) {
                // Nobody waits for this session any more.
                if (ok && !res.sessionId.isEmpty() && client)
                    client->call(QLatin1String(method::AccountOAuthCancel), accountOAuthCancelParams(res.sessionId),
                                 RpcClient::Callback(), cancelTimeout);
                return;
            }
            AccountWizard *w = self;
            w->m_signInBusy = false;
            emit w->changed();
            if (signin::isClientMissing(error)) {
                w->showOAuthUnavailable();
                return;
            }
            if (!ok) {
                emit w->toast(reading::rpcErrorText(w->m_tr->t(QStringLiteral("Starting the sign-in")), error, *w->m_tr));
                return;
            }
            if (!signin::browserUrl(res.authUrl)) {
                // Only an https address from the daemon is opened: the
                // session is let go and the prompt stays.
                if (!res.sessionId.isEmpty())
                    w->cancelSessionId(res.sessionId);
                emit w->toast(w->m_tr->t(QStringLiteral("The link could not be opened: %s"),
                                         {QStringLiteral("not an https address")}));
                return;
            }
            w->m_oauth.session = res.sessionId;
            w->m_oauth.authUrl = res.authUrl;
            w->m_oauthStack = OAuthStack::Waiting;
            emit w->changed();
            w->launch(res.authUrl);
            w->waitOAuth();
        },
        m_timeouts.oauthStart);
}

void AccountWizard::waitOAuth() {
    if (!m_client)
        return;
    const QString session = m_oauth.session;
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountOAuthWait), accountOAuthWaitParams(session),
        [this, op, session](const CallResult &r) {
            if (m_closed || op != m_op || session != m_oauth.session)
                return;
            AccountOAuthWaitResult res;
            CallError error;
            if (!readResult(r, &res, &error)) {
                oauthFailed(error);
                return;
            }
            if (res.status == QLatin1String(oauthsession::Pending)) {
                waitOAuth();
                return;
            }
            if (res.status == QLatin1String(oauthsession::Complete) && res.config) {
                oauthComplete(*res.config);
                return;
            }
            oauthFailed(protocolError(QStringLiteral("account.oauthWait: unexpected status")));
        },
        m_timeouts.oauthWait);
}

void AccountWizard::oauthComplete(const AccountInput &config) {
    m_linkedCfg = withIdentity(config, identity());
    m_appPassword.reset();
    m_oauth.complete = true;
    m_password.clear();
    m_oauthStack = OAuthStack::Prompt;
    if (m_signInOnly)
        setStack({Tag::OAuth, Tag::Testing});
    else
        setStack({Tag::Identity, Tag::OAuth, Tag::Testing});
    runTest();
}

void AccountWizard::oauthFailed(const CallError &error) {
    cancelSession();
    servicesSignInFailed();
    m_oauthStack = OAuthStack::Prompt;
    emit changed();
    emit toast(oauthErrorText(m_oauth.name, error, *m_tr));
}

void AccountWizard::openBrowser() {
    if (!m_closed && !m_oauth.authUrl.isEmpty())
        launch(m_oauth.authUrl);
}

void AccountWizard::cancelSignIn() {
    if (m_closed || !oauthShown() || m_oauthStack != OAuthStack::Waiting)
        return;
    ++m_op;
    cancelSession();
    // The provider's page may have asked for an administrator's approval
    // of the calendar or the contacts.
    servicesSignInFailed();
    m_oauthStack = OAuthStack::Prompt;
    emit changed();
}

void AccountWizard::cancelSession() {
    const QString id = m_oauth.session;
    m_oauth.session.clear();
    m_oauth.authUrl.clear();
    m_oauth.complete = false;
    if (!id.isEmpty())
        cancelSessionId(id);
}

void AccountWizard::cancelSessionId(const QString &id) {
    // Fire and forget: an unknown or finished session is ignored.
    if (m_client)
        m_client->call(QLatin1String(method::AccountOAuthCancel), accountOAuthCancelParams(id), RpcClient::Callback(),
                       m_timeouts.rpc);
}

void AccountWizard::launch(const QString &url) {
    if (!signin::browserUrl(url)) {
        emit toast(m_tr->t(QStringLiteral("The link could not be opened: %s"), {QStringLiteral("not an https address")}));
        return;
    }
    if (!m_opener) {
        emit toast(m_tr->t(QStringLiteral("The link could not be opened: %s"), {QStringLiteral("no browser")}));
        return;
    }
    if (!m_opener(QUrl(url, QUrl::StrictMode)))
        emit toast(m_tr->t(QStringLiteral("The link could not be opened: %s"),
                           {QStringLiteral("the desktop did not open it")}));
}

void AccountWizard::showOAuthUnavailable() {
    m_oauthStack = OAuthStack::Unavailable;
    emit changed();
}

void AccountWizard::useAppPassword() {
    if (m_closed || !oauthShown() || !m_oauth.passwordAlt)
        return;
    const AccountInput alt = *m_oauth.passwordAlt;
    cancelSession();
    m_appPassword = alt;
    m_oauth = OAuthState();
    m_linkedCfg.reset();
    continueWithAppPassword();
}

void AccountWizard::continueWithAppPassword() {
    Identity id = identity();
    validateEmail(id.email, &id.email);
    applyConfig(mergeIdentity(*m_appPassword, id));
    if (id.password.isEmpty()) {
        setStack({Tag::Identity});
        requirePassword(m_tr->t(QStringLiteral("Enter the app password for this account")));
        return;
    }
    setStack({Tag::Identity, Tag::Servers, Tag::Testing});
    runTest();
}

void AccountWizard::signInAgain() {
    m_trust.reset(); // as back(): the question was about the page left
    const QString provider = m_linkedCfg ? signin::provider(*m_linkedCfg) : QString();
    const std::optional<AccountInput> config = m_oauth.config;
    const std::optional<AccountInput> alt = m_oauth.passwordAlt;
    showOAuthPrompt(provider, config, alt);
}

// --- services ----------------------------------------------------------------------

std::optional<accountservices::View> AccountWizard::servicesView() const {
    return m_services.view(!m_servicesOnTest, *m_tr);
}

QString AccountWizard::servicesTitle() const {
    const auto v = servicesView();
    return v ? v->title : QString();
}

QString AccountWizard::servicesNote() const {
    const auto v = servicesView();
    return v ? v->note : QString();
}

QVariantList AccountWizard::services() const {
    QVariantList out;
    if (const auto v = servicesView()) {
        for (const accountservices::Row &r : v->rows)
            out.append(QVariantMap{{QStringLiteral("title"), r.title}, {QStringLiteral("on"), r.on}});
    }
    return out;
}

QString AccountWizard::mailOnlyLabel() const {
    const auto v = servicesView();
    return v ? v->mailOnly : QString();
}

void AccountWizard::setServiceOn(int index, bool on) {
    const QList<accountservices::Service> offered = m_services.offeredServices();
    if (index < 0 || index >= offered.size())
        return;
    m_services.set(offered.at(index), on);
    emit changed();
}

void AccountWizard::offerServicesForSignIn(const std::optional<AccountInput> &config) {
    m_servicesOnTest = false;
    m_services.offer(config, m_editing.has_value());
    emit changed();
}

void AccountWizard::offerServicesForLinked(const AccountInput &config) {
    const bool goa = !m_editing && signin::kindOf(config) == signin::Kind::Goa;
    m_servicesOnTest = goa;
    m_services.offer(goa ? std::optional<AccountInput>(config) : std::nullopt, false);
    emit changed();
}

void AccountWizard::clearServices() {
    m_servicesOnTest = false;
    m_services.offer(std::nullopt, false);
    emit changed();
}

void AccountWizard::servicesSignInFailed() {
    if (m_servicesOnTest)
        return;
    m_services.failed();
    emit changed();
}

void AccountWizard::mailOnly() {
    if (m_closed || m_servicesOnTest || !m_services.mailOnly())
        return;
    emit changed();
    signIn();
}

AccountInput AccountWizard::withServicesForAdd(const AccountInput &config) const {
    if (!m_servicesOnTest || m_editing)
        return config;
    return m_services.apply(config);
}

// --- servers, test, results ------------------------------------------------------------

void AccountWizard::applyConfig(const AccountInput &config) {
    m_accountName = config.name;
    m_imap.apply(config.imap);
    m_smtp.apply(config.smtp);
    emit changed();
}

AccountInput AccountWizard::assembleConfig() const {
    if (m_linkedCfg)
        return withIdentity(*m_linkedCfg, identity());
    return buildConfig(identity(), m_accountName, m_imap.read(), m_smtp.read());
}

Credentials AccountWizard::credentials() const {
    if (!m_linkedCfg)
        return credentialsFor(identity());
    Credentials c;
    if (signin::kindOf(*m_linkedCfg) == signin::Kind::OAuth && m_oauth.complete && !m_oauth.session.isEmpty())
        c.oauthSession = m_oauth.session;
    return c;
}

void AccountWizard::test() {
    if (m_closed || top() != Tag::Servers)
        return;
    const ServerProblems p = validateServers(m_imap.read(), m_smtp.read());
    if (p.any()) {
        m_imap.m_hostError = p.imapHost;
        m_imap.m_usernameError = p.imapUser;
        m_smtp.m_hostError = p.smtpHost;
        m_smtp.m_usernameError = p.smtpUser;
        emit m_imap.changed();
        emit m_smtp.changed();
        return;
    }
    push(Tag::Testing);
    runTest();
}

void AccountWizard::retry() {
    if (m_closed || page() != Page::Results)
        return;
    runTest();
}

void AccountWizard::hideButtons() {
    m_buttonsShown = false;
    m_imap.m_buttonsShown = m_smtp.m_buttonsShown = false;
    emit m_imap.changed();
    emit m_smtp.changed();
}

void AccountWizard::showButtons(Outcome outcome) {
    m_outcome = outcome;
    m_buttonsShown = true;
    m_imap.m_buttonsShown = m_smtp.m_buttonsShown = true;
    emit m_imap.changed();
    emit m_smtp.changed();
}

void AccountWizard::runTest() {
    if (!m_client)
        return;
    m_trust.reset();
    m_progressTitle = m_tr->t(QString::fromUtf8("Testing Connection…"));
    m_testing = true;
    hideButtons();
    m_tested = assembleConfig();
    // Empty credentials of an account being edited mean "use the stored
    // password or sign-in".
    const QJsonObject params =
        accountTestParams(m_editing ? m_editing->id : QString(), m_tested, credentials());
    emit changed();
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountTest), params,
        [this, op](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            AccountTestResult res;
            CallError error;
            readResult(r, &res, &error);
            showResults(res, error);
        },
        m_timeouts.test);
}

void AccountWizard::showResults(const AccountTestResult &res, const CallError &error) {
    const bool failed = error.kind != CallError::Kind::None;
    // A Graph account has one endpoint, the mailbox; a Google account is
    // tested like any IMAP one, only without a password to correct.
    const bool linked = m_linkedCfg.has_value();
    const bool browser = linked && signin::kindOf(*m_linkedCfg) == signin::Kind::OAuth;
    const bool graph = linked && m_linkedCfg->protocol() == AccountKind::Graph;
    m_graphShown = graph;
    m_resultsDescription.clear();
    m_imap.m_offer.reset();
    m_smtp.m_offer.reset();
    Outcome outcome;
    if (failed) {
        const QString text = reading::rpcErrorText(m_tr->t(QStringLiteral("Testing the connection")), error, *m_tr);
        const QString icon = QStringLiteral("dialog-warning-symbolic");
        m_imap.m_resultText = m_smtp.m_resultText = m_graphText = text;
        m_imap.m_resultIcon = m_smtp.m_resultIcon = m_graphIcon = icon;
        outcome = Outcome::Failed;
        if (passwordMissing(error, linked)) {
            // No password stored and none typed: ask for it like for a
            // refused one, and offer no "Save Anyway" without it.
            outcome = Outcome::AuthFailed;
        }
    } else if (graph) {
        const EndpointSummary s = endpointSummary(res.graph, *m_tr);
        m_graphIcon = s.icon;
        m_graphText = s.text;
        outcome = classify(res);
    } else {
        EndpointSummary s = endpointSummary(res.imap, *m_tr);
        m_imap.m_resultIcon = s.icon;
        m_imap.m_resultText = s.text;
        s = endpointSummary(res.smtp, *m_tr);
        m_smtp.m_resultIcon = s.icon;
        m_smtp.m_resultText = s.text;
        outcome = classify(res);
        if (!linked) {
            m_imap.m_offer = offerFor(res.imap, m_tested.imap);
            m_smtp.m_offer = offerFor(res.smtp, m_tested.smtp);
        }
    }
    m_signInAgain = false;
    if (browser && (outcome == Outcome::AuthFailed || signin::testNeedsSignIn(res, error))) {
        // No password to correct either: the browser sign-in, or the
        // permissions granted in it, must be renewed.
        outcome = Outcome::Failed;
        m_signInAgain = true;
        m_resultsDescription = m_tr->t(QStringLiteral(
            "The server refused the sign-in. Sign in again and make sure access to mail is allowed."));
    } else if (linked && outcome == Outcome::AuthFailed) {
        // The sign-in, or the permissions it was granted, live in GNOME
        // Online Accounts.
        outcome = Outcome::Failed;
        m_resultsDescription = m_tr->t(QString::fromUtf8(
            "The server refused the sign-in. Sign in to the account again in Settings → Online Accounts and make "
            "sure access to mail is allowed."));
    }

    m_testing = false;
    switch (outcome) {
    case Outcome::Ok:
        m_resultsIcon = QStringLiteral("emblem-ok-symbolic");
        m_resultsTitle = m_editing ? m_tr->t(QStringLiteral("Ready to Save")) : m_tr->t(QStringLiteral("Ready to Add"));
        break;
    case Outcome::AuthFailed:
        m_resultsIcon = QStringLiteral("dialog-warning-symbolic");
        m_resultsTitle = m_tr->t(QStringLiteral("Connection Failed"));
        showButtons(outcome);
        if (passwordMissing(error, linked)) {
            // No password at all: the first page asks for it.
            popTo(Tag::Identity);
            askPassword(ErrorCode::AuthRequired);
            return;
        }
        // Omarchy's own, beyond the GTK client (wizard.go goes back to the
        // first page at once): the results say that the server refused
        // the sign-in and stay, with Change Password and Edit Servers. The
        // servers typed and a certificate trusted are kept, so that a
        // refused password never sends the user round the discovery and
        // the certificate question again.
        m_resultsDescription = passwordBannerText(ErrorCode::AuthFailed, m_imap.read().host, *m_tr) +
                               QStringLiteral("\n") +
                               // TRANSLATORS: the account assistant's results after the server refused the
                               // sign-in, under "The server rejected the user name or password".
                               m_tr->t(QStringLiteral("Change the password, or the user name under Edit Servers."));
        break;
    case Outcome::Failed:
        m_resultsIcon = QStringLiteral("dialog-warning-symbolic");
        m_resultsTitle = m_tr->t(QStringLiteral("Connection Failed"));
        break;
    }
    showButtons(outcome);
    emit changed();
}

QString AccountWizard::editLabel() const {
    if (m_signInAgain)
        return m_tr->t(QStringLiteral("_Sign In Again"));
    return m_tr->t(QStringLiteral("_Edit Servers"));
}

QString AccountWizard::addLabel() const {
    return m_editing ? m_tr->t(QStringLiteral("_Save")) : m_tr->t(QStringLiteral("_Add Account"));
}

QString AccountWizard::addAnywayLabel() const {
    return m_editing ? m_tr->t(QStringLiteral("Save _Anyway")) : m_tr->t(QStringLiteral("Add _Anyway"));
}

void AccountWizard::edit() {
    if (m_closed || page() != Page::Results || !editShown())
        return;
    if (m_signInAgain) {
        signInAgain();
        return;
    }
    // The question was about the results left behind, as with back().
    m_trust.reset();
    popTo(Tag::Servers);
}

void AccountWizard::changePassword() {
    if (m_closed || page() != Page::Results || !changePasswordShown())
        return;
    m_trust.reset();
    popTo(Tag::Identity);
    askPassword(ErrorCode::AuthFailed);
}

void AccountWizard::add() {
    if (m_closed || page() != Page::Results || !(addShown() || addAnywayShown()) || !m_client)
        return;
    const AccountInput cfg = withServicesForAdd(assembleConfig());
    const Credentials creds = credentials();
    const std::optional<Account> editing = m_editing;
    m_progressTitle = editing ? m_tr->t(QString::fromUtf8("Saving Account…")) : m_tr->t(QString::fromUtf8("Adding Account…"));
    m_testing = true;
    m_saving = true;
    m_trust.reset();
    const Outcome outcome = m_outcome;
    hideButtons();
    emit changed();
    const int op = ++m_op;
    const auto done = [this, op, cfg, editing, outcome](const CallResult &r) {
        if (m_closed || op != m_op)
            return;
        m_saving = false;
        QString id;
        CallError error;
        if (editing) {
            id = editing->id;
            if (!r.ok)
                error = r.error;
        } else {
            AccountAddResult res;
            if (readResult(r, &res, &error))
                id = res.accountId;
        }
        if (error.kind != CallError::Kind::None) {
            m_testing = false;
            showButtons(outcome);
            emit changed();
            emit toast(saveErrorText(error, editing.has_value(), *m_tr));
            return;
        }
        // The daemon consumed the sign-in: closing must not cancel it.
        m_oauth = OAuthState();
        m_saved = cfg;
        m_done = true;
        m_closed = true;
        m_password.clear();
        emit changed();
        emit finished(id);
        emit closed();
    };
    if (editing)
        m_client->call(this, QLatin1String(method::AccountUpdate), accountUpdateParams(editing->id, cfg, creds), done,
                       m_timeouts.add);
    else
        m_client->call(this, QLatin1String(method::AccountAdd), accountAddParams(cfg, creds), done, m_timeouts.add);
}

// --- certificates ----------------------------------------------------------------------

void AccountWizard::askTrust(int endpoint) {
    if (m_closed || page() != Page::Results || (endpoint != 0 && endpoint != 1))
        return;
    TrustQuestion q;
    if (!trustQuestion(endpoint == 0 ? Endpoint::Imap : Endpoint::Smtp, m_imap.m_offer, m_smtp.m_offer, *m_tr,
                       m_locale, now(), &q))
        return;
    m_trust = q;
    m_trustOp = m_op;
    emit changed();
}

QVariantList AccountWizard::trustDetails() const {
    QVariantList out;
    if (!m_trust)
        return out;
    for (const DetailRow &r : m_trust->details)
        out.append(QVariantMap{{QStringLiteral("label"), r.label},
                               {QStringLiteral("value"), r.value},
                               {QStringLiteral("monospace"), r.monospace}});
    return out;
}

void AccountWizard::cancelTrust() {
    if (!m_trust)
        return;
    m_trust.reset();
    emit changed();
}

void AccountWizard::trustCertificate() {
    if (!m_trust)
        return;
    const TrustQuestion q = *m_trust;
    m_trust.reset();
    emit changed();
    if (m_closed || m_trustOp != m_op)
        return;
    for (WizardEndpoint *e : {&m_imap, &m_smtp}) {
        const bool target = e == &m_imap ? q.trustsImap : q.trustsSmtp;
        if (!target || !e->m_offer || !e->m_offer->problem.cert)
            continue;
        ServerConfig pinned = e->m_offer->server;
        pinned.certificateSha256 = e->m_offer->problem.cert->sha256;
        e->m_pinned = pinned;
        emit e->changed();
    }
    runTest();
}

void AccountWizard::forgetCertificate(int endpoint) {
    if (endpoint == 0)
        m_imap.forget();
    else if (endpoint == 1)
        m_smtp.forget();
}

} // namespace malachi
