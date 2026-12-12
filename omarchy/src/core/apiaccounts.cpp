// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apiaccounts.h"

#include "core/jsondecode.h"

#include <QJsonArray>

namespace malachi {

namespace {

// Ends a fromJson: hands out the value, or the reader's problem.
template <typename T> bool finish(const JsonReader &reader, const T &value, T *out, QString *problem) {
    if (!reader.ok()) {
        if (problem)
            *problem = reader.problem();
        return false;
    }
    if (out)
        *out = value;
    return true;
}

// A nested object into an optional: absent stays empty.
template <typename T> void optionalNested(JsonReader &r, const char *key, std::optional<T> *out) {
    T v;
    if (r.nested(key, &v))
        *out = v;
}

void putIfSet(QJsonObject &o, const char *key, const QString &value) {
    if (!value.isEmpty())
        o.insert(QLatin1String(key), value);
}

QJsonArray toArray(const QStringList &list) {
    QJsonArray a;
    for (const QString &s : list)
        a.append(s);
    return a;
}

// Go's zero time on the wire ("0001-01-01T00:00:00Z") is no time.
QDateTime realTime(const QDateTime &t) {
    return t.isValid() && t.date().year() > 1 ? t : QDateTime();
}

QString rfc3339(const QDateTime &t) {
    return t.isValid() ? t.toUTC().toString(Qt::ISODate) : QStringLiteral("0001-01-01T00:00:00Z");
}

} // namespace

// --- blocks ----------------------------------------------------------------

QJsonObject ServerConfig::toJson() const {
    QJsonObject o{{QStringLiteral("host"), host},
                  {QStringLiteral("port"), port},
                  {QStringLiteral("security"), security},
                  {QStringLiteral("username"), username},
                  {QStringLiteral("authMethod"), authMethod}};
    putIfSet(o, "certificateSha256", certificateSha256);
    return o;
}

bool ServerConfig::fromJson(const QJsonValue &value, ServerConfig *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    ServerConfig v;
    v.host = r.string("host");
    v.port = r.integer("port");
    v.security = r.string("security");
    v.username = r.string("username");
    v.authMethod = r.string("authMethod");
    v.certificateSha256 = r.string("certificateSha256");
    return finish(r, v, out, problem);
}

QJsonObject OAuth2Config::toJson() const {
    QJsonObject o;
    putIfSet(o, "source", source);
    putIfSet(o, "goaAccountId", goaAccountId);
    o.insert(QStringLiteral("provider"), provider);
    putIfSet(o, "clientId", clientId);
    putIfSet(o, "tenantId", tenantId);
    putIfSet(o, "authUrl", authUrl);
    putIfSet(o, "tokenUrl", tokenUrl);
    if (!scopes.isEmpty())
        o.insert(QStringLiteral("scopes"), toArray(scopes));
    return o;
}

bool OAuth2Config::fromJson(const QJsonValue &value, OAuth2Config *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    OAuth2Config v;
    v.source = r.string("source");
    v.goaAccountId = r.string("goaAccountId");
    v.provider = r.string("provider");
    v.clientId = r.string("clientId");
    v.tenantId = r.string("tenantId");
    v.authUrl = r.string("authUrl");
    v.tokenUrl = r.string("tokenUrl");
    v.scopes = r.strings("scopes");
    return finish(r, v, out, problem);
}

QJsonObject GraphConfig::toJson() const {
    QJsonObject o = rest;
    o.insert(QStringLiteral("source"), source);
    putIfSet(o, "goaAccountId", goaAccountId);
    return o;
}

bool GraphConfig::fromJson(const QJsonValue &value, GraphConfig *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    GraphConfig v;
    v.source = r.string("source");
    v.goaAccountId = r.string("goaAccountId");
    v.rest = r.object();
    v.rest.remove(QStringLiteral("source"));
    v.rest.remove(QStringLiteral("goaAccountId"));
    return finish(r, v, out, problem);
}

// --- AccountInput ----------------------------------------------------------

AccountKind AccountInput::protocol() const {
    return kind.isEmpty() ? AccountKind::Imap : accountKindFromName(kind);
}

QJsonObject AccountInput::toJson() const {
    QJsonObject o = rest;
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("email"), email);
    putIfSet(o, "displayName", displayName);
    putIfSet(o, "kind", kind);
    if (imap)
        o.insert(QStringLiteral("imap"), imap->toJson());
    if (smtp)
        o.insert(QStringLiteral("smtp"), smtp->toJson());
    if (oauth2)
        o.insert(QStringLiteral("oauth2"), oauth2->toJson());
    if (graph)
        o.insert(QStringLiteral("graph"), graph->toJson());
    if (syncIntervalSeconds != 0)
        o.insert(QStringLiteral("syncIntervalSeconds"), syncIntervalSeconds);
    return o;
}

