// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types of accounts and credentials, transcribed from docs/api.md
// §4.1 (and §2 for the details of a tlsError) and checked against
// backend/pkg/api/types.go and tls.go. core/apitypes.h has what
// account.list returns (Account, AccountConfig with the members every kind
// has, AccountListResult); this file adds
//
//   - the blocks of a mail account's configuration (ServerConfig,
//     OAuth2Config, GraphConfig) and AccountInput, the configuration a
//     client sends (api.AccountConfig as a value that can be changed and
//     written), read from an AccountConfig or from JSON;
//   - Credentials and the params of account.add, update, remove,
//     setEnabled, reorder, discover, test, linked, oauthStart, oauthWait
//     and oauthCancel;
//   - their results;
//   - CertificateInfo and TLSErrorData, the data of a tlsError.
//
// The enumerations of these blocks (security, authMethod, the sources and
// providers, the reasons of a tlsError) stay strings, with their known
// values as constants: an unknown one is kept and written back as it came.
// Every string here is the daemon's or a server's: a window shows it as
// plain text only.
#pragma once

#include "core/apierror.h"
#include "core/apitypes.h"

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {

// api.Security.
namespace security {
inline constexpr char Tls[] = "tls";           // implicit TLS (993 / 465)
inline constexpr char StartTls[] = "starttls"; // upgrade on a plain port (143 / 587)
inline constexpr char None[] = "none";         // plaintext
} // namespace security

// api.AuthMethod.
namespace authmethod {
inline constexpr char Password[] = "password";
inline constexpr char OAuth2[] = "oauth2";
} // namespace authmethod

// api.OAuth2Source and api.GraphSource (the same two values).
namespace tokensource {
inline constexpr char Goa[] = "goa";       // GNOME Online Accounts holds the sign-in
inline constexpr char Daemon[] = "daemon"; // the daemon's own sign-in in the browser
} // namespace tokensource

// The OAuth2 providers of api.OAuth2Config.Provider.
namespace oauth2provider {
inline constexpr char Google[] = "google";
inline constexpr char Office365[] = "office365";
inline constexpr char Custom[] = "custom";
} // namespace oauth2provider

// api.DiscoverSource.
namespace discoversource {
inline constexpr char Goa[] = "goa";
inline constexpr char Ispdb[] = "ispdb";
inline constexpr char Autoconfig[] = "autoconfig";
inline constexpr char Srv[] = "srv";
inline constexpr char Provider[] = "provider";
inline constexpr char Guess[] = "guess";
inline constexpr char None[] = "none";
} // namespace discoversource

// api.OAuthSessionStatus.
namespace oauthsession {
inline constexpr char Pending[] = "pending";
inline constexpr char Complete[] = "complete";
} // namespace oauthsession

// api.TLSErrorReason.
namespace tlsreason {
inline constexpr char Untrusted[] = "untrusted";
inline constexpr char HostnameMismatch[] = "hostnameMismatch";
inline constexpr char Expired[] = "expired";
inline constexpr char NotYetValid[] = "notYetValid";
inline constexpr char Invalid[] = "invalid";
inline constexpr char Other[] = "other";
inline constexpr char Handshake[] = "handshake";
inline constexpr char StartTlsUnavailable[] = "starttlsUnavailable";
inline constexpr char Required[] = "tlsRequired";
inline constexpr char PinMismatch[] = "pinMismatch";
} // namespace tlsreason

// api.ServerConfig: one endpoint (IMAP or SMTP).
struct ServerConfig {
    QString host;
    int port = 0;
    QString security;
    QString username;
    QString authMethod;
    // 64 lowercase hex digits of the SHA-256 of the pinned certificate;
    // empty when the endpoint pins none.
    QString certificateSha256;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, ServerConfig *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const ServerConfig &o) const {
        return host == o.host && port == o.port && security == o.security && username == o.username &&
               authMethod == o.authMethod && certificateSha256 == o.certificateSha256;
    }
};

