// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure parts of ui/internal/accountwizard: fields.go,
// results.go, the texts and rules of oauth.go, linked.go and trust.go
// (offerFor, the question of onTrust, certificateDetails), saveErrorText
// of wizard.go, with fields_test.go, results_test.go and oauth_test.go;
// and of editsPassword and the route of signInAgain in
// ui/internal/window/sync.go with accountEditor and jiraEditor of
// accounts_page.go.
//
// The mail account assistant: identity → discovery → server settings →
// connection test → account.add. The daemon discovers, tests and
// validates; this only checks field syntax, fills port defaults and words
// the results. The flow itself is AccountWizard (accountwizard.h).
#pragma once

#include "core/apiaccounts.h"
#include "core/catalog.h"
#include "core/certtrust.h"
#include "core/rpcclient.h"
#include "core/signin.h"

#include <QDateTime>
#include <QList>
#include <QLocale>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi::accountwizard {

// --- fields.go ---------------------------------------------------------------

// The IMAP or SMTP side of the settings.
enum class Endpoint { Imap, Smtp };

// What the first page collects.
struct Identity {
    QString displayName;
    QString email;
    QString password;
};

// The rows of one endpoint on the Servers page, plus the certificate the
// endpoint pins: the rows carry it only while they still describe the
// server it was trusted for (certtrust::keepPin).
struct ServerFields {
    QString host;
    int port = 0;
    QString security;
    QString username;
    QString certificateSha256;
};

// The order of the Security choice: tls, starttls, none.
QStringList securityChoices();
// Their labels, in that order ("TLS", "STARTTLS", "None").
QStringList securityLabels(const Catalog &tr);
int indexOfSecurity(const QString &security); // 0 for one not known
QString securityAt(int index);                 // tls out of range

// The conventional port of a security mode.
int defaultPort(Endpoint kind, const QString &security);
// Keeps a custom port and swaps only the default of the previous mode for
// the default of the new one.
int portForSecurityChange(Endpoint kind, int port, const QString &from, const QString &to);

// Trims and accepts only a bare address: no display name, no comments.
// `out` gets the trimmed address on success.
bool validateEmail(const QString &text, QString *out = nullptr);
// The lower-cased part after the last '@', or "".
QString domain(const QString &email);
// The default account name: the address's domain, else the address.
QString suggestAccountName(const QString &email);
// The fallback when discovery finds nothing.
AccountInput guessConfig(const QString &email);
// What the identity page knows copied into a discovered or guessed IMAP
// configuration; missing endpoints are filled from the guess.
AccountInput mergeIdentity(AccountInput config, const Identity &id);

struct IdentityProblems {
    bool email = false;
    bool password = false;
    bool any() const { return email || password; }
};
// Address syntax and, when required, a non-empty password.
IdentityProblems validateIdentity(const Identity &id, bool passwordRequired);

struct ServerProblems {
    bool imapHost = false;
    bool imapUser = false;
    bool smtpHost = false;
    bool smtpUser = false;
    bool any() const { return imapHost || imapUser || smtpHost || smtpUser; }
};
// Empty hosts and user names; the rest is the daemon's call.
ServerProblems validateServers(const ServerFields &imap, const ServerFields &smtp);

// The wire configuration from the rows; the one place that sets the
// authentication method.
AccountInput buildConfig(const Identity &id, const QString &name, const ServerFields &imap, const ServerFields &smtp);
ServerConfig serverConfig(const ServerFields &fields);
Credentials credentialsFor(const Identity &id);

// --- results.go --------------------------------------------------------------

enum class Outcome {
    Ok,         // every endpoint answered
    AuthFailed, // credentials refused somewhere: back to the identity page
    Failed,     // anything else: retry, edit, or add anyway
};

// The outcome over the endpoints the daemon reported; none is Failed.
Outcome classify(const AccountTestResult &result);

// The row icon (GTK symbolic name) and subtitle of one endpoint; none is
// an endpoint the daemon did not test. The server's capabilities are
// hostile data and never shown.
struct EndpointSummary {
    QString icon;
    QString text;
};
EndpointSummary endpointSummary(const std::optional<EndpointTestResult> &result, const Catalog &tr);

// An account.test that failed as a whole with authRequired for an account
// that signs in with a password (linked false).
bool passwordMissing(const CallError &error, bool linked);

