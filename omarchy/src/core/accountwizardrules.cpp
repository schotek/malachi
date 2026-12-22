// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/accountwizardrules.h"

#include "core/composeaddress.h"
#include "core/endpointerror.h"
#include "core/gettextformat.h"
#include "core/listformat.h"
#include "core/readerformat.h"

namespace malachi::accountwizard {

// --- fields.go ---------------------------------------------------------------

QStringList securityChoices() {
    return {QString::fromLatin1(security::Tls), QString::fromLatin1(security::StartTls),
            QString::fromLatin1(security::None)};
}

QStringList securityLabels(const Catalog &tr) {
    return {tr.t(QStringLiteral("TLS")), tr.t(QStringLiteral("STARTTLS")), tr.t(QStringLiteral("None"))};
}

int indexOfSecurity(const QString &s) {
    const qsizetype i = securityChoices().indexOf(s);
    return i < 0 ? 0 : int(i);
}

QString securityAt(int index) {
    const QStringList choices = securityChoices();
    if (index >= 0 && index < choices.size())
        return choices.at(index);
    return QString::fromLatin1(security::Tls);
}

int defaultPort(Endpoint kind, const QString &sec) {
    const bool tls = sec == QLatin1String(security::Tls);
    if (kind == Endpoint::Imap)
        return tls ? 993 : 143;
    return tls ? 465 : 587;
}

int portForSecurityChange(Endpoint kind, int port, const QString &from, const QString &to) {
    if (from == to)
        return port;
    if (port == 0 || port == defaultPort(kind, from))
        return defaultPort(kind, to);
    return port;
}

bool validateEmail(const QString &text, QString *out) {
    const QString s = text.trimmed();
    if (s.isEmpty())
        return false;
    Address a;
    if (!composeaddress::parseMailbox(s, &a) || !a.name.isEmpty() || a.address != s)
        return false;
    if (out)
        *out = s;
    return true;
}

QString domain(const QString &email) {
    const qsizetype i = email.lastIndexOf(QLatin1Char('@'));
    if (i < 0 || i == email.size() - 1)
        return QString();
    return email.mid(i + 1).toLower();
}

QString suggestAccountName(const QString &email) {
    const QString d = domain(email);
    return d.isEmpty() ? email : d;
}

AccountInput guessConfig(const QString &email) {
    const QString d = domain(email);
    AccountInput c;
    c.email = email;
    c.kind = QStringLiteral("imap");
    ServerConfig imap;
    imap.host = QStringLiteral("imap.") + d;
    imap.port = 993;
    imap.security = QString::fromLatin1(security::Tls);
    imap.username = email;
    imap.authMethod = QString::fromLatin1(authmethod::Password);
    ServerConfig smtp = imap;
    smtp.host = QStringLiteral("smtp.") + d;
    smtp.port = 587;
    smtp.security = QString::fromLatin1(security::StartTls);
    c.imap = imap;
    c.smtp = smtp;
    return c;
}

AccountInput mergeIdentity(AccountInput cfg, const Identity &id) {
    cfg.email = id.email;
    cfg.displayName = id.displayName.trimmed();
    if (cfg.name.trimmed().isEmpty())
        cfg.name = suggestAccountName(id.email);
    const AccountInput guess = guessConfig(id.email);
    cfg.kind = QStringLiteral("imap");
    cfg.graph.reset();
    ServerConfig imap = cfg.imap ? *cfg.imap : *guess.imap;
    ServerConfig smtp = cfg.smtp ? *cfg.smtp : *guess.smtp;
    for (ServerConfig *sc : {&imap, &smtp}) {
        if (sc->username.trimmed().isEmpty())
            sc->username = id.email;
        sc->authMethod = QString::fromLatin1(authmethod::Password);
    }
    cfg.imap = imap;
    cfg.smtp = smtp;
    return cfg;
}

IdentityProblems validateIdentity(const Identity &id, bool passwordRequired) {
    IdentityProblems p;
    p.email = !validateEmail(id.email);
    p.password = passwordRequired && id.password.isEmpty();
    return p;
}

ServerProblems validateServers(const ServerFields &imap, const ServerFields &smtp) {
    ServerProblems p;
    p.imapHost = imap.host.trimmed().isEmpty();
    p.imapUser = imap.username.trimmed().isEmpty();
    p.smtpHost = smtp.host.trimmed().isEmpty();
    p.smtpUser = smtp.username.trimmed().isEmpty();
    return p;
}

ServerConfig serverConfig(const ServerFields &f) {
    ServerConfig s;
    s.host = f.host.trimmed();
    s.port = f.port;
    s.security = f.security;
    s.username = f.username.trimmed();
    s.authMethod = QString::fromLatin1(authmethod::Password);
    s.certificateSha256 = f.certificateSha256;
    return s;
}

AccountInput buildConfig(const Identity &id, const QString &name, const ServerFields &imap, const ServerFields &smtp) {
    AccountInput c;
    c.email = id.email.trimmed();
    c.name = name.trimmed();
    if (c.name.isEmpty())
        c.name = suggestAccountName(c.email);
    c.displayName = id.displayName.trimmed();
    c.kind = QStringLiteral("imap");
    c.imap = serverConfig(imap);
    c.smtp = serverConfig(smtp);
    return c;
}

Credentials credentialsFor(const Identity &id) {
    Credentials c;
    c.password = id.password;
    return c;
}

// --- results.go --------------------------------------------------------------

Outcome classify(const AccountTestResult &res) {
    bool any = false;
    bool ok = true;
    for (const std::optional<EndpointTestResult> *r : {&res.imap, &res.smtp, &res.graph}) {
        if (!*r)
            continue;
        any = true;
        if (!(*r)->ok)
            ok = false;
        if ((*r)->error && (*r)->error->code == ErrorCode::AuthFailed)
            return Outcome::AuthFailed;
    }
    if (!any)
        return Outcome::Failed;
    return ok ? Outcome::Ok : Outcome::Failed;
}

EndpointSummary endpointSummary(const std::optional<EndpointTestResult> &r, const Catalog &tr) {
    if (!r)
        return {QStringLiteral("dialog-question-symbolic"), tr.t(QStringLiteral("Not tested"))};
    if (r->ok)
        return {QStringLiteral("emblem-ok-symbolic"), tr.t(QStringLiteral("Connected in %d ms"), {r->latencyMs})};
    return {QStringLiteral("dialog-error-symbolic"), endpointErrorText(r->error, tr)};
}

bool passwordMissing(const CallError &error, bool linked) {
    return !linked && error.kind == CallError::Kind::Daemon && error.error.code == ErrorCode::AuthRequired;
}

QString passwordBannerText(ErrorCode reason, const QString &imapHost, const Catalog &tr) {
    if (reason == ErrorCode::AuthRequired)
        return tr.t(QStringLiteral("No password is stored for this account. Enter it to continue."));
    if (googleHost(imapHost))
        return tr.t(QStringLiteral(
            "Google rejected the sign-in. It does not accept the account's password here: create an app password "
            "in your Google Account and enter that one. For a work or school account, the administrator has to "
            "allow app passwords and IMAP."));
    return tr.t(QStringLiteral("The server rejected the user name or password"));
}

bool googleHost(const QString &host) {
    QString h = host.trimmed();
    if (h.endsWith(QLatin1Char('.')))
        h.chop(1);
    h = h.toLower();
    return h == QLatin1String("imap.gmail.com") || h == QLatin1String("smtp.gmail.com") ||
           h == QLatin1String("imap.googlemail.com") || h == QLatin1String("smtp.googlemail.com");
}

// --- oauth.go, linked.go -----------------------------------------------------

QString providerLabel(const QString &provider, const QString &email) {
    const QString name = signin::providerName(provider);
    return name.isEmpty() ? suggestAccountName(email) : name;
}

OAuthBrowserPage browserPage(const Catalog &tr) {
    OAuthBrowserPage p;
    p.successTitle = tr.t(QStringLiteral("Signed in"));
    p.successText = tr.t(QStringLiteral("You can close this tab and return to Malachi Mail."));
    p.failureTitle = tr.t(QStringLiteral("Sign-in failed"));
    p.failureText = tr.t(QStringLiteral("Return to Malachi Mail and try again."));
    return p;
}

QString oauthErrorText(const QString &provider, const CallError &error, const Catalog &tr) {
    QString signedInAs;
    switch (signin::classifyFailure(error, &signedInAs)) {
    case signin::Failure::Cancelled:
        return tr.t(QStringLiteral("The sign-in was cancelled"));
    case signin::Failure::Refused:
        return tr.t(QStringLiteral("The sign-in with %s was refused"), {provider});
    case signin::Failure::Timeout:
        return tr.t(QStringLiteral("The sign-in took too long; try again"));
    case signin::Failure::WrongAccount:
        return tr.t(QStringLiteral("The browser signed in to %s, not to this address"), {signedInAs});
    case signin::Failure::Other:
        break;
    }
    return reading::rpcErrorText(tr.t(QStringLiteral("Signing in")), error, tr);
}

AccountInput withIdentity(AccountInput cfg, const Identity &id) {
    cfg.displayName = id.displayName.trimmed();
    const QString name = cfg.name.trimmed();
    if (name.isEmpty() || name.compare(cfg.email, Qt::CaseInsensitive) == 0)
        cfg.name = suggestAccountName(cfg.email);
    return cfg;
}

bool linkedMatch(const QList<LinkedAccount> &linked, const QString &email, LinkedAccount *out) {
    const QString want = email.trimmed().toLower();
    for (const LinkedAccount &l : linked) {
        if (l.email.toLower() == want) {
            if (out)
                *out = l;
            return true;
        }
    }
    return false;
}

// --- wizard.go ---------------------------------------------------------------

QString saveErrorText(const CallError &error, bool editing, const Catalog &tr) {
    if (error.kind == CallError::Kind::Daemon && error.error.code == ErrorCode::Conflict)
        return tr.t(QStringLiteral("An account with this e-mail address already exists"));
    if (editing)
        return reading::rpcErrorText(tr.t(QStringLiteral("Saving the account")), error, tr);
    return reading::rpcErrorText(tr.t(QStringLiteral("Adding the account")), error, tr);
}

// --- trust.go ----------------------------------------------------------------

std::optional<TrustOffer> offerFor(const std::optional<EndpointTestResult> &result,
                                   const std::optional<ServerConfig> &server) {
    if (!server)
        return std::nullopt;
    certtrust::Problem p;
    if (!certtrust::trustable(result, *server, &p))
        return std::nullopt;
    return TrustOffer{p, *server};
}

QList<DetailRow> certificateDetails(const CertificateInfo &c, const QString &previous, const Catalog &tr,
                                    const QLocale &locale, const QDateTime &now) {
    QList<DetailRow> rows;
    const auto add = [&](const QString &key, const QString &value, bool monospace) {
        if (!value.isEmpty())
            rows.append(DetailRow{key, value, monospace});
    };
    const QString cert = QStringLiteral("certificate");
    add(tr.c(cert, QStringLiteral("SHA-256 fingerprint")), certtrust::formatFingerprint(c.sha256), true);
    add(tr.c(cert, QStringLiteral("Previously trusted")), previous, true);
    add(tr.c(cert, QStringLiteral("Issued to")), certtrust::issuedTo(c), false);
    add(tr.c(cert, QStringLiteral("Issued by")), c.issuer, false);
    if (c.notBefore.isValid() && c.notAfter.isValid()) {
        const QString period = GettextFormat::format(
            tr.c(cert, QStringLiteral("%s to %s")),
            {listformat::formatDate(tr, locale, c.notBefore, now), listformat::formatDate(tr, locale, c.notAfter, now)});
        add(tr.c(cert, QStringLiteral("Valid")), period, false);
    }
    if (c.selfSigned)
        rows.append(DetailRow{tr.c(cert, QStringLiteral("Self-signed")), QString(), false});
    return rows;
}

bool trustQuestion(Endpoint asked, const std::optional<TrustOffer> &imap, const std::optional<TrustOffer> &smtp,
                   const Catalog &tr, const QLocale &locale, const QDateTime &now, TrustQuestion *out) {
    const std::optional<TrustOffer> &offer = asked == Endpoint::Imap ? imap : smtp;
    const std::optional<TrustOffer> &other = asked == Endpoint::Imap ? smtp : imap;
    if (!offer || !offer->problem.cert)
        return false;
    TrustQuestion q;
    q.trustsImap = asked == Endpoint::Imap;
    q.trustsSmtp = asked == Endpoint::Smtp;
    if (other && certtrust::sameCertificate(offer->problem.cert, other->problem.cert))
        q.trustsImap = q.trustsSmtp = true;
    QList<const TrustOffer *> targets;
    if (q.trustsImap)
        targets.append(&*imap);
    if (q.trustsSmtp)
        targets.append(&*smtp);
    QString servers = certtrust::serverName(targets.first()->server);
    if (targets.size() == 2)
        servers = tr.t(QStringLiteral("%s and %s"), {servers, certtrust::serverName(targets.at(1)->server)});
    bool changed = false;
    QString previous;
    for (const TrustOffer *t : targets) {
        if (certtrust::categoryOf(t->problem) == certtrust::Category::Changed)
            changed = true;
        if (previous.isEmpty() && !t->problem.expected.isEmpty())
            previous = certtrust::formatFingerprint(t->problem.expected);
    }
    if (!changed)
        previous.clear();
    if (changed) {
        q.heading = tr.t(QStringLiteral("Trust the New Certificate?"));
        q.body = tr.t(QStringLiteral("The certificate of %s has changed since you trusted it. If you did not renew it "
                                     "yourself, someone may be intercepting the connection. Trust the new certificate "
                                     "only if you know why it changed."),
                      {servers});
    } else {
        q.heading = tr.t(QStringLiteral("Trust This Certificate?"));
        q.body = tr.t(QStringLiteral("Only trust a certificate you expect, for example the one of a mail bridge on your "
                                     "own computer. Malachi Mail will then accept exactly this certificate for %s and "
                                     "no other, even if it is self-signed, issued for another name or expired."),
                      {servers});
    }
    q.confirm = tr.t(QStringLiteral("_Trust"));
    q.details = certificateDetails(*offer->problem.cert, previous, tr, locale, now);
    *out = q;
    return true;
}

// --- window/accounts_page.go, window/sync.go ---------------------------------

Editor accountEditor(const Account &a) {
    switch (a.config.kind) {
    case AccountKind::Jira:
        return Editor::Jira;
    case AccountKind::Eway:
        return Editor::Eway;
    case AccountKind::Ai:
        return Editor::AI;
    case AccountKind::Storage:
        return Editor::Storage;
    default:
        return Editor::MailWizard;
    }
}

JiraEditor jiraEditor(ErrorCode reason) {
    return reason == ErrorCode(0) ? JiraEditor::Settings : JiraEditor::Token;
}

bool editsPassword(signin::Kind kind, ErrorCode reason) {
    return kind == signin::Kind::Password && (reason == ErrorCode::AuthRequired || reason == ErrorCode::AuthFailed);
}

SignInRoute signInRoute(const Account &a, ErrorCode reason) {
    const signin::Kind kind = signin::kindOf(a.config);
    const Editor editor = accountEditor(a);
    if (editor == Editor::Jira && editsPassword(kind, reason))
        return SignInRoute::JiraToken;
    if (editor == Editor::Eway)
        return SignInRoute::Eway;
    if (editor == Editor::AI)
        return SignInRoute::AI;
    if (editsPassword(kind, reason))
        return SignInRoute::Password;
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

} // namespace malachi::accountwizard
