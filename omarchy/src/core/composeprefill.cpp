// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composeprefill.h"

#include "core/composeaddress.h"
#include "core/composeopen.h"

#include <QRegularExpression>
#include <QSet>

namespace malachi::composeprefill {

namespace {

// replyTargets: Reply-To when the sender set one, otherwise From.
const QList<Address> &replyTargets(const ComposeSource &src)
{
    return src.replyTo.isEmpty() ? src.from : src.replyTo;
}

// Keeps the first occurrence of each address (case-insensitively) that is
// not in exclude.
QList<Address> dedupeAddresses(const QList<Address> &in, const QList<Address> &exclude)
{
    QSet<QString> seen;
    for (const Address &a : exclude)
        seen.insert(a.address.trimmed().toLower());
    QList<Address> out;
    for (const Address &a : in) {
        const QString key = a.address.trimmed().toLower();
        if (key.isEmpty() || seen.contains(key))
            continue;
        seen.insert(key);
        out.append(a);
    }
    return out;
}

QString stripPrefixes(const QString &s)
{
    static const QRegularExpression prefix(QStringLiteral("\\s*(re|fwd?|aw|wg)\\s*:\\s*"),
                                           QRegularExpression::CaseInsensitiveOption);
    qsizetype at = 0;
    for (;;) {
        const QRegularExpressionMatch m = prefix.match(s, at, QRegularExpression::NormalMatch,
                                                       QRegularExpression::AnchorAtOffsetMatchOption);
        if (!m.hasMatch())
            return s.mid(at).trimmed();
        at = m.capturedEnd();
    }
}

// The original's text as a cite block under the attribution and an empty
// paragraph for the answer, the layout draft.create produces.
QString quoteHtml(ComposeKind kind, const ComposeSource &src, const Catalog &tr)
{
    return QStringLiteral("<p><br></p><div>")
        + composebody::escapeText(composeopen::attribution(kind, src, tr))
        + QStringLiteral("</div><blockquote type=\"cite\">") + composebody::escapeText(src.text)
        + QStringLiteral("</blockquote>");
}

// The forwarded-message header block and the text.
QString forwardHtml(ComposeKind kind, const ComposeSource &src, const Catalog &tr)
{
    return QStringLiteral("<p><br></p><div>")
        + composebody::escapeText(composeopen::attribution(kind, src, tr))
        + QStringLiteral("</div><br>") + composebody::escapeText(src.text);
}

int hexValue(QChar c)
{
    const ushort u = c.unicode();
    if (u >= '0' && u <= '9')
        return u - '0';
    if (u >= 'a' && u <= 'f')
        return u - 'a' + 10;
    if (u >= 'A' && u <= 'F')
        return u - 'A' + 10;
    return -1;
}

// Go's url.PathUnescape / QueryUnescape: false for a broken escape.
bool unescape(QStringView in, bool query, QString *out)
{
    QByteArray bytes;
    const QByteArray utf8 = in.toUtf8();
    for (qsizetype i = 0; i < utf8.size(); ++i) {
        const char c = utf8.at(i);
        if (c == '%') {
            if (i + 2 >= utf8.size())
                return false;
            const int hi = hexValue(QLatin1Char(utf8.at(i + 1)));
            const int lo = hexValue(QLatin1Char(utf8.at(i + 2)));
            if (hi < 0 || lo < 0)
                return false;
            bytes.append(char(hi * 16 + lo));
            i += 2;
        } else if (c == '+' && query) {
            bytes.append(' ');
        } else {
            bytes.append(c);
        }
    }
    *out = QString::fromUtf8(bytes);
    return true;
}

} // namespace

ComposeContent fromDraft(ComposeKind kind, const Draft &d, const BlockedContent &blocked)
{
    ComposeContent p;
    p.kind = kind;
    p.accountId = d.accountId;
    p.to = d.to;
    p.cc = d.cc;
    p.bcc = d.bcc;
    p.subject = d.subject;
    p.bodyHtml = composebody::draftBody(d);
    p.inReplyTo = d.inReplyTo;
    p.forwarding = d.forwarding;
    p.attachments = d.attachments;
    p.blocked = blocked;
    p.draftId = d.id;
    p.version = d.version;
    p.replaces = d.replaces;
    // A comment draft opens the window's comment mode.
    p.comment = d.comment;
    return p;
}

ComposeContent prefill(ComposeKind kind, const ComposeSource &src, const Address &self, const Catalog &tr)
{
    ComposeContent p;
    p.kind = kind;
    switch (kind) {
    case ComposeKind::Reply:
        p.to = dedupeAddresses(replyTargets(src), {});
        p.subject = replySubject(src.subject);
        p.bodyHtml = quoteHtml(kind, src, tr);
        p.inReplyTo = src.id;
        break;
    case ComposeKind::ReplyAll: {
        p.to = dedupeAddresses(replyTargets(src), {});
        QList<Address> exclude{self};
        exclude.append(p.to);
        p.cc = dedupeAddresses(src.to + src.cc, exclude);
        p.subject = replySubject(src.subject);
        p.bodyHtml = quoteHtml(kind, src, tr);
        p.inReplyTo = src.id;
        break;
    }
    case ComposeKind::Forward:
        p.subject = forwardSubject(src.subject);
        p.bodyHtml = forwardHtml(kind, src, tr);
        p.forwarding = src.id;
        break;
    case ComposeKind::New:
    case ComposeKind::Edit:
        break;
    }
    return p;
}

QString replySubject(const QString &subject)
{
    return QStringLiteral("Re: ") + stripPrefixes(subject);
}

QString forwardSubject(const QString &subject)
{
    return QStringLiteral("Fwd: ") + stripPrefixes(subject);
}

composebody::Layout bodyLayout(const ComposeContent &content, bool window)
{
    ComposeMode mode = composeModeOf(content.kind);
    QString own = content.ownHtml;
    if (!window) {
        mode = ComposeMode::New;
        own.clear();
    }
    return composebody::Layout::make(mode, content.comment.has_value(), content.bodyHtml).withOwn(own);
}

bool parseMailto(const QString &uri, ComposeContent *out)
{
    // Go's url.Parse refuses control characters anywhere.
    for (const QChar c : uri) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f)
            return false;
    }
    QStringView rest(uri);
    const qsizetype hash = rest.indexOf(QLatin1Char('#'));
    if (hash >= 0)
        rest = rest.left(hash);
    const qsizetype colon = rest.indexOf(QLatin1Char(':'));
    if (colon < 0 || rest.left(colon).compare(QLatin1String("mailto"), Qt::CaseInsensitive) != 0)
        return false;
    rest = rest.mid(colon + 1);
    QStringView query;
    const qsizetype mark = rest.indexOf(QLatin1Char('?'));
    if (mark >= 0) {
        query = rest.mid(mark + 1);
        rest = rest.left(mark);
    }

    ComposeContent p;
    QString to;
    if (unescape(rest, false, &to))
        p.to = composeaddress::parseAddressList(to).addresses;

    // Go's url.Values keeps the first value of a key; a pair with a broken
    // escape or a semicolon is dropped.
    QSet<QString> seen;
    const QList<QStringView> pairs = query.split(QLatin1Char('&'));
    for (const QStringView pair : pairs) {
        if (pair.isEmpty() || pair.contains(QLatin1Char(';')))
            continue;
        const qsizetype eq = pair.indexOf(QLatin1Char('='));
        QString key;
        QString value;
        if (!unescape(eq < 0 ? pair : pair.left(eq), true, &key))
            continue;
        if (eq >= 0 && !unescape(pair.mid(eq + 1), true, &value))
            continue;
        if (seen.contains(key))
            continue;
        seen.insert(key);
        const QString name = key.toLower();
        if (name == QLatin1String("to"))
            p.to.append(composeaddress::parseAddressList(value).addresses);
        else if (name == QLatin1String("cc"))
            p.cc = composeaddress::parseAddressList(value).addresses;
        else if (name == QLatin1String("bcc"))
            p.bcc = composeaddress::parseAddressList(value).addresses;
        else if (name == QLatin1String("subject"))
            p.subject = value.trimmed();
        else if (name == QLatin1String("body"))
            p.bodyHtml = composebody::escapeText(value);
    }
    if (out)
        *out = p;
    return true;
}

} // namespace malachi::composeprefill
