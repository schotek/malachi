// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/recipienttokens.h"

#include "core/composeaddress.h"

namespace malachi::recipients {

namespace {

using composeaddress::Span;

bool isBidi(char32_t r)
{
    return (r >= 0x202a && r <= 0x202e) || (r >= 0x2066 && r <= 0x2069) || r == 0x200e
        || r == 0x200f || r == 0x061c;
}

// Unicode white space, the list of the Go code.
bool isSpace(char32_t r)
{
    return (r >= 9 && r <= 13) || r == 32 || r == 0x85 || r == 0xa0 || r == 0x1680
        || (r >= 0x2000 && r <= 0x200a) || r == 0x2028 || r == 0x2029 || r == 0x202f
        || r == 0x205f || r == 0x3000;
}

// Every character of the lists above is in the BMP, so units are enough.
QString trimLeft(const QString &s)
{
    qsizetype i = 0;
    while (i < s.size() && isSpace(s.at(i).unicode()))
        ++i;
    return s.mid(i);
}

QString trim(const QString &s)
{
    qsizetype i = 0;
    while (i < s.size() && isSpace(s.at(i).unicode()))
        ++i;
    qsizetype j = s.size();
    while (j > i && isSpace(s.at(j - 1).unicode()))
        --j;
    return s.mid(i, j - i);
}

// s limited to n bytes of UTF-8, on a character boundary.
QString cut(const QString &s, qsizetype n)
{
    const QByteArray utf8 = s.toUtf8();
    if (utf8.size() <= n)
        return s;
    while (n > 0 && (static_cast<uchar>(utf8.at(n)) & 0xc0) == 0x80)
        --n;
    return QString::fromUtf8(utf8.constData(), n);
}

QString piece(const QString &text, const Span &sp)
{
    return text.mid(sp.start, sp.end - sp.start);
}

// Makes a token of every non-empty entry of text in spans. When capped and
// MaxTokens is reached it stops and returns the index of the first entry
// left; -1 when all were taken.
template <typename AddEntry>
qsizetype splitInto(const QList<Token> &items, const QString &text, const QList<Span> &spans,
                    qsizetype count, bool capped, AddEntry addEntry)
{
    for (qsizetype i = 0; i < count; ++i) {
        const QString raw = trim(sanitize(piece(text, spans.at(i))));
        if (raw.isEmpty())
            continue;
        if (capped && items.size() >= MaxTokens)
            return i;
        addEntry(raw);
    }
    return -1;
}

} // namespace

QString stripBidi(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        if (!isBidi(c.unicode()))
            out.append(c);
    }
    return out;
}

QString sanitize(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        const ushort u = c.unicode();
        if (u == '\t' || u == '\n' || u == '\r')
            out.append(QLatin1Char(' '));
        else if (u < 0x20 || u == 0x7f || u == 0x2028 || u == 0x2029)
            continue;
        else
            out.append(c);
    }
    return out;
}

QString Token::label() const
{
    if (!address)
        return stripBidi(raw);
    const QString name = address->name.trimmed();
    if (!name.isEmpty())
        return stripBidi(name);
    return stripBidi(address->address);
}

QString Token::tooltip() const
{
    if (!address)
        return stripBidi(raw);
    return stripBidi(composeaddress::formatAddress(*address));
}

void Tokens::addEntry(const QString &raw)
{
    Address a;
    if (composeaddress::parseMailbox(raw, &a))
        m_items.append(Token{raw, a});
    else
        m_items.append(Token{raw, std::nullopt});
}

Tokens Tokens::fromText(const QString &input)
{
    Tokens t;
    const QString text = sanitize(input);
    const QList<Span> spans = composeaddress::splitAddressRanges(text);
    const qsizetype i = splitInto(t.m_items, text, spans, spans.size(), true,
                                  [&t](const QString &raw) { t.addEntry(raw); });
    if (i >= 0)
        t.m_pending = trimLeft(text.mid(spans.at(i).start));
    return t;
}