bool AccountInput::fromJson(const QJsonValue &value, AccountInput *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    AccountInput v;
    v.name = r.string("name");
    v.email = r.string("email");
    v.displayName = r.string("displayName");
    v.kind = r.string("kind");
    optionalNested(r, "imap", &v.imap);
    optionalNested(r, "smtp", &v.smtp);
    optionalNested(r, "oauth2", &v.oauth2);
    optionalNested(r, "graph", &v.graph);
    v.syncIntervalSeconds = r.integer("syncIntervalSeconds");
    v.rest = r.object();
    for (const char *known :
         {"name", "email", "displayName", "kind", "imap", "smtp", "oauth2", "graph", "syncIntervalSeconds"})
        v.rest.remove(QLatin1String(known));
    return finish(r, v, out, problem);
}

AccountInput AccountInput::fromConfig(const AccountConfig &config) {
    AccountInput v;
    if (fromJson(config.raw, &v))
        return v;
    // A block of a wrong shape: the members every kind has, and the rest
    // without what could not be read.
    v = AccountInput();
    v.name = config.name;
    v.email = config.email;
    v.displayName = config.displayName;
    v.kind = config.raw.value(QLatin1String("kind")).toString();
    v.syncIntervalSeconds = config.syncIntervalSeconds;
    const auto block = [&](const char *key, auto *out) {
        typename std::remove_pointer_t<decltype(out)>::value_type b;
        const QJsonValue raw = config.raw.value(QLatin1String(key));
        if (raw.isObject() && b.fromJson(raw, &b))
            *out = b;
    };
    block("imap", &v.imap);
    block("smtp", &v.smtp);
    block("oauth2", &v.oauth2);
    block("graph", &v.graph);
    v.rest = config.raw;
    for (const char *known :
         {"name", "email", "displayName", "kind", "imap", "smtp", "oauth2", "graph", "syncIntervalSeconds"})
        v.rest.remove(QLatin1String(known));
    return v;
}

QJsonObject Credentials::toJson() const {
    QJsonObject o;
    putIfSet(o, "password", password);
    putIfSet(o, "oauthSession", oauthSession);
    return o;
}

// --- params ----------------------------------------------------------------

QJsonObject accountAddParams(const AccountInput &config, const Credentials &credentials) {
    return QJsonObject{{QStringLiteral("config"), config.toJson()}, {QStringLiteral("credentials"), credentials.toJson()}};
}

QJsonObject accountUpdateParams(const QString &accountId, const AccountInput &config, const Credentials &credentials) {
    return QJsonObject{{QStringLiteral("accountId"), accountId},
                       {QStringLiteral("config"), config.toJson()},
                       {QStringLiteral("credentials"), credentials.toJson()}};
}

QJsonObject accountRemoveParams(const QString &accountId, bool deleteLocalData) {
    return QJsonObject{{QStringLiteral("accountId"), accountId}, {QStringLiteral("deleteLocalData"), deleteLocalData}};
}

QJsonObject accountSetEnabledParams(const QString &accountId, bool enabled) {
    return QJsonObject{{QStringLiteral("accountId"), accountId}, {QStringLiteral("enabled"), enabled}};
}

