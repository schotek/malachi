// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/notiftext.h"

#include "core/jiratexts.h"
#include "core/listformat.h"

namespace malachi {
namespace notiftext {

QString capped(const QString &text, int maxBytes) {
    const QByteArray bytes = text.toUtf8();
    if (bytes.size() <= maxBytes)
        return text;
    // strings.ToValidUTF8(body[:max], ""): a character the cut went
    // through is dropped whole.
    int cut = qMax(0, maxBytes);
    while (cut > 0 && (uchar(bytes.at(cut)) & 0xC0) == 0x80)
        cut--;
    return QString::fromUtf8(bytes.left(cut)) + QChar(0x2026);
}

QString issueLine(const IssueInfo &issue) {
    const QString key = jira::clean(issue.key);
    const QString summary = jira::clean(issue.summary);
    if (key.isEmpty())
        return summary;
    if (summary.isEmpty())
        return key;
    return key + QLatin1String(": ") + summary;
}

Text of(const Catalog &tr, const MessageSummary &message) {
    Text out;
    out.title = tr.t(QStringLiteral("New message"));
    if (!message.from.isEmpty()) {
        const QString name = listformat::displayName(message.from.first());
        if (!name.isEmpty())
            out.title = name;
    }
    if (message.issue)
        out.body = issueLine(*message.issue);
    if (out.body.isEmpty())
        out.body = message.subject.trimmed();
    if (out.body.isEmpty())
        out.body = tr.t(QStringLiteral("(No subject)"));
    out.body = capped(out.body, BodyMax);
    return out;
}

QString notificationId(const QString &messageId) {
    return QLatin1String("message-") + messageId;
}

QStringList targetOf(const QString &accountId, const QString &messageId) {
    return {accountId, messageId};
}

bool parseTarget(const QStringList &value, Target *out) {
    if (value.size() != 2 || value.at(0).isEmpty() || value.at(1).isEmpty())
        return false;
    if (out)
        *out = Target{value.at(0), value.at(1)};
    return true;
}

} // namespace notiftext
} // namespace malachi
