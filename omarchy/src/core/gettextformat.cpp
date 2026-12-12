// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/gettextformat.h"

#include <algorithm>

namespace malachi {

namespace {

struct Directive {
    bool literal = false; // %%
    bool complete = false;
    int index = 0; // 1-based argument, 0 when it takes the next one
    bool zero = false;
    bool left = false;
    int width = 0;
    int precision = -1;
    QChar verb;
    qsizetype end = 0; // the position after the directive
};

// Up to four digits; more is no width, index or precision anyone wrote.
bool number(QStringView text, qsizetype *at, int *out) {
    const qsizetype start = *at;
    int value = 0;
    while (*at < text.size() && text[*at] >= u'0' && text[*at] <= u'9' && *at - start < 4)
        value = value * 10 + (text[(*at)++].unicode() - u'0');
    *out = value;
    return *at > start;
}

// The directive that starts at the '%' at `at`.
Directive scan(QStringView text, qsizetype at) {
    Directive d;
    qsizetype i = at + 1;
    if (i < text.size() && text[i] == u'%') {
        d.literal = d.complete = true;
        d.end = i + 1;
        return d;
    }
    // %2$s
    {
        qsizetype j = i;
        int n = 0;
        if (number(text, &j, &n) && j < text.size() && text[j] == u'$') {
            d.index = n;
            i = j + 1;
        }
    }
    for (; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == u'0')
            d.zero = true;
        else if (c == u'-')
            d.left = true;
        else if (c != u'+' && c != u' ' && c != u'#')
            break;
    }
    number(text, &i, &d.width);
    if (i < text.size() && text[i] == u'.') {
        ++i;
        d.precision = 0;
        number(text, &i, &d.precision);
    }
    // %[2]s
    if (i < text.size() && text[i] == u'[') {
        qsizetype j = i + 1;
        int n = 0;
        if (number(text, &j, &n) && j < text.size() && text[j] == u']') {
            d.index = n;
            i = j + 1;
        }
    }
    if (i < text.size() && text[i].isLetter()) {
        d.verb = text[i];
        d.complete = true;
        ++i;
    }
    d.end = i;
    return d;
}

QString render(const Directive &d, const QVariant &arg) {
    QString text;
    switch (d.verb.unicode()) {
    case u'f': case u'F': case u'e': case u'g':
        text = QString::number(arg.toDouble(), d.verb == u'F' ? 'f' : char(d.verb.unicode()),
                               d.precision < 0 ? 6 : d.precision);
        break;
    case u'x':
        text = QString::number(arg.toLongLong(), 16);
        break;
    case u'c':
        text = arg.typeId() == QMetaType::QString ? arg.toString().left(1) : QString(QChar(arg.toUInt()));
        break;
    case u'q':
        text = u'"' + arg.toString() + u'"';
        break;
    default:
        text = arg.toString();
        if (d.verb == u's' && d.precision >= 0)
            text.truncate(d.precision);
        break;
    }
    if (text.size() < d.width) {
        if (d.left)
            text = text.leftJustified(d.width);
        else if (d.zero && d.verb != u's')
            text = text.startsWith(u'-') ? u'-' + text.mid(1).rightJustified(d.width - 1, u'0')
                                         : text.rightJustified(d.width, u'0');
        else
            text = text.rightJustified(d.width);
    }
    return text;
}

} // namespace

QString GettextFormat::format(const QString &pattern, const QVariantList &args) {
    const QStringView text(pattern);
    QString out;
    out.reserve(pattern.size() + 16);
    int next = 1;
    qsizetype i = 0;
    while (i < text.size()) {
        const qsizetype percent = text.indexOf(u'%', i);
        if (percent < 0) {
            out += text.mid(i);
            break;
        }
        out += text.mid(i, percent - i);
        const Directive d = scan(text, percent);
        i = d.end;
        if (d.literal) {
            out += u'%';
            continue;
        }
        if (!d.complete) {
            out += QStringLiteral("%!(NOVERB)");
            continue;
        }
        const int index = d.index > 0 ? d.index : next;
        next = index + 1;
        if (index > args.size())
            out += QStringLiteral("%!") + d.verb + QStringLiteral("(MISSING)");
        else
            out += render(d, args.at(index - 1));
    }
    return out;
}

QStringList GettextFormat::directives(const QString &pattern) {
    const QStringView text(pattern);
    QStringList found;
    int next = 1;
    for (qsizetype i = text.indexOf(u'%'); i >= 0; i = text.indexOf(u'%', i)) {
        const Directive d = scan(text, i);
        i = d.end;
        if (d.literal)
            continue;
        if (!d.complete) {
            found << QStringLiteral("NOVERB");
            continue;
        }
        const int index = d.index > 0 ? d.index : next;
        next = index + 1;
        found << QString::number(index) + u':' + d.verb;
    }
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    return found;
}

} // namespace malachi
