// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composequoted.h"

#include <cmath>

namespace malachi::composequoted {

QString quoteHeading(const QString &attribution, const QString &fallback)
{
    QString who = attribution.trimmed();
    for (qsizetype i = 0; i < who.size(); ++i) {
        if (who.at(i) == QLatin1Char('\r') || who.at(i) == QLatin1Char('\n')) {
            who = who.left(i);
            break;
        }
    }
    who = who.trimmed();
    qsizetype a = 0;
    qsizetype b = who.size();
    while (a < b && who.at(a) == QLatin1Char('-'))
        ++a;
    while (b > a && who.at(b - 1) == QLatin1Char('-'))
        --b;
    who = who.mid(a, b - a).trimmed();
    if (who.endsWith(QLatin1Char(':')))
        who.chop(1);
    who = who.trimmed();
    return who.isEmpty() ? fallback : who;
}

QString heading(const QString &attribution, const Catalog &tr)
{
    // TRANSLATORS: Heading of the panel under the compose window's editor that shows the message being replied to or forwarded.
    return quoteHeading(attribution, tr.t(QStringLiteral("Quoted Message")));
}

QString includeLabel(ComposeMode mode, const Catalog &tr)
{
    if (mode == ComposeMode::Forward) {
        // TRANSLATORS: A checkbox in the compose window: whether the forward includes the forwarded message.
        return tr.t(QStringLiteral("Include in Forward"));
    }
    // TRANSLATORS: A checkbox in the compose window: whether the reply includes the quoted message.
    return tr.t(QStringLiteral("Include in Reply"));
}

int quoteHeight(int user, double content, int pane, int room)
{
    int want = user;
    if (want <= 0) {
        int limit = int(QuoteShare * double(pane));
        if (limit < QuoteMinimum)
            limit = QuoteMinimum;
        want = int(std::ceil(content));
        if (want > limit)
            want = limit;
    }
    if (want < QuoteMinimum)
        want = QuoteMinimum;
    if (want > room)
        want = room;
    if (want < 0)
        want = 0;
    return want;
}

} // namespace malachi::composequoted
