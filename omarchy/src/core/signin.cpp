// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/signin.h"

#include <QStringView>
#include <QUrl>

namespace malachi::signin {

namespace {

// maxAddressLen bounds data.signedInAs (RFC 5321 path limit), in bytes.
constexpr int MaxAddressLen = 254;

bool isPasswordAccount(const AccountInput &c) {
    return kindOf(c) == Kind::Password && c.protocol() == AccountKind::Imap && c.imap &&
           c.imap->authMethod == QLatin1String(authmethod::Password) && c.smtp &&
           c.smtp->authMethod == QLatin1String(authmethod::Password);
}

template <typename Match>
std::optional<AccountInput> firstAlternative(const QList<AccountInput> &alternatives, Match match) {
    for (const AccountInput &c : alternatives) {
        if (match(c))
            return c;
    }
    return std::nullopt;
}

bool isSignInCode(ErrorCode code) {
    return code == ErrorCode::AuthFailed || code == ErrorCode::AuthRequired;
}

// A control or format character, invalid UTF-8 (U+FFFD after decoding)
// or half a surrogate pair: nothing an address shown to the user may hold.
bool hasHiddenCharacter(const QString &s) {
    const QList<uint> points = s.toUcs4();
    for (uint p : points) {
        if (p == 0xFFFD || (p >= 0xD800 && p <= 0xDFFF))
            return true;
        const QChar::Category cat = QChar::category(char32_t(p));
        if (cat == QChar::Other_Control || cat == QChar::Other_Format)
            return true;
    }
    return false;
}

// Go's strings.TrimSpace: Unicode white space at both ends.
QString trimSpace(const QString &s) {
    qsizetype b = 0, e = s.size();
    while (b < e && s.at(b).isSpace())
        ++b;
    while (e > b && s.at(e - 1).isSpace())
        --e;
    return s.mid(b, e - b);
}

} // namespace

Kind kindOf(const AccountInput &config) {
    if (config.protocol() == AccountKind::Graph) {
        if (config.graph && config.graph->source == QLatin1String(tokensource::Goa))
            return Kind::Goa;
        return Kind::OAuth;
    }
    if (config.oauth2) {
        if (config.oauth2->source == QLatin1String(tokensource::Goa))
            return Kind::Goa;
        return Kind::OAuth;
    }
    return Kind::Password;
}

Kind kindOf(const AccountConfig &config) {
    return kindOf(AccountInput::fromConfig(config));
}

QString provider(const AccountInput &config) {
    if (config.protocol() == AccountKind::Graph)
        return QString::fromLatin1(ProviderMicrosoft365);
    if (config.oauth2) {
        if (config.oauth2->provider == QLatin1String(oauth2provider::Google))
            return QString::fromLatin1(ProviderGoogle);
        if (config.oauth2->provider == QLatin1String(oauth2provider::Office365))
            return QString::fromLatin1(ProviderMicrosoft365);
    }
    return QString();
}

QString provider(const AccountConfig &config) {
    return provider(AccountInput::fromConfig(config));
}

QString providerName(const QString &provider) {
    if (provider == QLatin1String(ProviderMicrosoft365))
        return QStringLiteral("Microsoft 365");
    if (provider == QLatin1String(ProviderGoogle))
        return QStringLiteral("Google");
    return QString();
}

QString goaAccountId(const AccountInput &config) {
    if (config.graph && config.graph->source == QLatin1String(tokensource::Goa))
        return config.graph->goaAccountId;
    if (config.oauth2 && config.oauth2->source == QLatin1String(tokensource::Goa))
        return config.oauth2->goaAccountId;
    return QString();
}

bool needsBrowserSignIn(const Account &account) {
    return account.state.status == SyncStatus::AuthRequired && kindOf(account.config) == Kind::OAuth;
}

Discovery classifyDiscovery(const AccountDiscoverResult &result, const CallError &error) {
    if (error.kind != CallError::Kind::None || !result.config)
        return Discovery();
    const AccountInput &cfg = *result.config;
    Discovery d;
    d.config = cfg;
    d.provider = provider(cfg);
    switch (kindOf(cfg)) {
    case Kind::Goa:
        if (!goaAccountId(cfg).isEmpty()) {
            d.path = Path::Goa;
            return d;
        }
        d.path = Path::GoaHint;
        d.oauthAlt =
            firstAlternative(result.alternatives, [](const AccountInput &c) { return kindOf(c) == Kind::OAuth; });
        d.passwordAlt = firstAlternative(result.alternatives, isPasswordAccount);
        break;
    case Kind::OAuth:
        d.path = Path::OAuth;
        d.passwordAlt = firstAlternative(result.alternatives, isPasswordAccount);
        break;
    case Kind::Password:
        d.path = Path::Password;
        break;
    }
    return d;
}

QString signedInAsOf(const ApiError &error) {
    if (!error.data.isObject())
        return QString();
    const QJsonValue v = error.data.toObject().value(QLatin1String("signedInAs"));
    if (!v.isString())
        return QString();
    const QString s = trimSpace(v.toString());
    if (s.isEmpty() || s.toUtf8().size() > MaxAddressLen || hasHiddenCharacter(s))
        return QString();
    return s;
}

Failure classifyFailure(const CallError &error, QString *signedInAs) {
    if (signedInAs)
        signedInAs->clear();
    if (error.kind == CallError::Kind::Timeout)
        return Failure::Timeout;
    if (error.kind != CallError::Kind::Daemon)
        return Failure::Other;
    switch (error.error.code) {
    case ErrorCode::Cancelled:
        return Failure::Cancelled;
    case ErrorCode::AuthFailed:
        return Failure::Refused;
    case ErrorCode::ServerTimeout:
        return Failure::Timeout;
    case ErrorCode::InvalidArgument: {
        const QString who = signedInAsOf(error.error);
        if (!who.isEmpty()) {
            if (signedInAs)
                *signedInAs = who;
            return Failure::WrongAccount;
        }
        break;
    }
    default:
        break;
    }
    return Failure::Other;
}

bool isClientMissing(const CallError &error) {
    return error.kind == CallError::Kind::Daemon && error.error.code == ErrorCode::OAuthClientMissing;
}

bool testNeedsSignIn(const AccountTestResult &result, const CallError &error) {
    if (error.kind == CallError::Kind::Daemon)
        return isSignInCode(error.error.code);
    for (const auto *r : {&result.imap, &result.smtp, &result.graph}) {
        if (*r && (*r)->error && isSignInCode((*r)->error->code))
            return true;
    }
    return false;
}

bool browserUrl(const QString &url) {
    // As Go's url.Parse reads it: a scheme, then "//" and an authority
    // (anything else is opaque or has no host), no user information.
    const qsizetype colon = url.indexOf(QLatin1Char(':'));
    if (colon <= 0 || url.mid(0, colon).compare(QLatin1String("https"), Qt::CaseInsensitive) != 0)
        return false;
    const QStringView rest = QStringView(url).mid(colon + 1);
    if (!rest.startsWith(QLatin1String("//")))
        return false;
    QStringView authority = rest.mid(2);
    for (qsizetype i = 0; i < authority.size(); ++i) {
        const QChar c = authority.at(i);
        if (c == QLatin1Char('/') || c == QLatin1Char('?') || c == QLatin1Char('#')) {
            authority = authority.left(i);
            break;
        }
    }
    if (authority.isEmpty() || authority.contains(QLatin1Char('@')))
        return false;
    const QUrl parsed(url, QUrl::StrictMode);
    return parsed.isValid() && !parsed.host().isEmpty() && parsed.userInfo().isEmpty();
}

} // namespace malachi::signin