// The identity page's banner when the password is what to fix: none
// stored (authRequired), else refused; Google's servers take an app
// password only.
QString passwordBannerText(ErrorCode reason, const QString &imapHost, const Catalog &tr);

// A mail server of Gmail and Google Workspace, as typed or discovered.
bool googleHost(const QString &host);

// --- oauth.go, linked.go -----------------------------------------------------

// The provider's brand name, or for one not known the address's domain.
QString providerLabel(const QString &provider, const QString &email);

// The texts of the page the browser shows once the provider sent it back.
OAuthBrowserPage browserPage(const Catalog &tr);

// The sentence for a browser sign-in that ended without an account.
QString oauthErrorText(const QString &provider, const CallError &error, const Catalog &tr);

// The daemon-built account of a linked sign-in with the display name, and
// an account name from the address when the daemon left it at the address.
AccountInput withIdentity(AccountInput config, const Identity &id);

// The linked account with the address (case-insensitive).
bool linkedMatch(const QList<LinkedAccount> &linked, const QString &email, LinkedAccount *out = nullptr);

// --- wizard.go ---------------------------------------------------------------

QString saveErrorText(const CallError &error, bool editing, const Catalog &tr);

// --- trust.go ----------------------------------------------------------------

// A certificate the results page offers to trust: what the test reported
// and the endpoint configuration it was tested with.
struct TrustOffer {
    certtrust::Problem problem;
    ServerConfig server;
};
// None when the certificate cannot be trusted or the endpoint is missing.
std::optional<TrustOffer> offerFor(const std::optional<EndpointTestResult> &result,
                                   const std::optional<ServerConfig> &server);

// One line of the certificate's details: a label and the server's text
// (plain). A line with an empty value ("Self-signed") is the label alone.
struct DetailRow {
    QString label;
    QString value;
    bool monospace = false;

    bool operator==(const DetailRow &o) const {
        return label == o.label && value == o.value && monospace == o.monospace;
    }
};
// What the certificate says about itself, the fingerprint first; previous
// is the formatted fingerprint trusted before a pinMismatch, "" otherwise.
QList<DetailRow> certificateDetails(const CertificateInfo &cert, const QString &previous, const Catalog &tr,
                                    const QLocale &locale, const QDateTime &now);

// The confirmation of "Trust Certificate…" on `asked`'s result row. When
// the other endpoint presented the same certificate one confirmation
// trusts both (trustsImap and trustsSmtp). A pinned certificate that
// changed gets its own warning and shows the fingerprint trusted before.
struct TrustQuestion {
    QString heading;
    QString body;
    QString confirm; // with its mnemonic underscore
    QList<DetailRow> details;
    bool trustsImap = false;
    bool trustsSmtp = false;
};
// False when `asked` offers nothing.
bool trustQuestion(Endpoint asked, const std::optional<TrustOffer> &imap, const std::optional<TrustOffer> &smtp,
                   const Catalog &tr, const QLocale &locale, const QDateTime &now, TrustQuestion *out);

// --- window/accounts_page.go, window/sync.go ---------------------------------

// What edits an account.
enum class Editor { MailWizard, Jira, Eway, AI, Storage };
Editor accountEditor(const Account &account);

// What edits a Jira account from an "edit account" route
// (accounts_page.go jiraEditor): its settings, unless the route asks for
// the token (reason is the reason of the sign-in banner or of an
// account's Sign In in the status popover; 0 when it is not known), which
// the Jira assistant replaces (JiraWizardFlow::startEdit,
// core/jirawizardflow.h).
enum class JiraEditor { Settings, Token };
JiraEditor jiraEditor(ErrorCode reason);

// Whether the repair of a sign-in problem is a new password: an account
// of the password kind refused (authFailed) or without one (authRequired).
bool editsPassword(signin::Kind kind, ErrorCode reason);

// Where the sign-in banner's or the status popover's "Sign In" leads
// (signInAgain): the Jira assistant for the token, the eWay-CRM assistant,
// the AI account's dialog, this assistant asking for the password, the
// daemon's sign-in in the browser, Online Accounts, or Preferences.
enum class SignInRoute { JiraToken, Eway, AI, Password, Browser, OnlineAccounts, Preferences };
SignInRoute signInRoute(const Account &account, ErrorCode reason);

} // namespace malachi::accountwizard
