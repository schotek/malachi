// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/endpointerror.h"

#include "core/certtrust.h"

namespace malachi {

QString endpointErrorText(const std::optional<ApiError> &error, const Catalog &catalog) {
    if (!error)
        return catalog.t(QStringLiteral("Failed"));
    switch (error->code) {
    case ErrorCode::AuthFailed:
        return catalog.t(QStringLiteral("The server rejected the user name or password"));
    case ErrorCode::NetworkError:
        return catalog.t(QStringLiteral("The server could not be reached"));
    case ErrorCode::ServerError:
        return catalog.t(QStringLiteral("The server returned an error"));
    case ErrorCode::TLSError: {
        const QString text = tlsReasonText(*error, catalog);
        if (!text.isEmpty())
            return text;
        return catalog.t(QStringLiteral("The secure connection could not be established"));
    }
    case ErrorCode::ServerTimeout:
        return catalog.t(QStringLiteral("The server did not respond in time"));
    case ErrorCode::NotImplemented:
        return catalog.t(QStringLiteral("Not supported yet"));
    case ErrorCode::AuthRequired:
        return catalog.t(QStringLiteral("Sign in to this account again"));
    case ErrorCode::Unavailable:
        return catalog.t(QStringLiteral("The sign-in service is not available"));
    case ErrorCode::KeyringError:
        return catalog.t(QStringLiteral("The system keyring is unavailable"));
    case ErrorCode::Offline:
        return catalog.t(QStringLiteral("No network connection"));
    case ErrorCode::InvalidArgument:
        return catalog.t(QStringLiteral("Rejected: %s"), {error->message});
    default:
        break;
    }
    return catalog.t(QStringLiteral("Failed: %s"), {error->message});
}

QString tlsReasonText(const ApiError &error, const Catalog &catalog) {
    certtrust::Problem p;
    if (!certtrust::details(error, &p))
        return QString();
    const QString &r = p.reason;
    const auto is = [&](const char *reason) { return r == QLatin1String(reason); };
    if (is(tlsreason::Untrusted))
        return catalog.t(QStringLiteral("The server's certificate is not from a trusted authority"));
    if (is(tlsreason::HostnameMismatch))
        return catalog.t(QStringLiteral("The server's certificate is for another name"));
    if (is(tlsreason::Expired))
        return catalog.t(QStringLiteral("The server's certificate has expired"));
    if (is(tlsreason::NotYetValid))
        return catalog.t(QStringLiteral("The server's certificate is not valid yet"));
    if (is(tlsreason::Invalid))
        return catalog.t(QStringLiteral("The server's certificate is not valid"));
    if (is(tlsreason::PinMismatch))
        return catalog.t(QStringLiteral("The server presented a different certificate than the one you trust"));
    if (is(tlsreason::StartTlsUnavailable))
        return catalog.t(QStringLiteral("The server does not offer STARTTLS"));
    if (is(tlsreason::Required))
        return catalog.t(QStringLiteral("The server requires TLS before signing in"));
    if (is(tlsreason::Handshake))
        return QString();
    return catalog.t(QStringLiteral("The system does not accept the server's certificate"));
}

} // namespace malachi