QJsonObject accountReorderParams(const QStringList &accountIds) {
    return QJsonObject{{QStringLiteral("accountIds"), toArray(accountIds)}};
}

QJsonObject accountDiscoverParams(const QString &email) {
    return QJsonObject{{QStringLiteral("email"), email}};
}

QJsonObject accountTestParams(const QString &accountId, const AccountInput &config, const Credentials &credentials) {
    QJsonObject o{{QStringLiteral("config"), config.toJson()}, {QStringLiteral("credentials"), credentials.toJson()}};
    putIfSet(o, "accountId", accountId);
    return o;
}

QJsonObject OAuthBrowserPage::toJson() const {
    QJsonObject o;
    putIfSet(o, "successTitle", successTitle);
    putIfSet(o, "successText", successText);
    putIfSet(o, "failureTitle", failureTitle);
    putIfSet(o, "failureText", failureText);
    return o;
}

QJsonObject accountOAuthStartParams(const AccountInput &config, const OAuthBrowserPage &page) {
    return QJsonObject{{QStringLiteral("config"), config.toJson()}, {QStringLiteral("browserPage"), page.toJson()}};
}

QJsonObject accountOAuthStartParams(const QString &accountId, const OAuthBrowserPage &page, bool calendar,
                                    bool contacts) {
    QJsonObject o{{QStringLiteral("accountId"), accountId}, {QStringLiteral("browserPage"), page.toJson()}};
    if (calendar)
        o.insert(QStringLiteral("calendar"), true);
    if (contacts)
        o.insert(QStringLiteral("contacts"), true);
    return o;
}

QJsonObject accountOAuthWaitParams(const QString &sessionId) {
    return QJsonObject{{QStringLiteral("sessionId"), sessionId}};
}

QJsonObject accountOAuthCancelParams(const QString &sessionId) {
    return QJsonObject{{QStringLiteral("sessionId"), sessionId}};
}

// --- results ---------------------------------------------------------------

bool AccountAddResult::fromJson(const QJsonValue &value, AccountAddResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    AccountAddResult v;
    v.accountId = r.string("accountId");
    return finish(r, v, out, problem);
}

bool AccountDiscoverResult::fromJson(const QJsonValue &value, AccountDiscoverResult *out, QString *problem,
                                     const QString &path) {
    JsonReader r(value, path);
    AccountDiscoverResult v;
    optionalNested(r, "config", &v.config);
    v.source = r.string("source");
    v.providerName = r.string("providerName");
    v.alternatives = r.list<AccountInput>("alternatives");
    return finish(r, v, out, problem);
}

bool LinkedAccount::fromJson(const QJsonValue &value, LinkedAccount *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    LinkedAccount v;
    v.provider = r.string("provider");
    v.email = r.string("email");
    v.name = r.string("name");
    v.goaAccountId = r.string("goaAccountId");
    v.configured = r.boolean("configured");
    v.attentionNeeded = r.boolean("attentionNeeded");
    optionalNested(r, "config", &v.config);
    return finish(r, v, out, problem);
}

bool AccountLinkedResult::fromJson(const QJsonValue &value, AccountLinkedResult *out, QString *problem,
                                   const QString &path) {
    JsonReader r(value, path);
    AccountLinkedResult v;
    v.accounts = r.list<LinkedAccount>("accounts");
    return finish(r, v, out, problem);
}

bool AccountOAuthStartResult::fromJson(const QJsonValue &value, AccountOAuthStartResult *out, QString *problem,
                                       const QString &path) {
    JsonReader r(value, path);
    AccountOAuthStartResult v;
    v.sessionId = r.string("sessionId");
    v.authUrl = r.string("authUrl");
    v.expiresAt = realTime(r.time("expiresAt"));
    return finish(r, v, out, problem);
}