Resolved Tokens::resolved() const
{
    Tokens c = *this;
    c.commit();
    Resolved out;
    for (const Token &tok : std::as_const(c.m_items)) {
        if (tok.address)
            out.addresses.append(*tok.address);
        else
            out.invalid.append(tok.raw);
    }
    return out;
}

bool Tokens::hasInvalid() const
{
    for (const Token &tok : m_items) {
        if (!tok.valid())
            return true;
    }
    return false;
}

QString Tokens::text() const
{
    QStringList parts;
    parts.reserve(m_items.size() + 1);
    for (const Token &tok : m_items)
        parts.append(tok.address ? composeaddress::formatAddress(*tok.address) : tok.raw);
    const QString p = trim(m_pending);
    if (!p.isEmpty())
        parts.append(p);
    return parts.join(QLatin1String(", "));
}

bool Tokens::setPending(const QString &input)
{
    const QString text = sanitize(input);
    const QList<Span> spans = composeaddress::splitAddressRanges(text);
    if (spans.size() > 1) {
        const qsizetype i = splitInto(m_items, text, spans, spans.size() - 1, true,
                                      [this](const QString &raw) { addEntry(raw); });
        if (i >= 0) {
            m_pending = trimLeft(text.mid(spans.at(i).start));
            return true;
        }
        m_pending = trimLeft(text.mid(spans.last().start));
        fold();
        return true;
    }
    m_pending = text;
    return fold();
}

// A pending bare addr-spec that ends in white space becomes a token.
bool Tokens::fold()
{
    if (m_pending.isEmpty() || !isSpace(m_pending.back().unicode())
        || m_items.size() >= MaxTokens)
        return false;
    const QString raw = trim(m_pending);
    Address a;
    if (!composeaddress::parseMailbox(raw, &a) || !a.name.isEmpty()
        || raw.contains(QLatin1Char('<')))
        return false;
    m_pending.clear();
    m_items.append(Token{raw, a});
    return true;
}

bool Tokens::commit()
{
    const QString text = sanitize(m_pending);
    m_pending.clear();
    const qsizetype n = m_items.size();
    const QList<Span> spans = composeaddress::splitAddressRanges(text);
    splitInto(m_items, text, spans, spans.size(), false,
              [this](const QString &raw) { addEntry(raw); });
    return m_items.size() != n;
}

void Tokens::add(const Address &address)
{
    m_pending.clear();
    Address a = address;
    a.name = sanitize(a.name).trimmed();
    m_items.append(Token{composeaddress::formatAddress(a), a});
}

void Tokens::remove(qsizetype index)
{
    if (index < 0 || index >= m_items.size())
        return;
    m_items.removeAt(index);
}

QString Tokens::edit(qsizetype index)
{
    if (index < 0 || index >= m_items.size())
        return m_pending;
    commit();
    const Token tok = m_items.at(index);
    remove(index);
    m_pending = tok.address ? composeaddress::formatAddress(*tok.address) : tok.raw;
    return m_pending;
}

void Tokens::paste(const QString &text)
{
    qsizetype room = MaxInput - m_pending.toUtf8().size();
    if (room < 0)
        room = 0;
    const QString all = m_pending + cut(text, room);
    const QList<Span> sp = composeaddress::splitAddressRanges(all, true);
    if (sp.size() <= 1) {
        setPending(all);
        return;
    }
    m_pending.clear();
    // Line breaks separate here, so the text is split with them still in.
    const qsizetype i = splitInto(m_items, all, sp, sp.size(), true,
                                  [this](const QString &raw) { addEntry(raw); });
    if (i >= 0) {
        // Line breaks and tabs were separators: the rest keeps commas.
        QStringList rest;
        for (qsizetype k = i; k < sp.size(); ++k) {
            const QString raw = trim(sanitize(piece(all, sp.at(k))));
            if (!raw.isEmpty())
                rest.append(raw);
        }
        m_pending = rest.join(QLatin1String(", "));
    }
}

} // namespace malachi::recipients
