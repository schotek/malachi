// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/maildate/groups.go.

#include "core/maildate.h"

#include <QDate>
#include <QTimeZone>

namespace malachi {
namespace maildate {

namespace {

// time.Weekday of a date: 0 = Sunday.
int weekday(const QDate &date) {
    return date.dayOfWeek() % 7;
}

// strconv.Atoi: an optional sign and decimal digits, nothing else.
bool atoi(const QString &text, int *out) {
    qsizetype i = 0;
    if (i < text.size() && (text[i] == QLatin1Char('+') || text[i] == QLatin1Char('-')))
        i++;
    if (i == text.size())
        return false;
    for (qsizetype j = i; j < text.size(); j++) {
        const char16_t c = text[j].unicode();
        if (c < u'0' || c > u'9')
            return false;
    }
    bool ok = false;
    *out = text.toInt(&ok, 10);
    return ok;
}

// time.Parse("20060102", …): eight digits of a date that exists.
QDate parseAnchor(const QString &text) {
    if (text.size() != 8)
        return QDate();
    for (const QChar c : text) {
        if (c.unicode() < u'0' || c.unicode() > u'9')
            return QDate();
    }
    return QDate(text.left(4).toInt(), text.mid(4, 2).toInt(), text.mid(6, 2).toInt());
}

// strings.Trim(v, "\"").
QString trimQuotes(const QString &value) {
    qsizetype from = 0;
    qsizetype to = value.size();
    while (from < to && value[from] == QLatin1Char('"'))
        from++;
    while (to > from && value[to - 1] == QLatin1Char('"'))
        to--;
    return value.mid(from, to - from);
}

} // namespace

QString Group::title(const Catalog &tr) const {
    switch (kind) {
    case Kind::Flagged:
        return tr.t(QStringLiteral("Flagged"));
    case Kind::Today:
        return tr.t(QStringLiteral("Today"));
    case Kind::Yesterday:
        return tr.t(QStringLiteral("Yesterday"));
    case Kind::ThisWeek:
        return tr.t(QStringLiteral("This week"));
    case Kind::LastWeek:
        return tr.t(QStringLiteral("Last week"));
    case Kind::ThisMonth:
        return tr.t(QStringLiteral("This month"));
    case Kind::LastMonth:
        return tr.t(QStringLiteral("Last month"));
    case Kind::ThisYear:
        return tr.t(QStringLiteral("This year"));
    case Kind::OlderYear:
        break;
    }
    return QString::number(year);
}

Group containing(const QDateTime &date, const QDateTime &now, int firstDay) {
    const QTimeZone zone = now.timeZone();
    const QDate today = now.date();
    const QDate week = today.addDays(-(((weekday(today) - firstDay + 7) % 7)));
    const QDate month(today.year(), today.month(), 1);
    const struct {
        QDate start;
        Kind kind;
    } boundaries[] = {
        {today, Kind::Today},
        {today.addDays(-1), Kind::Yesterday},
        {week, Kind::ThisWeek},
        {week.addDays(-7), Kind::LastWeek},
        {month, Kind::ThisMonth},
        {month.addMonths(-1), Kind::LastMonth},
        {QDate(today.year(), 1, 1), Kind::ThisYear},
    };
    if (date.isValid()) {
        for (const auto &b : boundaries) {
            // The first moment of the day in now's zone, also where the
            // clocks skip midnight.
            if (date >= b.start.startOfDay(zone))
                return Group{b.kind, 0};
        }
        return Group{Kind::OlderYear, date.toTimeZone(zone).date().year()};
    }
    return Group{Kind::OlderYear, 0};
}

int firstWeekday(const QString &output) {
    QHash<QString, QString> values;
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq >= 0)
            values.insert(line.left(eq), trimQuotes(line.mid(eq + 1)));
    }
    int first = 0;
    const bool ok = atoi(values.value(QStringLiteral("first_weekday")), &first);
    const QDate anchor = parseAnchor(values.value(QStringLiteral("week-1stday")));
    if (!ok || !anchor.isValid() || first < 1 || first > 7)
        return Monday;
    return (weekday(anchor) + first - 1) % 7;
}

} // namespace maildate
} // namespace malachi
