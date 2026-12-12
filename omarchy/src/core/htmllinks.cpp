// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/htmllinks.h"

#include <QUrl>

namespace malachi::htmlview {

bool allowedLink(const QString &uri) {
    const QString lower = uri.toLower();
    return lower.startsWith(QLatin1String("http://")) || lower.startsWith(QLatin1String("https://")) ||
           lower.startsWith(QLatin1String("mailto:"));
}

namespace {

bool asciiLetter(QChar c) {
    return (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'));
}

bool asciiDigit(QChar c) {
    return c >= QLatin1Char('0') && c <= QLatin1Char('9');
}

// The host part of an authority as Go accepts it: no space, no quote, no
// angle bracket, no backslash and no control character.
bool validHost(const QString &host) {
    for (const QChar c : host) {
        const ushort u = c.unicode();
        if (u <= 0x20 || u == 0x7f || u == '"' || u == '<' || u == '>' || u == '\\' || u == '^' || u == '`' ||
            u == '{' || u == '|' || u == '}')
            return false;
    }
    return true;
}

bool looksLikeHost(const QString &host) {
    const QStringList labels = host.split(QLatin1Char('.'));
    if (labels.size() < 2)
        return false;
    for (const QString &label : labels) {
        if (label.isEmpty())
            return false;
        for (const QChar c : label) {
            const bool ok = (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || asciiDigit(c) || c == QLatin1Char('-');
            if (!ok)
                return false;
        }
    }
    const QString tld = labels.last();
    if (tld.size() < 2)
        return false;
    for (const QChar c : tld) {
        if (c < QLatin1Char('a') || c > QLatin1Char('z'))
            return false;
    }
    return true;
}

// The host name the text claims, "" when the text is not an address.
QString hostOfText(const QString &text) {
    QString t = text.trimmed().toLower();
    if (t.isEmpty() || t.contains(QLatin1Char(' ')) || t.contains(QLatin1Char('\t')) || t.contains(QLatin1Char('\n')))
        return QString();
    if (!t.contains(QLatin1String("://"))) {
        if (t.contains(QLatin1Char('@')))
            return QString(); // an e-mail address, not a web address
        t = QStringLiteral("http://") + t;
    }
    const QString host = hostnameOf(t);
    return looksLikeHost(host) ? host : QString();
}

QString withoutWww(const QString &host) {
    return host.startsWith(QLatin1String("www.")) ? host.mid(4) : host;
}

// A host and its subdomains are one site, www. aside.
bool sameSite(const QString &a0, const QString &b0) {
    const QString a = withoutWww(a0);
    const QString b = withoutWww(b0);
    return a == b || a.endsWith(QLatin1Char('.') + b) || b.endsWith(QLatin1Char('.') + a);
}

} // namespace

QString hostnameOf(const QString &url) {
    // Control characters make the URL invalid.
    for (const QChar c : url) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f)
            return QString();
    }
    QString rest = url;
    const qsizetype hash = rest.indexOf(QLatin1Char('#'));
    if (hash >= 0)
        rest.truncate(hash);
    // The scheme: a letter, then letters, digits, '+', '-' and '.', up to
    // the first colon. Anything else before a colon is no scheme.
    bool hasScheme = false;
    for (qsizetype i = 0; i < rest.size(); ++i) {
        const QChar c = rest.at(i);
        if (asciiLetter(c))
            continue;
        if (i > 0 && (asciiDigit(c) || c == QLatin1Char('+') || c == QLatin1Char('-') || c == QLatin1Char('.')))
            continue;
        if (c == QLatin1Char(':') && i > 0) {
            hasScheme = true;
            rest = rest.mid(i + 1);
        }
        break;
    }
    const qsizetype query = rest.indexOf(QLatin1Char('?'));
    if (query >= 0)
        rest.truncate(query);
    if (!rest.startsWith(QLatin1String("//"))) {
        // An opaque URL (mailto:) or a path: no host. Without a scheme a
        // colon in the first segment is an error in Go; either way none.
        Q_UNUSED(hasScheme);
        return QString();
    }
    rest = rest.mid(2);
    const qsizetype slash = rest.indexOf(QLatin1Char('/'));
    QString authority = slash >= 0 ? rest.left(slash) : rest;
    const qsizetype at = authority.lastIndexOf(QLatin1Char('@'));
    if (at >= 0)
        authority = authority.mid(at + 1);
    QString host = authority;
    if (host.startsWith(QLatin1Char('['))) {
        const qsizetype close = host.indexOf(QLatin1Char(']'));
        if (close < 0)
            return QString();
        const QString after = host.mid(close + 1);
        if (!after.isEmpty()) {
            if (!after.startsWith(QLatin1Char(':')))
                return QString();
            for (const QChar c : after.mid(1)) {
                if (!asciiDigit(c))
                    return QString();
            }
        }
        host = host.mid(1, close - 1);
    } else {
        const qsizetype colon = host.lastIndexOf(QLatin1Char(':'));
        if (colon >= 0) {
            // A port is digits only; anything else makes the URL invalid.
            for (const QChar c : host.mid(colon + 1)) {
                if (!asciiDigit(c))
                    return QString();
            }
            host.truncate(colon);
        }
    }
    if (!validHost(host))
        return QString();
    return host;
}

bool masked(const QString &text, const QString &href) {
    const QString shown = hostOfText(text);
    if (shown.isEmpty())
        return false;
    const QString real = hostnameOf(href.trimmed()).toLower();
    if (real.isEmpty())
        return false;
    return !sameSite(shown, real);
}

const QString cidScheme = QStringLiteral("malachi-cid");

bool parsePath(const QString &path, PartReference *out) {
    const QStringList seg = path.split(QLatin1Char('/'));
    if (seg.size() != 3)
        return false;
    // Account and message ids are a prefix and hex digits; no dots, so no
    // "..".
    for (int i = 0; i < 2; ++i) {
        const QString &s = seg.at(i);
        if (s.isEmpty() || s.size() > 128)
            return false;
        for (const QChar c : s) {
            if (!(asciiLetter(c) || asciiDigit(c) || c == QLatin1Char('_') || c == QLatin1Char('-')))
                return false;
        }
    }
    // A part number: digits joined by single dots.
    if (seg.at(2).size() > 64)
        return false;
    for (const QString &n : seg.at(2).split(QLatin1Char('.'))) {
        if (n.isEmpty())
            return false;
        for (const QChar c : n) {
            if (!asciiDigit(c))
                return false;
        }
    }
    if (out)
        *out = PartReference{seg.at(0), seg.at(1), seg.at(2)};
    return true;
}

bool resolveCidUrl(const QString &url, PartReference *out, QString *error) {
    const QString prefix = cidScheme + QLatin1Char(':');
    // The scheme of a URL is case-insensitive; the rest is taken as it is.
    if (url.left(prefix.size()).compare(prefix, Qt::CaseInsensitive) == 0 && parsePath(url.mid(prefix.size()), out))
        return true;
    if (error)
        *error = QStringLiteral("malformed part reference");
    return false;
}

bool imageType(const QString &contentType) {
    QString ct = contentType.trimmed().toLower();
    const qsizetype semi = ct.indexOf(QLatin1Char(';'));
    if (semi >= 0)
        ct = ct.left(semi).trimmed();
    return ct.startsWith(QLatin1String("image/")) && ct != QLatin1String("image/svg+xml");
}

bool pictureAnswer(const QString &contentType, QString *error) {
    if (imageType(contentType))
        return true;
    if (error)
        *error = QStringLiteral("part is not a picture");
    return false;
}

QString encodedLink(const QString &uri) {
    const QString t = uri.trimmed();
    if (t.isEmpty())
        return QString();
    bool plain = true;
    for (const QChar c : t) {
        if (c.unicode() <= 0x20 || c.unicode() >= 0x7f) {
            plain = false;
            break;
        }
    }
    if (plain)
        return t;
    QUrl url(t, QUrl::TolerantMode);
    if (!url.isValid())
        return QString();
    const QString encoded = QString::fromLatin1(url.toEncoded(QUrl::FullyEncoded));
    for (const QChar c : encoded) {
        if (c.unicode() <= 0x20 || c.unicode() >= 0x7f)
            return QString();
    }
    return encoded;
}

QString linkHost(const QString &encoded) {
    const QUrl url(encoded, QUrl::TolerantMode);
    return url.isValid() ? url.host(QUrl::FullyEncoded).toLower() : QString();
}

QString quotedLinkText(const QString &text) {
    QString out;
    bool space = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        char32_t c = text.at(i).unicode();
        if (text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            c = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
            ++i;
        } else if (text.at(i).isSurrogate()) {
            continue; // half a character
        }
        if (QChar::isSpace(c)) {
            space = !out.isEmpty();
            continue;
        }
        switch (QChar::category(c)) {
        case QChar::Other_Control:
        case QChar::Other_Format:
        case QChar::Other_PrivateUse:
        case QChar::Other_Surrogate:
        case QChar::Other_NotAssigned:
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
            continue;
        default:
            break;
        }
        if (space)
            out += QLatin1Char(' ');
        space = false;
        out += QString::fromUcs4(&c, 1);
    }
    if (out.size() > MaxQuotedLinkText) {
        qsizetype cut = MaxQuotedLinkText;
        if (out.at(cut - 1).isHighSurrogate())
            --cut;
        out = out.left(cut) + QChar(0x2026);
    }
    return out;
}

