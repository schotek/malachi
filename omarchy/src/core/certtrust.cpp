// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/certtrust.h"

#include <QSet>

namespace malachi::certtrust {

namespace {

// Go's strings.TrimSpace.
QString trimSpace(const QString &s) {
    qsizetype b = 0, e = s.size();
    while (b < e && s.at(b).isSpace())
        ++b;
    while (e > b && s.at(e - 1).isSpace())
        --e;
    return s.mid(b, e - b);
}

bool dropped(uint p) {
    if (p == 0xFFFD || (p >= 0xD800 && p <= 0xDFFF))
        return true;
    switch (QChar::category(char32_t(p))) {
    case QChar::Other_Control:
    case QChar::Other_Format:
    case QChar::Separator_Line:
    case QChar::Separator_Paragraph:
        return true;
    default:
        return false;
    }
}

QStringList cleanList(const QStringList &list) {
    QStringList out;
    for (const QString &item : list) {
        if (out.size() == MaxListItems)
            break;
        const QString s = cleanText(item);
        if (!s.isEmpty())
            out.append(s);
    }
    return out;
}

std::optional<CertificateInfo> cleanCertificate(const std::optional<CertificateInfo> &c) {
    if (!c)
        return std::nullopt;
    QString sum;
    if (!normalizeCertificateSha256(c->sha256, &sum))
        return std::nullopt;
    CertificateInfo out;
    out.sha256 = sum;
    out.subject = cleanText(c->subject);
    out.issuer = cleanText(c->issuer);
    out.dnsNames = cleanList(c->dnsNames);
    out.ipAddresses = cleanList(c->ipAddresses);
    out.notBefore = c->notBefore;
    out.notAfter = c->notAfter;
    out.selfSigned = c->selfSigned;
    return out;
}

} // namespace

Category categoryOf(const QString &reason) {
    const QString r = normalizeReason(reason);
    if (r == QLatin1String(tlsreason::Handshake) || r == QLatin1String(tlsreason::StartTlsUnavailable) ||
        r == QLatin1String(tlsreason::Required))
        return Category::Connection;
    if (r == QLatin1String(tlsreason::PinMismatch))
        return Category::Changed;
    return Category::Certificate;
}

QString normalizeReason(const QString &reason) {
    for (const char *known : {tlsreason::Untrusted, tlsreason::HostnameMismatch, tlsreason::Expired,
                              tlsreason::NotYetValid, tlsreason::Invalid, tlsreason::Other, tlsreason::Handshake,
                              tlsreason::StartTlsUnavailable, tlsreason::Required, tlsreason::PinMismatch}) {
        if (reason == QLatin1String(known))
            return reason;
    }
    return QString::fromLatin1(tlsreason::Other);
}

bool details(const ApiError &error, Problem *out) {
    TLSErrorData d;
    if (!tlsErrorDataOf(error, &d) || d.reason.isEmpty())
        return false;
    Problem p;
    p.reason = normalizeReason(d.reason);
    p.cert = cleanCertificate(d.certificate);
    QString expected;
    if (normalizeCertificateSha256(d.expectedSha256, &expected))
        p.expected = expected;
    if (out)
        *out = p;
    return true;
}

bool details(const std::optional<ApiError> &error, Problem *out) {
    return error && details(*error, out);
}

QString cleanText(const QString &s) {
    QString kept;
    kept.reserve(s.size());
    for (uint p : s.toUcs4()) {
        if (!dropped(p))
            kept.append(QString::fromUcs4(reinterpret_cast<const char32_t *>(&p), 1));
    }
    const QString out = trimSpace(kept);
    const QByteArray utf8 = out.toUtf8();
    if (utf8.size() <= MaxTextBytes)
        return out;
    qsizetype cut = MaxTextBytes;
    // Back to the start of a character: continuation bytes are 10xxxxxx.
    while (cut > 0 && (uchar(utf8.at(cut)) & 0xC0) == 0x80)
        --cut;
    return trimSpace(QString::fromUtf8(utf8.left(cut)));
}

QString formatFingerprint(const QString &hex) {
    QString sum;
    if (!normalizeCertificateSha256(hex, &sum))
        return QString();
    sum = sum.toUpper();
    QString out;
    for (int i = 0; i < sum.size(); i += 4) {
        if (i > 0)
            out.append(QLatin1Char(' '));
        out.append(sum.mid(i, 4));
    }
    return out;
}

bool pinnable(const ServerConfig &server) {
    return (server.security == QLatin1String(security::Tls) || server.security == QLatin1String(security::StartTls)) &&
           server.authMethod == QLatin1String(authmethod::Password);
}

bool trustable(const std::optional<EndpointTestResult> &result, const ServerConfig &server, Problem *out) {
    if (out)
        *out = Problem();
    if (!result || result->ok || !result->error)
        return false;
    Problem p;
    if (!details(*result->error, &p) || !p.cert || categoryOf(p) == Category::Connection || !pinnable(server))
        return false;
    QString pinned;
    if (normalizeCertificateSha256(server.certificateSha256, &pinned) && pinned == p.cert->sha256)
        return false;
    if (out)
        *out = p;
    return true;
}

bool sameCertificate(const std::optional<CertificateInfo> &a, const std::optional<CertificateInfo> &b) {
    if (!a || !b)
        return false;
    QString x, y;
    return normalizeCertificateSha256(a->sha256, &x) && normalizeCertificateSha256(b->sha256, &y) && x == y;
}

bool fromSyncState(const SyncState &state, Problem *out) {
    if (out)
        *out = Problem();
    if (state.status != SyncStatus::Offline && state.status != SyncStatus::Error)
        return false;
    Problem p;
    if (!details(state.error, &p) || categoryOf(p) == Category::Connection)
        return false;
    if (out)
        *out = p;
    return true;
}

QString keepPin(const ServerConfig &old, const ServerConfig &cur) {
    QString pin;
    if (!normalizeCertificateSha256(old.certificateSha256, &pin) || !pinnable(cur) || old.port != cur.port ||
        trimSpace(old.host).compare(trimSpace(cur.host), Qt::CaseInsensitive) != 0)
        return QString();
    return pin;
}

QString serverName(const ServerConfig &server) {
    const QString host = trimSpace(server.host);
    if (host.contains(QLatin1Char(':')))
        return QStringLiteral("[%1]:%2").arg(host).arg(server.port);
    return QStringLiteral("%1:%2").arg(host).arg(server.port);
}

QString issuedTo(const CertificateInfo &cert) {
    QStringList lines;
    const QString subject = cleanText(cert.subject);
    if (!subject.isEmpty())
        lines.append(subject);
    QStringList names;
    QSet<QString> seen{subject.toLower()};
    for (const QString &n : cleanList(cert.dnsNames) + cleanList(cert.ipAddresses)) {
        const QString key = n.toLower();
        if (seen.contains(key))
            continue;
        seen.insert(key);
        names.append(n);
    }
    if (!names.isEmpty())
        lines.append(names.join(QStringLiteral(", ")));
    return lines.join(QLatin1Char('\n'));
}

} // namespace malachi::certtrust
