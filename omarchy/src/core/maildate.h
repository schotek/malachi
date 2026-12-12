// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/maildate/groups.go. Swift:
// macos/Sources/MalachiCore (MailDateGroups).
//
// Projects the rows of a message list into collapsible sections (Flagged,
// Today, Yesterday, This week, …, a year) without changing the order of
// the messages under them.
//
// Days are the days of the time zone of `now` (QDateTime::timeZone), as
// the Go code works in now's location: pass a `now` that carries the
// user's zone. A weekday is an int as Go's time.Weekday: 0 = Sunday,
// 1 = Monday, … 6 = Saturday.
#pragma once

#include "core/catalog.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

namespace malachi {
namespace maildate {

// time.Weekday values.
inline constexpr int Sunday = 0;
inline constexpr int Monday = 1;
inline constexpr int Tuesday = 2;
inline constexpr int Wednesday = 3;
inline constexpr int Thursday = 4;
inline constexpr int Friday = 5;
inline constexpr int Saturday = 6;

enum class Kind { Flagged, Today, Yesterday, ThisWeek, LastWeek, ThisMonth, LastMonth, ThisYear, OlderYear };

// A section: its kind and, for OlderYear, the year.
struct Group {
    Kind kind = Kind::Flagged;
    int year = 0;

    bool operator==(const Group &o) const { return kind == o.kind && year == o.year; }
    bool operator!=(const Group &o) const { return !(*this == o); }

    // The section's heading; a year is its number, untranslated.
    QString title(const Catalog &tr) const;
};

// The group of a message dated `date`, seen at `now` in a week that starts
// on firstDay (0 = Sunday … 6 = Saturday; other values count modulo 7 as
// the Go arithmetic does). The first boundary at or before the date wins,
// in the order today, yesterday, this week, last week, this month, last
// month, this year; a date before them all is OlderYear with its year in
// now's zone. A date after now is Today. An invalid date is OlderYear with
// year 0 (Go's zero time is year 1; a QDateTime has no such value).
Group containing(const QDateTime &date, const QDateTime &now, int firstDay);

// A row of the list: its key, date, whether it is flagged, and whether it
// is a member of the conversation row before it (an expanded thread).
template <typename K>
struct Row {
    K key;
    QDateTime date;
    bool flagged = false;
    bool member = false;
};

template <typename K>
struct Section {
    Group group;
    QList<K> keys;

    bool operator==(const Section &o) const { return group == o.group && keys == o.keys; }
    bool operator!=(const Section &o) const { return !(*this == o); }
};

// The sections of rows in the order their first row appears, the keys of
// each in list order. Expanded members stay with their parent (a member
// that is the first row has none and is grouped by itself), and the
// Flagged section, when there is one, comes first.
template <typename K>
QList<Section<K>> sections(const QList<Row<K>> &rows, const QDateTime &now, int firstDay) {
    QList<Section<K>> out;
    QHash<quint64, qsizetype> index;
    const auto id = [](const Group &g) { return (quint64(g.kind) << 32) | quint32(g.year); };
    const Group flaggedGroup{Kind::Flagged, 0};
    Group parent;
    for (qsizetype i = 0; i < rows.size(); i++) {
        const Row<K> &row = rows[i];
        Group group = containing(row.date, now, firstDay);
        if (row.flagged)
            group = flaggedGroup;
        if (row.member && i > 0)
            group = parent;
        else
            parent = group;
        auto it = index.constFind(id(group));
        qsizetype at;
        if (it == index.constEnd()) {
            at = out.size();
            index.insert(id(group), at);
            out.append(Section<K>{group, {}});
        } else {
            at = *it;
        }
        out[at].keys.append(row.key);
    }
    const auto it = index.constFind(id(flaggedGroup));
    if (it != index.constEnd() && *it > 0)
        out.move(*it, 0);
    return out;
}

// Reads glibc's `locale -k LC_TIME`. Its first_weekday is relative to
// week-1stday (usually Sunday 19971130, sometimes Monday 19971201), not an
// ISO weekday. Output without usable values gives Monday.
int firstWeekday(const QString &output);

} // namespace maildate
} // namespace malachi
