// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/jira.go (the parts listed in jiratexts.h) and
// of ReplyLabel and CommentQueued of ui/internal/jira/compose.go.

#include "core/jiratexts.h"

#include "core/apijira.h"

#include <QHostAddress>
#include <QUrl>

namespace malachi {
namespace jira {

namespace {

// --- net/url as Go reads a URL ---------------------------------------------
//
// IsIssueURL decides on what Go's url.Parse makes of the text; QUrl reads
// some texts otherwise (it normalises, it takes a host Go refuses). This
// is the part of net/url that decides: the scheme, opaque or not, user
// info, the host with its port, and the escapes that make Parse fail.

enum class Escape { Host, Zone, Path, Fragment };

bool isHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int unhex(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return c - 'A' + 10;
}

bool isAlnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// url.shouldEscape for the host and the zone of an IPv6 literal.
bool hostShouldEscape(char c) {
    if (isAlnum(c))
        return false;
    switch (c) {
    case '!': case '$': case '&': case '\'': case '(': case ')': case '*': case '+': case ',': case ';':
    case '=': case ':': case '[': case ']': case '<': case '>': case '"':
    case '-': case '_': case '.': case '~':
        return false;
    default:
        return true;
    }
}

// url.unescape: false where Parse fails (a '%' without two hex digits; in
// a host, an escaped ASCII byte other than %25 or an ASCII character that
// must be escaped).
bool unescape(const QByteArray &s, Escape mode, QByteArray *out) {
    QByteArray t;
    for (qsizetype i = 0; i < s.size();) {
        const char c = s.at(i);
        if (c == '%') {
            if (i + 2 >= s.size() || !isHex(s.at(i + 1)) || !isHex(s.at(i + 2)))
                return false;
            if (mode == Escape::Host && unhex(s.at(i + 1)) < 8 && s.mid(i, 3) != "%25")
                return false;
            t.append(char(unhex(s.at(i + 1)) << 4 | unhex(s.at(i + 2))));
            i += 3;
            continue;
        }
        if ((mode == Escape::Host || mode == Escape::Zone) && uchar(c) < 0x80 && hostShouldEscape(c))
            return false;
        t.append(c);
        ++i;
    }
    if (out)
        *out = t;
    return true;
}

// url.validOptionalPort: empty, or ':' and digits only.
bool validOptionalPort(const QByteArray &port) {
    if (port.isEmpty())
        return true;
    if (port.at(0) != ':')
        return false;
    for (qsizetype i = 1; i < port.size(); ++i) {
        if (port.at(i) < '0' || port.at(i) > '9')
            return false;
    }
    return true;
}

// url.parseHost: the host with its port, unescaped. A bracketed host must
// be an IPv6 address (net/url since Go 1.25.2).
bool parseHost(const QByteArray &host, QByteArray *out) {
    if (host.startsWith('[')) {
        const qsizetype i = host.lastIndexOf(']');
        if (i < 0 || !validOptionalPort(host.mid(i + 1)))
            return false;
        QByteArray literal;
        const qsizetype zone = host.left(i).indexOf("%25");
        if (zone >= 0) {
            QByteArray h1, h2, h3;
            if (!unescape(host.left(zone), Escape::Host, &h1) || !unescape(host.mid(zone, i - zone), Escape::Zone, &h2)
                || !unescape(host.mid(i), Escape::Host, &h3))
                return false;
            literal = h1.mid(1);
            *out = h1 + h2 + h3;
        } else {
            if (!unescape(host, Escape::Host, out))
                return false;
            literal = out->mid(1, out->lastIndexOf(']') - 1);
        }
        QHostAddress address;
        if (!address.setAddress(QString::fromLatin1(literal)) || address.protocol() != QAbstractSocket::IPv6Protocol)
            return false;
        return true;
    }
    const qsizetype colon = host.lastIndexOf(':');
    if (colon >= 0 && !validOptionalPort(host.mid(colon)))
        return false;
    return unescape(host, Escape::Host, out);
}

struct GoUrl {
    QByteArray scheme; // lower case
    bool opaque = false;
    bool user = false;
    QByteArray host; // url.URL.Host: the host and its port, unescaped
};

bool isLetter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// url.Parse, as far as IsIssueURL reads its result. False where Parse
// returns an error.
bool goParse(const QByteArray &raw, GoUrl *u) {
    for (const char c : raw) {
        if (uchar(c) < 0x20 || c == 0x7f)
            return false;
    }
    QByteArray rest = raw;
    const qsizetype hash = rest.indexOf('#');
    QByteArray fragment;
    bool hasFragment = false;
    if (hash >= 0) {
        fragment = rest.mid(hash + 1);
        rest.truncate(hash);
        hasFragment = true;
    }
    // getScheme
    for (qsizetype i = 0; i < rest.size(); ++i) {
        const char c = rest.at(i);
        if (isLetter(c))
            continue;
        if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
            if (i == 0)
                break;
            continue;
        }
        if (c == ':') {
            if (i == 0)
                return false; // missing protocol scheme
            u->scheme = rest.left(i).toLower();
            rest = rest.mid(i + 1);
        }
        break;
    }
    if (rest.endsWith('?') && rest.count('?') == 1) {
        rest.chop(1);
    } else {
        const qsizetype q = rest.indexOf('?');
        if (q >= 0)
            rest.truncate(q);
    }
    if (!rest.startsWith('/')) {
        if (!u->scheme.isEmpty()) {
            u->opaque = true;
            return true;
        }
        const qsizetype slash = rest.indexOf('/');
        if ((slash < 0 ? rest : rest.left(slash)).contains(':'))
            return false; // first path segment in URL cannot contain colon
    }
    if ((!u->scheme.isEmpty() || !rest.startsWith("///")) && rest.startsWith("//")) {
        QByteArray authority = rest.mid(2);
        rest.clear();
        const qsizetype slash = authority.indexOf('/');
        if (slash >= 0) {
            rest = authority.mid(slash);
            authority.truncate(slash);
        }
        const qsizetype at = authority.lastIndexOf('@');
        if (!parseHost(at < 0 ? authority : authority.mid(at + 1), &u->host))
            return false;
        // Any user info is a user, valid or not: IsIssueURL refuses both.
        u->user = at >= 0;
    }
    if (!unescape(rest, Escape::Path, nullptr))
        return false;
    if (hasFragment && !unescape(fragment, Escape::Fragment, nullptr))
        return false;
    return true;
}

// url.splitHostPort: Host as Hostname and Port read it.
void splitHostPort(const QByteArray &hostPort, QByteArray *host, QByteArray *port) {
    *host = hostPort;
    port->clear();
    const qsizetype colon = hostPort.lastIndexOf(':');
    if (colon >= 0 && validOptionalPort(hostPort.mid(colon))) {
        *host = hostPort.left(colon);
        *port = hostPort.mid(colon + 1);
    }
    if (host->startsWith('[') && host->endsWith(']'))
        *host = host->mid(1, host->size() - 2);
}

// jira.portOf: the port, or the scheme's default.
bool portOf(const GoUrl &u, int *out) {
    QByteArray host, port;
    splitHostPort(u.host, &host, &port);
    if (port.isEmpty()) {
        *out = u.scheme == "http" ? 80 : 443;
        return true;
    }
    bool ok = false;
    const int n = port.toInt(&ok);
    if (!ok || n <= 0 || n > 65535)
        return false;
    *out = n;
    return true;
}

QString hostnameOf(const GoUrl &u) {
    QByteArray host, port;
    splitHostPort(u.host, &host, &port);
    return QString::fromUtf8(host);
}

bool isAscii(const QString &s) {
    for (const QChar c : s) {
        if (c.unicode() >= 0x80)
            return false;
    }
    return true;
}

// jira.hostKey: the form two host names are compared in.
bool hostKey(const QString &name, QString *out) {
    if (name.contains(QLatin1Char(':'))) {
        *out = name.toLower();
        return !name.isEmpty();
    }
    QString host = name;
    if (host.endsWith(QLatin1Char('.')))
        host.chop(1);
    if (host.isEmpty())
        return false;
    QStringList labels = host.toLower().split(QLatin1Char('.'));
    for (QString &l : labels) {
        if (l.isEmpty())
            return false;
        if (isAscii(l))
            continue;
        QString enc;
        if (!punycode(l, &enc))
            return false;
        l = QStringLiteral("xn--") + enc;
    }
    *out = labels.join(QLatin1Char('.'));
    return true;
}

// Text a URL may not hold (IsIssueURL's check of the raw text): what Go
// refuses as invalid UTF-8 (U+FFFD, an unpaired surrogate), spaces,
// controls, format characters and the backslash.
bool refusedInUrl(char32_t r) {
    if (r <= 0x20 || r == 0x7f || r == u'\\' || r == 0xFFFD || (r >= 0xD800 && r <= 0xDFFF))
        return true;
    if (QChar::isSpace(r))
        return true;
    const QChar::Category cat = QChar::category(r);
    return cat == QChar::Other_Control || cat == QChar::Other_Format || cat == QChar::Separator_Line
           || cat == QChar::Separator_Paragraph;
}

// jira.SiteHost on what both configurations hold: the kind and the jira
// block's siteUrl (hasBlock false without a jira block).
QString siteHostOf(AccountKind kind, bool hasBlock, const QString &siteUrl) {
    if (kind != AccountKind::Jira || !hasBlock)
        return QString();
    const QUrl url(siteUrl.trimmed(), QUrl::StrictMode);
    if (!url.isValid())
        return QString();
    return clean(url.host().toLower());
}

// Punycode parameters (RFC 3492 §5).
constexpr qint64 PcBase = 36;
constexpr qint64 PcTMin = 1;
constexpr qint64 PcTMax = 26;
constexpr qint64 PcSkew = 38;
constexpr qint64 PcDamp = 700;
constexpr qint64 PcInitialBias = 72;
constexpr qint64 PcInitialN = 128;
constexpr qint64 PcMaxDelta = qint64(1) << 30; // far above any label; guards the arithmetic

char pcDigit(qint64 d) {
    return d < 26 ? char('a' + d) : char('0' + d - 26);
}

qint64 pcAdapt(qint64 delta, qint64 points, bool first) {
    delta = first ? delta / PcDamp : delta / 2;
    delta += delta / points;
    qint64 k = 0;
    while (delta > ((PcBase - PcTMin) * PcTMax) / 2) {
        delta /= PcBase - PcTMin;
        k += PcBase;
    }
    return k + (PcBase - PcTMin + 1) * delta / (delta + PcSkew);
}

} // namespace

QString clean(const QString &text) {
    QString out;
    bool space = false;
    const QList<uint> points = text.toUcs4();
    for (const uint point : points) {
        const char32_t c = point;
        const QChar::Category category = QChar::category(c);
        if (QChar::isSpace(c) || category == QChar::Separator_Line || category == QChar::Separator_Paragraph) {
            space = !out.isEmpty();
            continue;
        }
        if (category == QChar::Other_Control || category == QChar::Other_Format)
            continue;
        if (space) {
            out += QLatin1Char(' ');
            space = false;
        }
        out += QString::fromUcs4(&c, 1);
    }
    return truncateBytes(out, MaxText);
}

QString truncateBytes(const QString &s, int n) {
    QByteArray bytes = s.toUtf8();
    if (bytes.size() <= n)
        return s;
    qsizetype cut = n;
    while (cut > 0 && (static_cast<unsigned char>(bytes.at(cut)) & 0xC0) == 0x80)
        --cut;
    bytes.truncate(cut);
    while (bytes.endsWith(' '))
        bytes.chop(1);
    return QString::fromUtf8(bytes);
}

QString deploymentName(const QString &deployment) {
    if (deployment == QLatin1String(jiradeployment::Cloud))
        return QLatin1String(CloudName);
    if (deployment == QLatin1String(jiradeployment::DataCenter))
        return QLatin1String(DataCenterName);
    return QStringLiteral("Jira");
}

QString siteHost(const AccountConfig &config) {
    const QJsonValue jira = config.raw.value(QLatin1String("jira"));
    return siteHostOf(config.kind, jira.isObject(),
                      jira.toObject().value(QLatin1String("siteUrl")).toString());
}

QString siteHost(const AccountInput &config) {
    JiraConfig jc;
    const bool hasBlock = jiraConfigOf(config, &jc);
    return siteHostOf(config.protocol(), hasBlock, jc.siteUrl);
}

QString accountLabel(const AccountConfig &config) {
    const QString name = config.name.trimmed();
    if (!name.isEmpty())
        return name;
    const QString host = siteHost(config);
    if (!host.isEmpty())
        return host;
    return config.email.trimmed();
}

int virtualRank(VirtualFolder view) {
    switch (view) {
    case VirtualFolder::AssignedToMe: return 0;
    case VirtualFolder::Watching: return 1;
    case VirtualFolder::Open: return 2;
    case VirtualFolder::None:
    case VirtualFolder::Unknown: break;
    }
    return 100;
}

QString virtualIcon(VirtualFolder view) {
    if (view == VirtualFolder::None)
        return QString();
    return QLatin1String(VirtualFolderIcon);
}

QString authBannerText(AccountKind kind, ErrorCode reason, const QString &account, const Catalog &tr) {
    if (kind != AccountKind::Jira)
        return QString();
    switch (reason) {
    case ErrorCode::AuthRequired:
        // TRANSLATORS: banner; %s is an account name.
        return tr.t(QStringLiteral("No API token is stored for %s"), QVariantList{account});
    case ErrorCode::AuthFailed:
        // TRANSLATORS: banner; %s is an account name.
        return tr.t(QStringLiteral("The Jira site rejected the token of %s"), QVariantList{account});
    default:
        return QString();
    }
}

bool isIssueUrl(const QString &raw, const QString &siteUrl) {
    GoUrl site;
    if (!goParse(siteUrl.trimmed().toUtf8(), &site) || (site.scheme != "https" && site.scheme != "http")
        || site.host.isEmpty())
        return false;
    for (const char32_t r : raw.toUcs4()) {
        if (refusedInUrl(r))
            return false;
    }
    // toUcs4 passes an unpaired surrogate on as itself or as U+FFFD; both
    // are refused above. A string of only those is caught here.
    if (raw.isEmpty())
        return false;
    const QByteArray bytes = raw.toUtf8();
    GoUrl u;
    if (!goParse(bytes, &u) || u.opaque || u.user || u.host.isEmpty())
        return false;
    if (u.scheme == "http") {
        if (site.scheme != "http")
            return false;
    } else if (u.scheme != "https") {
        return false;
    }
    const QByteArray prefix = u.scheme + "://";
    if (bytes.size() < prefix.size() || bytes.left(prefix.size()).toLower() != prefix)
        return false;
    QByteArray authority = bytes.mid(prefix.size());
    for (qsizetype i = 0; i < authority.size(); ++i) {
        const char c = authority.at(i);
        if (c == '/' || c == '?' || c == '#') {
            authority.truncate(i);
            break;
        }
    }
    if (authority.contains('%') || authority.contains('@'))
        return false;
    QString host, want;
    if (!hostKey(hostnameOf(u), &host) || !hostKey(hostnameOf(site), &want) || host != want)
        return false;
    int port = 0, sitePort = 0;
    return portOf(u, &port) && portOf(site, &sitePort) && port == sitePort;
}

bool punycode(const QString &label, QString *out) {
    const QList<uint> runes = label.toUcs4();
    QByteArray enc;
    for (const uint r : runes) {
        if (r == 0xFFFD || (r >= 0xD800 && r <= 0xDFFF) || r > 0x10FFFF)
            return false;
        if (r < PcInitialN)
            enc.append(char(r));
    }
    const qint64 basic = enc.size();
    qint64 handled = basic;
    if (basic > 0)
        enc.append('-');
    qint64 n = PcInitialN, delta = 0, bias = PcInitialBias;
    const qint64 total = runes.size();
    while (handled < total) {
        qint64 m = 0x110000;
        for (const uint r : runes) {
            if (qint64(r) >= n && qint64(r) < m)
                m = r;
        }
        if (m - n > (PcMaxDelta - delta) / (handled + 1))
            return false;
        delta += (m - n) * (handled + 1);
        n = m;
        for (const uint r : runes) {
            if (qint64(r) < n) {
                ++delta;
                if (delta > PcMaxDelta)
                    return false;
            }
            if (qint64(r) != n)
                continue;
            qint64 q = delta;
            for (qint64 k = PcBase;; k += PcBase) {
                qint64 t = k - bias;
                if (t < PcTMin)
                    t = PcTMin;
                else if (t > PcTMax)
                    t = PcTMax;
                if (q < t)
                    break;
                enc.append(pcDigit(t + (q - t) % (PcBase - t)));
                q = (q - t) / (PcBase - t);
            }
            enc.append(pcDigit(q));
            bias = pcAdapt(delta, handled + 1, handled == basic);
            delta = 0;
            ++handled;
        }
        ++delta;
        ++n;
    }
    if (out)
        *out = QString::fromLatin1(enc);
    return true;
}

QString replyLabel(bool comment, const Catalog &tr) {
    if (comment) {
        // TRANSLATORS: the Reply action of an issue: writes a comment.
        return tr.t(QStringLiteral("Comment"));
    }
    return tr.t(QStringLiteral("Reply"));
}

QString commentQueued(const Catalog &tr) {
    return tr.t(QStringLiteral("Comment queued"));
}

} // namespace jira
} // namespace malachi
