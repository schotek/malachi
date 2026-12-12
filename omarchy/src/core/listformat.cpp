// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/widget/format.go (the pure formatting of the message
// list) and ui/internal/widget/highlight.go.

#include "core/listformat.h"

#include "core/gettextformat.h"

#include <QSet>
#include <QStringList>
#include <QTimeZone>

#include <algorithm>

namespace malachi {
namespace listformat {

namespace {

// strings.ToLower: the simple lower-case mapping of each code point (not
// QString::toLower, whose full mapping may change the length).
QString lowerSimple(const QString &s) {
    QString out;
    out.reserve(s.size());
    const QList<uint> points = s.toUcs4();
    for (uint cp : points) {
        const char32_t lower = QChar::toLower(char32_t(cp));
        out.append(QChar::fromUcs4(lower));
    }
    return out;
}

// sizeNumber: v with one decimal below 100 and none from there, with the
// translated decimal separator.
QString sizeNumber(const Catalog &tr, double v) {
    const int prec = v >= 99.95 ? 0 : 1;
    QString s = QString::number(v, 'f', prec);
    const qsizetype dot = s.indexOf(u'.');
    if (dot >= 0) {
        // TRANSLATORS: the decimal separator of numbers such as file sizes
        // ("41.1 kB"); "," in Czech.
        s.replace(dot, 1, tr.c(QStringLiteral("decimal separator"), QStringLiteral(".")));
    }
    return s;
}

// A number of a strftime directive: `width` digits padded with `pad`,
// which a flag of the directive overrides ('-' none, '_' spaces, '0'
// zeros).
QString number(qint64 value, int width, QChar pad, QChar flag) {
    if (flag == u'-')
        width = 0;
    else if (flag == u'_')
        pad = u' ';
    else if (flag == u'0')
        pad = u'0';
    const bool negative = value < 0;
    QString digits = QString::number(negative ? -value : value);
    if (negative && pad != u'0')
        digits.prepend(u'-');
    QString out = digits.rightJustified(negative && pad == u'0' ? width - 1 : width, pad);
    if (negative && pad == u'0')
        out.prepend(u'-');
    return out;
}

} // namespace

QString displayName(const Address &a) {
    const QString name = a.name.trimmed();
    if (!name.isEmpty())
        return name;
    return a.address.trimmed();
}

QString formatAddress(const Address &a) {
    const QString name = a.name.trimmed();
    const QString addr = a.address.trimmed();
    if (name.isEmpty())
        return addr;
    if (addr.isEmpty())
        return name;
    return name + QStringLiteral(" <") + addr + QStringLiteral(">");
}

QString formatParticipants(const Catalog &tr, const QList<Address> &list) {
    QSet<QString> seen;
    seen.reserve(list.size());
    QStringList names;
    names.reserve(list.size());
    for (const Address &a : list) {
        QString key = lowerSimple(a.address.trimmed());
        if (key.isEmpty())
            key = QStringLiteral("name:") + lowerSimple(a.name.trimmed());
        if (key == QLatin1String("name:") || seen.contains(key))
            continue;
        seen.insert(key);
        names.append(displayName(a));
    }
    // TRANSLATORS: put between the names of a conversation's participants ("Alice, Bob").
    return names.join(tr.c(QStringLiteral("participant list separator"), QStringLiteral(", ")));
}

QString threadCountText(int n) {
    if (n < 2)
        return QString();
    return QString::number(n);
}

QString strftime(const QDateTime &t, const QString &format, const QLocale &locale) {
    if (!t.isValid())
        return QString();
    const QDate date = t.date();
    const QTime time = t.time();
    QString out;
    out.reserve(format.size() + 16);
    const qsizetype n = format.size();
    qsizetype i = 0;
    while (i < n) {
        const QChar c = format.at(i);
        if (c != u'%') {
            out.append(c);
            ++i;
            continue;
        }
        const qsizetype start = i;
        ++i;
        QChar flag;
        bool upper = false;
        while (i < n && (format.at(i) == u'-' || format.at(i) == u'_' || format.at(i) == u'0' || format.at(i) == u'^')) {
            if (format.at(i) == u'^')
                upper = true;
            else
                flag = format.at(i);
            ++i;
        }
        bool alternative = false; // O: the standalone month name
        if (i < n && (format.at(i) == u'E' || format.at(i) == u'O')) {
            alternative = format.at(i) == u'O';
            ++i;
        }
        if (i >= n) {
            // The format ends inside a directive.
            out.append(QStringView(format).mid(start));
            break;
        }
        const char16_t conv = format.at(i).unicode();
        ++i;
        QString text;
        bool known = true;
        const int hour12 = time.hour() % 12 == 0 ? 12 : time.hour() % 12;
        switch (conv) {
        case u'a':
            text = locale.dayName(date.dayOfWeek(), QLocale::ShortFormat);
            break;
        case u'A':
            text = locale.dayName(date.dayOfWeek(), QLocale::LongFormat);
            break;
        case u'b':
        case u'h':
            text = alternative ? locale.standaloneMonthName(date.month(), QLocale::ShortFormat)
                               : locale.monthName(date.month(), QLocale::ShortFormat);
            break;
        case u'B':
            text = alternative ? locale.standaloneMonthName(date.month(), QLocale::LongFormat)
                               : locale.monthName(date.month(), QLocale::LongFormat);
            break;
        case u'C':
            text = number(date.year() / 100, 2, u'0', flag);
            break;
        case u'd':
            text = number(date.day(), 2, u'0', flag);
            break;
        case u'e':
            text = number(date.day(), 2, u' ', flag);
            break;
        case u'D':
            text = number(date.month(), 2, u'0', QChar()) + u'/' + number(date.day(), 2, u'0', QChar()) + u'/'
                 + number(date.year() % 100, 2, u'0', QChar());
            break;
        case u'F':
            text = number(date.year(), 0, u'0', QChar()) + u'-' + number(date.month(), 2, u'0', QChar()) + u'-'
                 + number(date.day(), 2, u'0', QChar());
            break;
        case u'H':
            text = number(time.hour(), 2, u'0', flag);
            break;
        case u'I':
            text = number(hour12, 2, u'0', flag);
            break;
        case u'j':
            text = number(date.dayOfYear(), 3, u'0', flag);
            break;
        case u'k':
            text = number(time.hour(), 2, u' ', flag);
            break;
        case u'l':
            text = number(hour12, 2, u' ', flag);
            break;
        case u'm':
            text = number(date.month(), 2, u'0', flag);
            break;
        case u'M':
            text = number(time.minute(), 2, u'0', flag);
            break;
        case u'n':
            text = QStringLiteral("\n");
            break;
        case u'p':
            text = locale.toUpper(time.hour() < 12 ? locale.amText() : locale.pmText());
            break;
        case u'P':
            text = locale.toLower(time.hour() < 12 ? locale.amText() : locale.pmText());
            break;
        case u'R':
            text = number(time.hour(), 2, u'0', QChar()) + u':' + number(time.minute(), 2, u'0', QChar());
            break;
        case u's':
            text = QString::number(t.toSecsSinceEpoch());
            break;
        case u'S':
            text = number(time.second(), 2, u'0', flag);
            break;
        case u't':
            text = QStringLiteral("\t");
            break;
        case u'T':
            text = number(time.hour(), 2, u'0', QChar()) + u':' + number(time.minute(), 2, u'0', QChar()) + u':'
                 + number(time.second(), 2, u'0', QChar());
            break;
        case u'u':
            text = number(date.dayOfWeek(), 1, u'0', flag);
            break;
        case u'w':
            text = number(date.dayOfWeek() % 7, 1, u'0', flag);
            break;
        case u'y':
            text = number(date.year() % 100, 2, u'0', flag);
            break;
        case u'Y':
            text = number(date.year(), 0, u'0', flag);
            break;
        case u'z': {
            const int offset = t.offsetFromUtc();
            const int minutes = (offset < 0 ? -offset : offset) / 60;
            text = (offset < 0 ? u'-' : u'+') + number(minutes / 60, 2, u'0', QChar())
                 + number(minutes % 60, 2, u'0', QChar());
            break;
        }
        case u'Z':
            text = t.timeZoneAbbreviation();
            break;
        case u'%':
            text = QStringLiteral("%");
            break;
        default:
            known = false;
            break;
        }
        if (!known) {
            out.append(QStringView(format).mid(start, i - start));
            continue;
        }
        out.append(upper ? locale.toUpper(text) : text);
    }
    return out;
}

QString formatDate(const Catalog &tr, const QLocale &locale, const QDateTime &t, const QDateTime &now) {
    if (!t.isValid())
        return QString();
    const QDateTime local = now.isValid() ? t.toTimeZone(now.timeZone()) : t;
    const QDate td = local.date();
    const QDate nd = now.date();
    if (td == nd)
        return formatTime(tr, locale, local);
    if (td.year() == nd.year()) {
        // TRANSLATORS: strftime format for a date in the current year in
        // the message list, e.g. "2 Sep".
        return strftime(local, tr.t(QStringLiteral("%-d %b")), locale);
    }
    // TRANSLATORS: strftime format for a date in another year in the
    // message list, e.g. "2025-09-02".
    return strftime(local, tr.t(QStringLiteral("%Y-%m-%d")), locale);
}

QString formatTime(const Catalog &tr, const QLocale &locale, const QDateTime &t) {
    // TRANSLATORS: strftime format for a time of day, e.g. "15:04".
    return strftime(t, tr.t(QStringLiteral("%H:%M")), locale);
}

QString formatDateTime(const Catalog &tr, const QLocale &locale, const QDateTime &t) {
    // TRANSLATORS: strftime format for a full date and time, e.g.
    // "Wed, 2 Sep 2026 at 15:04".
    return strftime(t, tr.t(QStringLiteral("%a, %-d %b %Y at %H:%M")), locale);
}

QString formatSize(const Catalog &tr, qint64 n) {
    if (n < 1000) {
        // TRANSLATORS: file size in bytes.
        return tr.t(QStringLiteral("%d B"), {QVariant::fromValue(n)});
    }
    const double v = double(n);
    if (n >= 999500000) {
        // TRANSLATORS: file size in gigabytes; %s is the number with its
        // decimal separator, e.g. "1.5".
        return tr.t(QStringLiteral("%s GB"), {sizeNumber(tr, v / 1e9)});
    }
    if (n >= 999500) {
        // TRANSLATORS: file size in megabytes; %s is the number with its
        // decimal separator, e.g. "7.2".
        return tr.t(QStringLiteral("%s MB"), {sizeNumber(tr, v / 1e6)});
    }
    // TRANSLATORS: file size in kilobytes; %s is the number with its
    // decimal separator, e.g. "41.1".
    return tr.t(QStringLiteral("%s kB"), {sizeNumber(tr, v / 1e3)});
}

QString attachmentSummary(const Catalog &tr, int count, qint64 total) {
    const QString files = tr.n(QStringLiteral("%d attachment"), QStringLiteral("%d attachments"), count);
    // TRANSLATORS: the line over the attachments of a message: the number
    // of attachments and their total size, e.g. "2 attachments · 255 kB".
    return GettextFormat::format(tr.c(QStringLiteral("attachment summary"), QStringLiteral("%s · %s")),
                                 {files, formatSize(tr, total)});
}

QList<MatchRange> validRanges(const QByteArray &utf8, const QList<MatchRange> &ranges) {
    const qsizetype size = utf8.size();
    // utf8.RuneStart: not a continuation byte.
    const auto boundary = [&](qsizetype i) { return i == size || (uchar(utf8.at(i)) & 0xC0) != 0x80; };
    QList<MatchRange> out;
    out.reserve(ranges.size());
    for (const MatchRange &r : ranges) {
        if (r.start < 0 || r.start >= r.end || r.end > size || !boundary(r.start) || !boundary(r.end))
            continue;
        out.append(r);
    }
    std::stable_sort(out.begin(), out.end(), [](const MatchRange &a, const MatchRange &b) { return a.start < b.start; });
    QList<MatchRange> kept;
    int end = -1;
    for (const MatchRange &r : std::as_const(out)) {
        if (r.start < end)
            continue;
        kept.append(r);
        end = r.end;
        if (kept.size() == MaxHighlights)
            break;
    }
    return kept;
}

QList<Utf16Range> highlightRanges(const QString &text, const QList<MatchRange> &byteRanges) {
    QList<Utf16Range> out;
    if (byteRanges.isEmpty())
        return out;
    // A text with a lone surrogate has no UTF-8 the daemon could have
    // counted bytes of (its JSON never holds one): nothing is highlighted.
    const qsizetype n = text.size();
    for (qsizetype k = 0; k < n; ++k) {
        const char16_t u = text.at(k).unicode();
        if (QChar::isHighSurrogate(u) && k + 1 < n && QChar::isLowSurrogate(text.at(k + 1).unicode())) {
            ++k;
            continue;
        }
        if (QChar::isSurrogate(u))
            return out;
    }
    const QList<MatchRange> valid = validRanges(text.toUtf8(), byteRanges);
    if (valid.isEmpty())
        return out;
    // One walk over the text: the UTF-16 offset of each byte offset the
    // ranges name, which are sorted and do not overlap.
    QList<int> wanted;
    wanted.reserve(valid.size() * 2);
    for (const MatchRange &r : valid)
        wanted << r.start << r.end;
    QList<int> units;
    units.reserve(wanted.size());
    qsizetype next = 0;
    qsizetype bytes = 0;
    qsizetype i = 0;
    while (next < wanted.size()) {
        while (next < wanted.size() && wanted.at(next) == bytes) {
            units.append(int(i));
            ++next;
        }
        if (i >= n || next >= wanted.size())
            break;
        if (wanted.at(next) < bytes)
            return {}; // not a boundary of this text after all
        const char16_t u = text.at(i).unicode();
        if (QChar::isHighSurrogate(u)) {
            bytes += 4;
            i += 2;
        } else {
            bytes += u < 0x80 ? 1 : u < 0x800 ? 2 : 3;
            i += 1;
        }
    }
    if (units.size() != wanted.size())
        return {};
    out.reserve(valid.size());
    for (qsizetype k = 0; k + 1 < units.size(); k += 2) {
        const int start = units.at(k);
        const int length = units.at(k + 1) - start;
        if (length > 0)
            out.append(Utf16Range{start, length});
    }
    return out;
}

} // namespace listformat
} // namespace malachi
