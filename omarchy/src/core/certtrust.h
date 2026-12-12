// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/certtrust/certtrust.go.
//
// What the UI shows and offers when an IMAP or SMTP server's certificate
// is refused: the details of a tlsError (docs/api.md §2, TLSErrorData),
// whether the account assistant may offer to trust the certificate by
// pinning its SHA-256 fingerprint (ServerConfig.certificateSha256), when a
// pin survives an edit of the server settings, and which account states
// are certificate problems. No user-facing text.
#pragma once

#include "core/apiaccounts.h"

#include <optional>

namespace malachi::certtrust {

// The caps of CertificateInfo (docs/api.md §2), enforced again here
// because the text is the server's.
inline constexpr int MaxTextBytes = 128;
inline constexpr int MaxListItems = 8;

// A cleaned tlsError: why the connection failed, the server's certificate
// when it presented a usable one, and for pinMismatch the pinned
// fingerprint ("" when absent). `reason` is one of tlsreason; an unknown one
// is tlsreason::Other. Every string of `cert` is plain text without control
// or format characters; sha256 and `expected` are 64 lowercase hex digits.
struct Problem {
    QString reason;
    std::optional<CertificateInfo> cert;
    QString expected;

    bool operator==(const Problem &o) const {
        return reason == o.reason && cert == o.cert && expected == o.expected;
    }
};

// What the user can do about a reason.
enum class Category {
    Connection,  // no certificate was judged: nothing to trust, the account is offline
    Certificate, // the server's certificate was refused (any reason not known too)
    Changed,     // the endpoint pins a certificate and the server presented another
};

Category categoryOf(const QString &reason);
inline Category categoryOf(const Problem &p) { return categoryOf(p.reason); }

// `reason` when it is a reason of docs/api.md §2, tlsreason::Other for
// anything else (the empty reason included).
QString normalizeReason(const QString &reason);

// The TLS details of an error. False when it is not a tlsError or carries
// no details. The reason is normalised, every certificate string cleaned
// and capped, the lists capped; a certificate whose fingerprint is not 64
// hex digits is dropped whole, an invalid expected fingerprint becomes "".
bool details(const ApiError &error, Problem *out);
bool details(const std::optional<ApiError> &error, Problem *out);

// Drops U+FFFD (invalid UTF-8), control characters, format characters and
// the line and paragraph separators, trims space and caps the result at
// MaxTextBytes of UTF-8 on a character boundary, trimming again after the
// cut (exposed for the tests).
QString cleanText(const QString &s);

// "AB12 CD34 …": 16 groups of 4 upper-case hex digits; "" when `hex` is
// not a fingerprint.
QString formatFingerprint(const QString &hex);

// An endpoint that may pin a certificate: TLS or STARTTLS, with a password.
bool pinnable(const ServerConfig &server);

// Whether the assistant offers to trust the certificate of an endpoint
// that failed the connection test with configuration `server`.
bool trustable(const std::optional<EndpointTestResult> &result, const ServerConfig &server, Problem *out);

// Two certificates with the same valid fingerprint.
bool sameCertificate(const std::optional<CertificateInfo> &a, const std::optional<CertificateInfo> &b);

// An account whose last connection attempt failed on its server's
// certificate: offline or error with a tlsError not of Category Connection.
bool fromSyncState(const SyncState &state, Problem *out);

// The pin an endpoint keeps after its settings changed from `old` to `cur`:
// old's pin (normalised) while the host (trimmed, case-insensitive) and
// the port are the same and `cur` is still pinnable; "" otherwise.
QString keepPin(const ServerConfig &old, const ServerConfig &cur);

// "host:port", an IPv6 literal in brackets.
QString serverName(const ServerConfig &server);

// "Issued to": the subject on the first line, then the DNS names and IP
// addresses without duplicates and without the subject (ignoring case),
// joined by ", " on the second line.
QString issuedTo(const CertificateInfo &cert);

} // namespace malachi::certtrust
