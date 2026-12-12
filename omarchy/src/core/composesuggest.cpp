// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composesuggest.h"

#include "core/apimethods.h"
#include "core/composeaddress.h"
#include "core/rpcclient.h"

namespace malachi::composesuggest {

namespace {

bool blank(QChar c)
{
    return c == QLatin1Char(' ') || c == QLatin1Char('\t');
}

int characters(const QString &s)
{
    int n = 0;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s.at(i).isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate())
            ++i;
        ++n;
    }
    return n;
}

bool bidiOrInvisible(char32_t r)
{
    if ((r >= 0x202a && r <= 0x202e) || (r >= 0x2066 && r <= 0x2069) || r == 0x200e || r == 0x200f
        || r == 0x061c)
        return true;
    return r == 0xfeff || (r >= 0x200b && r <= 0x200d) || r == 0x2060 || r == 0x00ad;
}

} // namespace

TokenRange tokenAt(const QString &text, qsizetype caret)
{
    const qsizetype pos = qBound<qsizetype>(0, caret, text.size());
    const QList<composeaddress::Span> spans = composeaddress::splitAddressRanges(text);
    for (const composeaddress::Span &r : spans) {
        if (pos < r.start || pos > r.end)
            continue;
        qsizetype s = r.start;
        qsizetype e = r.end;
        while (s < e && blank(text.at(s)))
            ++s;
        while (e > s && blank(text.at(e - 1)))
            --e;
        return TokenRange{s, e, text.mid(s, e - s)};
    }
    return TokenRange{text.size(), text.size(), QString()};
}

Replaced replaceToken(const QString &text, qsizetype start, qsizetype end, const Address &address)
{
    QString insert = composeaddress::formatAddress(address);
    qsizetype i = end;
    while (i < text.size() && blank(text.at(i)))
        ++i;
    const QString rest = text.mid(i);
    if (!rest.startsWith(QLatin1Char(',')) && !rest.startsWith(QLatin1Char(';')))
        insert += QLatin1String(", ");
    const QString head = text.left(start) + insert;
    return Replaced{head + rest, head.size()};
}

qsizetype unitOffset(const QString &text, qsizetype chars)
{
    if (chars <= 0)
        return 0;
    qsizetype i = 0;
    for (qsizetype n = 0; n < chars; ++n) {
        if (i >= text.size())
            return text.size();
        if (text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate())
            ++i;
        ++i;
    }
    return i;
}

SuggestionSource suggestionSource(const Contact &contact)
{
    if (contact.source == QLatin1String(contactsource::AddressBook)
        || contact.source == QLatin1String(contactsource::Contacts))
        return SuggestionSource::AddressBook;
    return SuggestionSource::Recent;
}

QString suggestionTooltip(const Contact &contact, const Catalog &tr)
{
    if (contact.source == QLatin1String(contactsource::Contacts)) {
        // contacts.SuggestionTooltip with no account: the book alone.
        const QString book = cleanLine(contact.book, MaxContactFieldBytes);
        if (!book.isEmpty())
            return book;
        return tr.t(QStringLiteral("Address book"));
    }
    if (contact.source == QLatin1String(contactsource::AddressBook)) {
        if (!contact.book.isEmpty())
            return contact.book;
        // TRANSLATORS: tooltip of a recipient suggestion that came from a
        // system address book whose name is unknown.
        return tr.t(QStringLiteral("Address book"));
    }
    // TRANSLATORS: tooltip of a recipient suggestion that is an address
    // the user has written to before.
    return tr.t(QStringLiteral("Recently used"));
}

QString cleanLine(const QString &text, int maxBytes)
{
    QString out;
    bool space = false;
    const QList<uint> runes = text.toUcs4();
    for (const uint r : runes) {
        if (r == 0xfffd || bidiOrInvisible(r))
            continue;
        if (QChar::isSpace(r) || QChar::category(r) == QChar::Other_Control) {
            space = true;
            continue;
        }
        if (space && !out.isEmpty())
            out.append(QLatin1Char(' '));
        space = false;
        out.append(QString::fromUcs4(reinterpret_cast<const char32_t *>(&r), 1));
    }
    if (maxBytes > 0) {
        const QByteArray utf8 = out.toUtf8();
        if (utf8.size() > maxBytes) {
            qsizetype n = maxBytes;
            while (n > 0 && (static_cast<uchar>(utf8.at(n)) & 0xc0) == 0x80)
                --n;
            out = QString::fromUtf8(utf8.constData(), n);
        }
    }
    return out;
}

Suggestions::Suggestions(RpcClient *client, AccountOf account, QObject *parent)
    : QObject(parent), m_client(client), m_account(std::move(account))
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(DebounceMs);
    connect(&m_timer, &QTimer::timeout, this, [this] { search(m_pendingToken); });
}

void Suggestions::textChanged(const QString &text, qsizetype caret)
{
    m_timer.stop();
    m_text = text;
    m_caret = caret;
    const QString token = tokenAt(text, caret).token;
    if (characters(token) < MinChars) {
        hide();
        return;
    }
    m_pendingToken = token;
    m_timer.start();
}

// Asks the daemon for token and shows the answer, unless the row has moved
// on meanwhile. A failure is never shown: completion is a convenience, and
// the row still takes what is typed.
void Suggestions::search(const QString &token)
{
    const quint64 gen = ++m_gen;
    if (!m_client) {
        hide();
        return;
    }
    const QString account = m_account ? m_account() : QString();
    m_client->call(this, QString::fromLatin1(method::ContactSearch),
                   contactSearchParams(account, token, Limit, m_scope),
                   [this, gen, token](const CallResult &result) {
                       if (gen != m_gen)
                           return;
                       ContactSearchResult res;
                       if (!result.ok || !ContactSearchResult::fromJson(result.result, &res)) {
                           hide();
                           return;
                       }
                       if (tokenAt(m_text, m_caret).token != token)
                           return;
                       show(res.contacts);
                   });
}

void Suggestions::show(const QList<Contact> &contacts)
{
    m_contacts = contacts;
    if (contacts.isEmpty()) {
        hide();
        return;
    }
    // The first suggestion is selected, so Return takes it at once.
    m_selected = 0;
    m_visible = true;
    emit changed();
}

void Suggestions::hide()
{
    m_timer.stop();
    ++m_gen;
    if (!m_visible && m_contacts.isEmpty())
        return;
    m_visible = false;
    m_contacts.clear();
    m_selected = -1;
    emit changed();
}

void Suggestions::move(int delta)
{
    const int n = int(m_contacts.size());
    if (n == 0)
        return;
    const int i = m_selected < 0 ? 0 : m_selected;
    m_selected = ((i + delta) % n + n) % n;
    emit changed();
}

void Suggestions::select(int index)
{
    if (index < 0 || index >= m_contacts.size() || index == m_selected)
        return;
    m_selected = index;
    emit changed();
}

bool Suggestions::accept(int index, Address *out)
{
    if (index < 0 || index >= m_contacts.size())
        return false;
    const Contact c = m_contacts.at(index);
    hide();
    if (out)
        *out = Address{c.name, c.address};
    return true;
}

} // namespace malachi::composesuggest