bool AccountOAuthWaitResult::fromJson(const QJsonValue &value, AccountOAuthWaitResult *out, QString *problem,
                                      const QString &path) {
    JsonReader r(value, path);
    AccountOAuthWaitResult v;
    v.status = r.string("status");
    optionalNested(r, "config", &v.config);
    return finish(r, v, out, problem);
}

bool EndpointTestResult::fromJson(const QJsonValue &value, EndpointTestResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    EndpointTestResult v;
    v.ok = r.boolean("ok");
    const QJsonValue error = r.objectValue("error");
    if (!error.isUndefined()) {
        ApiError e;
        if (ApiError::fromJson(error, &e))
            v.error = e;
        else
            r.fail(QStringLiteral("error"), QStringLiteral("not an error object"));
    }
    v.capabilities = r.strings("capabilities");
    v.latencyMs = r.integer("latencyMs");
    return finish(r, v, out, problem);
}

bool AccountTestResult::fromJson(const QJsonValue &value, AccountTestResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    AccountTestResult v;
    optionalNested(r, "imap", &v.imap);
    optionalNested(r, "smtp", &v.smtp);
    optionalNested(r, "graph", &v.graph);
    return finish(r, v, out, problem);
}

// --- tlsError --------------------------------------------------------------

QJsonObject CertificateInfo::toJson() const {
    QJsonObject o{{QStringLiteral("sha256"), sha256}};
    putIfSet(o, "subject", subject);
    putIfSet(o, "issuer", issuer);
    if (!dnsNames.isEmpty())
        o.insert(QStringLiteral("dnsNames"), toArray(dnsNames));
    if (!ipAddresses.isEmpty())
        o.insert(QStringLiteral("ipAddresses"), toArray(ipAddresses));
    o.insert(QStringLiteral("notBefore"), rfc3339(notBefore));
    o.insert(QStringLiteral("notAfter"), rfc3339(notAfter));
    o.insert(QStringLiteral("selfSigned"), selfSigned);
    return o;
}

bool CertificateInfo::fromJson(const QJsonValue &value, CertificateInfo *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    CertificateInfo v;
    v.sha256 = r.string("sha256");
    v.subject = r.string("subject");
    v.issuer = r.string("issuer");
    v.dnsNames = r.strings("dnsNames");
    v.ipAddresses = r.strings("ipAddresses");
    v.notBefore = realTime(r.time("notBefore"));
    v.notAfter = realTime(r.time("notAfter"));
    v.selfSigned = r.boolean("selfSigned");
    return finish(r, v, out, problem);
}

QJsonObject TLSErrorData::toJson() const {
    QJsonObject o{{QStringLiteral("reason"), reason}};
    if (certificate)
        o.insert(QStringLiteral("certificate"), certificate->toJson());
    putIfSet(o, "expectedSha256", expectedSha256);
    return o;
}

bool TLSErrorData::fromJson(const QJsonValue &value, TLSErrorData *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    TLSErrorData v;
    v.reason = r.string("reason");
    optionalNested(r, "certificate", &v.certificate);
    v.expectedSha256 = r.string("expectedSha256");
    return finish(r, v, out, problem);
}

bool tlsErrorDataOf(const ApiError &error, TLSErrorData *out) {
    if (error.code != ErrorCode::TLSError || !error.data.isObject())
        return false;
    TLSErrorData d;
    if (!TLSErrorData::fromJson(error.data, &d) || d.reason.isEmpty())
        return false;
    if (out)
        *out = d;
    return true;
}

bool normalizeCertificateSha256(const QString &text, QString *out) {
    QString hex;
    hex.reserve(64);
    for (const QChar ch : text) {
        const char16_t c = ch.unicode();
        if (c == u':' || c == u' ')
            continue;
        if ((c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'))
            hex.append(ch);
        else if (c >= u'A' && c <= u'F')
            hex.append(QChar(char16_t(c + (u'a' - u'A'))));
        else
            return false;
    }
    if (hex.size() != 64)
        return false;
    if (out)
        *out = hex;
    return true;
}

} // namespace malachi
