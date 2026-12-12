// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composeaddress.h"

#include <QHostAddress>

namespace malachi::composeaddress {

namespace {

// net/mail's character classes. A QString holds UTF-16, so every unit from
// 0x80 up counts as Go's "multibyte".
bool isVchar(QChar c)
{
    const ushort u = c.unicode();
    return (u >= '!' && u <= '~') || u >= 0x80;
}

bool isAtext(QChar c, bool dot)
{
    switch (c.unicode()) {
    case '.':
        return dot;
    case '(':
    case ')':
    case '<':
    case '>':
    case '[':
    case ']':
    case ':':
    case ';':
    case '@':
    case '\\':
    case ',':
    case '"':
        return false;
    default:
        return isVchar(c);
    }
}

bool isQtext(QChar c)
{
    return c != QLatin1Char('\\') && c != QLatin1Char('"') && isVchar(c);
}

bool isWsp(QChar c)
{
    return c == QLatin1Char(' ') || c == QLatin1Char('\t');
}

bool isDtext(QChar c)
{
    return c != QLatin1Char('[') && c != QLatin1Char(']') && c != QLatin1Char('\\')
        && isVchar(c);
}

// Half of a surrogate pair at i: what Go's parser meets as bytes that are
// not UTF-8, and refuses.
bool halfPairAt(QStringView s, qsizetype i)
{
    const QChar c = s.at(i);
    if (c.isHighSurrogate())
        return i + 1 >= s.size() || !s.at(i + 1).isLowSurrogate();
    if (c.isLowSurrogate())
        return i == 0 || !s.at(i - 1).isHighSurrogate();
    return false;
}

// net.ParseIP for a dotted IPv4 address: four decimal numbers up to 255,
// no leading zero, nothing else. (QHostAddress also takes "127.1", "0x7f.1"
// and one number.)
bool isDottedV4(const QString &text)
{
    const QStringList parts = text.split(QLatin1Char('.'));
    if (parts.size() != 4)
        return false;
    for (const QString &part : parts) {
        if (part.isEmpty() || part.size() > 3 || (part.size() > 1 && part.at(0) == QLatin1Char('0')))
            return false;
        int value = 0;
        for (const QChar c : part) {
            if (c < QLatin1Char('0') || c > QLatin1Char('9'))
                return false;
            value = value * 10 + (c.unicode() - '0');
        }
        if (value > 255)
            return false;
    }
    return true;
}

// net.ParseIP for the text of an IPv6 address (no zone, no brackets). An
// address that ends in a dotted IPv4 one has that part checked as Go does.
bool parseV6(const QString &text, QHostAddress *out)
{
    if (!text.contains(QLatin1Char(':')) || text.contains(QLatin1Char('%')))
        return false;
    for (const QChar c : text) {
        const ushort u = c.unicode();
        const bool hex = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
        if (!hex && u != ':' && u != '.')
            return false;
    }
    if (text.contains(QLatin1Char('.')) && !isDottedV4(text.mid(text.lastIndexOf(QLatin1Char(':')) + 1)))
        return false;
    QHostAddress host;
    if (!host.setAddress(text) || host.protocol() != QAbstractSocket::IPv6Protocol)
        return false;
    *out = host;
    return true;
}

// base64.StdEncoding.DecodeString: the standard alphabet, padded to a
// multiple of four, nothing else in it.
bool decodeBase64(const QByteArray &in, QByteArray *out)
{
    if (in.size() % 4 != 0)
        return false;
    qsizetype pad = 0;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in.at(i);
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+'
            || c == '/';
        if (c == '=') {
            if (i < in.size() - 2)
                return false;
            ++pad;
        } else if (!letter || pad > 0) {
            return false;
        }
    }
    *out = QByteArray::fromBase64(in);
    return true;
}

// mime's qDecode.
bool decodeQ(const QByteArray &in, QByteArray *out)
{
    const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        return -1;
    };
    QByteArray text;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in.at(i);
        if (c == '_') {
            text.append(' ');
        } else if (c == '=') {
            if (i + 2 >= in.size())
                return false;
            const int high = hex(in.at(i + 1));
            const int low = hex(in.at(i + 2));
            if (high < 0 || low < 0)
                return false;
            text.append(char(high * 16 + low));
            i += 2;
        } else if ((c <= '~' && c >= ' ') || c == '\n' || c == '\r' || c == '\t') {
            text.append(c);
        } else {
            return false;
        }
    }
    *out = text;
    return true;
}

enum class Word {
    Plain,   // not an encoded word: taken as it stands
    Decoded, // an encoded word, and what it says
    Charset, // an encoded word of a charset that is not read: an error
};