// api.OAuth2Config.
struct OAuth2Config {
    QString source;
    QString goaAccountId;
    QString provider;
    QString clientId;
    QString tenantId;
    QString authUrl;
    QString tokenUrl;
    QStringList scopes;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, OAuth2Config *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const OAuth2Config &o) const {
        return source == o.source && goaAccountId == o.goaAccountId && provider == o.provider &&
               clientId == o.clientId && tenantId == o.tenantId && authUrl == o.authUrl && tokenUrl == o.tokenUrl &&
               scopes == o.scopes;
    }
};

// api.GraphConfig. The contacts part is not typed: it stays in `rest` with
// whatever else the block carries, and is written back.
struct GraphConfig {
    QString source;
    QString goaAccountId;
    QJsonObject rest;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, GraphConfig *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const GraphConfig &o) const {
        return source == o.source && goaAccountId == o.goaAccountId && rest == o.rest;
    }
};

// api.AccountConfig as a client builds and sends it. The blocks of a mail
// account are typed; every other member (jira, caldav, eway, ai, calendar,
// and what this client does not know) stays in `rest` as sent, so that an
// account read from the daemon and written back loses nothing.
struct AccountInput {
    QString name;
    QString email;
    QString displayName;
    QString kind; // as on the wire; empty is "imap"
    std::optional<ServerConfig> imap;
    std::optional<ServerConfig> smtp;
    std::optional<OAuth2Config> oauth2;
    std::optional<GraphConfig> graph;
    int syncIntervalSeconds = 0;
    QJsonObject rest;

    // api.AccountConfig.Protocol: the kind with the empty default resolved.
    AccountKind protocol() const;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, AccountInput *out, QString *problem = nullptr,
                         const QString &path = QString());
    // The configuration of an account of account.list. A block that
    // cannot be read is left out (the account itself was read already).
    static AccountInput fromConfig(const AccountConfig &config);

    bool operator==(const AccountInput &o) const {
        return name == o.name && email == o.email && displayName == o.displayName && protocol() == o.protocol() &&
               (protocol() != AccountKind::Unknown || kind == o.kind) && imap == o.imap && smtp == o.smtp &&
               oauth2 == o.oauth2 && graph == o.graph && syncIntervalSeconds == o.syncIntervalSeconds &&
               rest == o.rest;
    }
    bool operator!=(const AccountInput &o) const { return !(*this == o); }
};

// api.Credentials: the secrets of account.add, account.update and
// account.test. Never logged, never kept longer than the call.
struct Credentials {
    QString password;
    QString oauthSession;

    QJsonObject toJson() const;
};

// --- params ----------------------------------------------------------------

QJsonObject accountAddParams(const AccountInput &config, const Credentials &credentials);
QJsonObject accountUpdateParams(const QString &accountId, const AccountInput &config, const Credentials &credentials);
QJsonObject accountRemoveParams(const QString &accountId, bool deleteLocalData);
QJsonObject accountSetEnabledParams(const QString &accountId, bool enabled);
QJsonObject accountReorderParams(const QStringList &accountIds);
QJsonObject accountDiscoverParams(const QString &email);
// accountId empty = a new account. With an id and no credentials the
// daemon tests with the stored password or sign-in.
QJsonObject accountTestParams(const QString &accountId, const AccountInput &config, const Credentials &credentials);

// api.OAuthBrowserPage: the texts of the page the browser shows once the
// provider has sent it back to the daemon; plain text, at most 200
// characters each.
struct OAuthBrowserPage {
    QString successTitle;
    QString successText;
    QString failureTitle;
    QString failureText;

    QJsonObject toJson() const;
};

// account.oauthStart for a new account (config) ...
QJsonObject accountOAuthStartParams(const AccountInput &config, const OAuthBrowserPage &page);
// ... and to sign an existing account in again; calendar also asks for the
// calendar scopes (a sign-in made for the Calendar), contacts for the
// contacts' (Allow… of the Contacts window's consent banner, GTK
// contacts_consent.go).
QJsonObject accountOAuthStartParams(const QString &accountId, const OAuthBrowserPage &page, bool calendar = false,
                                    bool contacts = false);