QString linkTextFor(const QString &uri, const QList<BodyLink> &links) {
    for (const BodyLink &l : links) {
        if (l.href == uri)
            return l.text;
    }
    // A view reports what it made of the document's href: the same
    // address, encoded, a bare host with the path every URL has.
    const auto canonical = [](const QString &href) {
        QUrl url(href.trimmed(), QUrl::TolerantMode);
        if (!url.isValid())
            return QString();
        if (!url.host().isEmpty() && url.path().isEmpty())
            url.setPath(QStringLiteral("/"));
        return QString::fromLatin1(url.toEncoded(QUrl::FullyEncoded));
    };
    const QString wanted = canonical(uri);
    if (wanted.isEmpty())
        return QString();
    for (const BodyLink &l : links) {
        if (canonical(l.href) == wanted)
            return l.text;
    }
    return QString();
}

LinkDecision decideLink(const QString &uri, const QList<BodyLink> &links, const Catalog &catalog) {
    LinkDecision d;
    d.uri = uri;
    const QString encoded = encodedLink(uri);
    if (encoded.isEmpty() || !allowedLink(encoded))
        return d;
    d.uri = encoded;
    if (encoded.toLower().startsWith(QLatin1String("mailto:"))) {
        d.kind = LinkDecision::Kind::Compose;
        return d;
    }
    d.host = linkHost(encoded);
    QString text = linkTextFor(uri, links);
    if (text.isEmpty())
        text = linkTextFor(encoded, links);
    // Also as the text will read once what cannot be seen is out of it: a
    // text does not stop being an address by an invisible character.
    if (!masked(text, encoded) && !masked(quotedLinkText(text), encoded)) {
        d.kind = LinkDecision::Kind::Open;
        return d;
    }
    d.kind = LinkDecision::Kind::Ask;
    d.heading = catalog.t(QStringLiteral("Open This Link?"));
    // The text is the message's: quoted without what could reorder or
    // hide the sentence around it, and short enough to leave the target
    // in view.
    d.body = catalog.t(QStringLiteral("The link is shown as “%s” but leads to %s."), {quotedLinkText(text), encoded});
    d.cancelLabel = catalog.t(QStringLiteral("_Cancel"));
    d.openLabel = catalog.t(QStringLiteral("_Open Link"));
    return d;
}

QString linkFailedText(const QString &reason, const Catalog &catalog) {
    return catalog.t(QStringLiteral("The link could not be opened: %s"), {reason});
}

} // namespace malachi::htmlview