// decodeRFC2047Word of net/mail with mime.WordDecoder.Decode and Go's
// default decoder: UTF-8, ISO-8859-1 and US-ASCII are read, any other
// charset is an error, and a word that is not a well-formed encoded word is
// no encoded word.
Word decodeWord(const QString &word, QString *out)
{
    if (word.size() < 8 || !word.startsWith(QLatin1String("=?")) || !word.endsWith(QLatin1String("?="))
        || word.count(QLatin1Char('?')) != 4)
        return Word::Plain;
    const QString inner = word.mid(2, word.size() - 4);
    const qsizetype first = inner.indexOf(QLatin1Char('?'));
    const QString charset = inner.left(first);
    if (charset.isEmpty())
        return Word::Plain;
    const qsizetype second = inner.indexOf(QLatin1Char('?'), first + 1);
    const QString encoding = inner.mid(first + 1, second - first - 1);
    if (encoding.size() != 1)
        return Word::Plain;
    const QString text = inner.mid(second + 1);
    for (const QChar c : text) {
        if (c.unicode() > 0x7e)
            return Word::Plain;
    }
    QByteArray content;
    const ushort e = encoding.at(0).unicode();
    if (e == 'B' || e == 'b') {
        if (!decodeBase64(text.toLatin1(), &content))
            return Word::Plain;
    } else if (e == 'Q' || e == 'q') {
        if (!decodeQ(text.toLatin1(), &content))
            return Word::Plain;
    } else {
        return Word::Plain;
    }
    if (charset.compare(QLatin1String("utf-8"), Qt::CaseInsensitive) == 0) {
        *out = QString::fromUtf8(content);
    } else if (charset.compare(QLatin1String("iso-8859-1"), Qt::CaseInsensitive) == 0) {
        *out = QString::fromLatin1(content);
    } else if (charset.compare(QLatin1String("us-ascii"), Qt::CaseInsensitive) == 0) {
        QString ascii;
        for (const char c : std::as_const(content))
            ascii.append(static_cast<unsigned char>(c) >= 0x80 ? QChar(QChar::ReplacementCharacter) : QLatin1Char(c));
        *out = ascii;
    } else {
        return Word::Charset;
    }
    return Word::Decoded;
}

// Go's addrParser: s is what is left to read.
class Parser
{
public:
    explicit Parser(const QString &text) : s(text) {}

    bool parseSingle(Address *out)
    {
        QList<Address> list;
        if (!parseAddress(true, &list))
            return false;
        if (!skipCfws())
            return false;
        if (!s.isEmpty())
            return false;
        if (list.size() != 1)
            return false;
        *out = list.first();
        return true;
    }

private:
    QStringView s;
    // consumeComment: the unit before was the first half of a whole pair.
    bool m_afterHigh = false;

    bool empty() const { return s.isEmpty(); }
    QChar peek() const { return s.front(); }

    bool consume(char c)
    {
        if (empty() || peek() != QLatin1Char(c))
            return false;
        s = s.mid(1);
        return true;
    }

    void skipSpace()
    {
        qsizetype i = 0;
        while (i < s.size() && isWsp(s.at(i)))
            ++i;
        s = s.mid(i);
    }

    bool consumeComment(QString *comment)
    {
        // '(' already consumed.
        int depth = 1;
        while (!empty() && depth != 0) {
            if (peek() == QLatin1Char('\\') && s.size() > 1)
                s = s.mid(1);
            else if (peek() == QLatin1Char('('))
                ++depth;
            else if (peek() == QLatin1Char(')'))
                --depth;
            // Go keeps bytes that are not UTF-8 here, and they leave as
            // U+FFFD; half a pair becomes one.
            if (depth > 0 && comment)
                comment->append(halfPairAt(s, 0) && !m_afterHigh ? QChar(QChar::ReplacementCharacter) : s.front());
            m_afterHigh = s.front().isHighSurrogate() && s.size() > 1 && s.at(1).isLowSurrogate();
            s = s.mid(1);
        }
        return depth == 0;
    }

    bool skipCfws()
    {
        skipSpace();
        while (consume('(')) {
            if (!consumeComment(nullptr))
                return false;
            skipSpace();
        }
        return true;
    }

    bool consumeDisplayNameComment(QString *name)
    {
        if (!consume('('))
            return false;
        QString comment;
        if (!consumeComment(&comment))
            return false;
        QStringList words;
        QString word;
        for (const QChar c : std::as_const(comment)) {
            if (isWsp(c)) {
                if (!word.isEmpty())
                    words.append(word);
                word.clear();
            } else {
                word.append(c);
            }
        }
        if (!word.isEmpty())
            words.append(word);
        for (QString &w : words) {
            QString decoded;
            switch (decodeWord(w, &decoded)) {
            case Word::Decoded:
                w = decoded;
                break;
            case Word::Charset:
                return false;
            case Word::Plain:
                break;
            }
        }
        *name = words.join(QLatin1Char(' '));
        return true;
    }