QJsonObject accountOAuthWaitParams(const QString &sessionId);
QJsonObject accountOAuthCancelParams(const QString &sessionId);

// --- results ---------------------------------------------------------------

struct AccountAddResult {
    QString accountId;

    static bool fromJson(const QJsonValue &value, AccountAddResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of account.discover: a suggestion only.
struct AccountDiscoverResult {
    std::optional<AccountInput> config;
    QString source;
    QString providerName; // display-only, untrusted text
    QList<AccountInput> alternatives;

    static bool fromJson(const QJsonValue &value, AccountDiscoverResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.LinkedAccount: an account another desktop service is signed in to.
struct LinkedAccount {
    QString provider; // "microsoft365" | "google"
    QString email;
    QString name; // untrusted text
    QString goaAccountId;
    bool configured = false;
    bool attentionNeeded = false;
    std::optional<AccountInput> config;

    static bool fromJson(const QJsonValue &value, LinkedAccount *out, QString *problem = nullptr,
                         const QString &path = QString());
};

struct AccountLinkedResult {
    QList<LinkedAccount> accounts;

    static bool fromJson(const QJsonValue &value, AccountLinkedResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

struct AccountOAuthStartResult {
    QString sessionId;
    QString authUrl;
    QDateTime expiresAt;

    static bool fromJson(const QJsonValue &value, AccountOAuthStartResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

struct AccountOAuthWaitResult {
    QString status; // oauthsession::Pending or Complete
    std::optional<AccountInput> config;

    static bool fromJson(const QJsonValue &value, AccountOAuthWaitResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.EndpointTestResult. The capabilities are the server's and are
// hostile data: read, never shown.
struct EndpointTestResult {
    bool ok = false;
    std::optional<ApiError> error;
    QStringList capabilities;
    int latencyMs = 0;

    static bool fromJson(const QJsonValue &value, EndpointTestResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.AccountTestResult: the endpoints of a mail account; the entries of
// the other kinds (jira, caldav, eway, ai) are not read here.
struct AccountTestResult {
    std::optional<EndpointTestResult> imap;
    std::optional<EndpointTestResult> smtp;
    std::optional<EndpointTestResult> graph;

    static bool fromJson(const QJsonValue &value, AccountTestResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- tlsError --------------------------------------------------------------

// api.CertificateInfo: the server's leaf certificate. Every string is
// untrusted text from the server. A time the daemon left at its zero
// value is an invalid QDateTime.
struct CertificateInfo {
    QString sha256;
    QString subject;
    QString issuer;
    QStringList dnsNames;
    QStringList ipAddresses;
    QDateTime notBefore;
    QDateTime notAfter;
    bool selfSigned = false;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, CertificateInfo *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const CertificateInfo &o) const {
        return sha256 == o.sha256 && subject == o.subject && issuer == o.issuer && dnsNames == o.dnsNames &&
               ipAddresses == o.ipAddresses && notBefore == o.notBefore && notAfter == o.notAfter &&
               selfSigned == o.selfSigned;
    }
};

// api.TLSErrorData: Error.data of a tlsError of an IMAP or SMTP endpoint.
struct TLSErrorData {
    QString reason;
    std::optional<CertificateInfo> certificate;
    QString expectedSha256;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, TLSErrorData *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.TLSErrorDataOf: the TLS details of an error. False when it is not a
// tlsError, carries no data, the data cannot be read (a member of a wrong
// type anywhere in it) or names no reason.
bool tlsErrorDataOf(const ApiError &error, TLSErrorData *out);

// api.NormalizeCertificateSHA256: a SHA-256 fingerprint as 64 hex digits,
// optionally separated by colons or spaces and in any case, as 64 lowercase
// hex digits. False for anything else.
bool normalizeCertificateSha256(const QString &text, QString *out = nullptr);

} // namespace malachi