    bool consumeQuotedString(QString *out)
    {
        // The first unit is '"'.
        qsizetype i = 1;
        QString text;
        bool escaped = false;
        for (;;) {
            if (i >= s.size())
                return false; // unclosed
            if (halfPairAt(s, i))
                return false; // Go: invalid utf-8 in quoted-string
            const QChar c = s.at(i);
            if (escaped) {
                if (!isVchar(c) && !isWsp(c))
                    return false;
                text.append(c);
                escaped = false;
            } else if (isQtext(c) || isWsp(c)) {
                text.append(c);
            } else if (c == QLatin1Char('"')) {
                break;
            } else if (c == QLatin1Char('\\')) {
                escaped = true;
            } else {
                return false;
            }
            ++i;
        }
        s = s.mid(i + 1);
        *out = text;
        return true;
    }

    bool consumeAtom(bool dot, bool permissive, QString *out)
    {
        qsizetype i = 0;
        for (;;) {
            if (i < s.size() && halfPairAt(s, i))
                return false; // Go: invalid utf-8 in address
            if (i >= s.size() || !isAtext(s.at(i), dot))
                break;
            ++i;
        }
        if (i == 0)
            return false;
        const QString atom = s.left(i).toString();
        s = s.mid(i);
        if (!permissive) {
            if (atom.startsWith(QLatin1Char('.')) || atom.contains(QLatin1String(".."))
                || atom.endsWith(QLatin1Char('.')))
                return false;
        }
        *out = atom;
        return true;
    }

    bool consumeDomainLiteral(QString *out)
    {
        if (!consume('['))
            return false;
        QString dtext;
        for (;;) {
            if (empty())
                return false;
            if (peek() == QLatin1Char(']'))
                break;
            if (halfPairAt(s, 0) || !isDtext(peek()))
                return false;
            dtext.append(peek());
            s = s.mid(1);
        }
        if (!consume(']'))
            return false;
        // As net/mail: after "IPv6:" anything net.ParseIP reads (an IPv4
        // address too); without it an IPv4 address, dotted or as the IPv6
        // address that stands for one ("::ffff:192.0.2.1"). So "[::1]" is
        // refused and "[IPv6:::1]" taken.
        const QLatin1String v6("IPv6:");
        QHostAddress host;
        if (dtext.startsWith(v6)) {
            const QString address = dtext.mid(v6.size());
            if (!isDottedV4(address) && !parseV6(address, &host))
                return false;
        } else if (!isDottedV4(dtext)) {
            bool mapped = false;
            if (!parseV6(dtext, &host))
                return false;
            const Q_IPV6ADDR bytes = host.toIPv6Address();
            mapped = bytes[10] == 0xff && bytes[11] == 0xff;
            for (int k = 0; k < 10 && mapped; ++k)
                mapped = bytes[k] == 0;
            if (!mapped)
                return false;
        }
        *out = QLatin1Char('[') + dtext + QLatin1Char(']');
        return true;
    }

    bool consumeAddrSpec(QString *out)
    {
        const QStringView orig = s;
        const auto fail = [&] {
            s = orig;
            return false;
        };
        QString local;
        skipSpace();
        if (empty())
            return fail();
        if (peek() == QLatin1Char('"')) {
            if (!consumeQuotedString(&local) || local.isEmpty())
                return fail();
        } else if (!consumeAtom(true, false, &local)) {
            return fail();
        }
        if (!consume('@'))
            return fail();
        QString domain;
        skipSpace();
        if (empty())
            return fail();
        if (peek() == QLatin1Char('[')) {
            if (!consumeDomainLiteral(&domain))
                return fail();
        } else if (!consumeAtom(true, false, &domain)) {
            return fail();
        }
        *out = local + QLatin1Char('@') + domain;
        return true;
    }

    bool consumePhrase(QString *out)
    {
        QStringList words;
        // Encoded words that follow one another are one word.
        QString encoded;
        bool haveEncoded = false;
        bool failed = false;
        for (;;) {
            if (!words.isEmpty() && !skipCfws())
                return false;
            QString word;
            skipSpace();
            if (empty())
                break;
            bool ok;
            bool isEncoded = false;
            if (peek() == QLatin1Char('"')) {
                ok = consumeQuotedString(&word);
            } else {
                ok = consumeAtom(true, true, &word);
                if (ok) {
                    QString decoded;
                    switch (decodeWord(word, &decoded)) {
                    case Word::Decoded:
                        word = decoded;
                        isEncoded = true;
                        break;
                    case Word::Charset:
                        ok = false;
                        break;
                    case Word::Plain:
                        break;
                    }
                }
            }
            if (!ok) {
                failed = true;
                break;
            }
            if (isEncoded) {
                encoded.append(word);
                haveEncoded = true;
            } else {
                // Go tests the builder's length: an encoded word that says
                // nothing is not put down.
                if (haveEncoded && !encoded.isEmpty())
                    words.append(encoded);
                encoded.clear();
                haveEncoded = false;
                words.append(word);
            }
        }
        if (haveEncoded && !encoded.isEmpty())
            words.append(encoded);
        // An error is ignored once there is a word.
        if (failed && words.isEmpty())
            return false;
        *out = words.join(QLatin1Char(' '));
        return true;
    }

    bool consumeGroupList(QList<Address> *out)
    {
        skipSpace();
        if (consume(';'))
            return skipCfws();
        for (;;) {
            skipSpace();
            QList<Address> one;
            if (!parseAddress(false, &one))
                return false;
            out->append(one);
            if (!skipCfws())
                return false;
            if (consume(';')) {
                if (!skipCfws())
                    return false;
                break;
            }
            if (!consume(','))
                return false;
        }
        return true;
    }

    bool parseAddress(bool handleGroup, QList<Address> *out)
    {
        skipSpace();
        if (empty())
            return false;

        QString spec;
        if (consumeAddrSpec(&spec)) {
            QString name;
            skipSpace();
            if (!empty() && peek() == QLatin1Char('(')) {
                if (!consumeDisplayNameComment(&name))
                    return false;
            }
            out->append(Address{name, spec});
            return true;
        }

        QString name;
        if (peek() != QLatin1Char('<')) {
            if (!consumePhrase(&name))
                return false;
        }
        skipSpace();
        if (handleGroup && consume(':'))
            return consumeGroupList(out);
        if (!consume('<'))
            return false;
        if (!consumeAddrSpec(&spec))
            return false;
        if (!consume('>'))
            return false;
        out->append(Address{name, spec});
        return true;
    }
};

} // namespace

bool parseMailbox(const QString &text, Address *out)
{
    Address parsed;
    if (!Parser(text).parseSingle(&parsed))
        return false;
    if (out)
        *out = parsed;
    return true;
}

QList<Span> splitAddressRanges(const QString &text, bool lineBreaks)
{
    QList<Span> out;
    qsizetype start = 0;
    bool quoted = false;
    bool angled = false;
    bool escaped = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (escaped) {
            escaped = false;
        } else if (c == QLatin1Char('\\') && quoted) {
            escaped = true;
        } else if (c == QLatin1Char('"')) {
            quoted = !quoted;
        } else if (quoted) {
        } else if (c == QLatin1Char('<')) {
            angled = true;
        } else if (c == QLatin1Char('>')) {
            angled = false;
        } else if ((c == QLatin1Char(',') || c == QLatin1Char(';')
                    || (lineBreaks
                        && (c == QLatin1Char('\n') || c == QLatin1Char('\r')
                            || c == QLatin1Char('\t'))))
                   && !angled) {
            out.append(Span{start, i});
            start = i + 1;
        }
    }
    out.append(Span{start, text.size()});
    return out;
}

ParsedList parseAddressList(const QString &text)
{
    ParsedList out;
    const QList<Span> spans = splitAddressRanges(text);
    for (const Span &sp : spans) {
        // Go's strings.TrimSpace.
        const QString entry = text.mid(sp.start, sp.end - sp.start).trimmed();
        if (entry.isEmpty())
            continue;
        Address a;
        if (parseMailbox(entry, &a))
            out.addresses.append(a);
        else
            out.invalid.append(entry);
    }
    return out;
}

QString formatAddress(const Address &address)
{
    const QString name = address.name.trimmed();
    if (name.isEmpty())
        return address.address;
    bool special = false;
    for (const QChar c : name) {
        switch (c.unicode()) {
        case ',':
        case ';':
        case '<':
        case '>':
        case '"':
        case '\\':
            special = true;
            break;
        default:
            break;
        }
    }
    if (special) {
        QString escaped;
        for (const QChar c : name) {
            if (c == QLatin1Char('\\') || c == QLatin1Char('"'))
                escaped.append(QLatin1Char('\\'));
            escaped.append(c);
        }
        return QLatin1Char('"') + escaped + QLatin1String("\" <") + address.address
            + QLatin1Char('>');
    }
    return name + QLatin1String(" <") + address.address + QLatin1Char('>');
}

QString formatAddressList(const QList<Address> &addresses)
{
    QStringList parts;
    parts.reserve(addresses.size());
    for (const Address &a : addresses)
        parts.append(formatAddress(a));
    return parts.join(QLatin1String(", "));
}

} // namespace malachi::composeaddress
