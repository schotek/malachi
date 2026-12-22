// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/pendingdraft.h"

#include <QChar>
#include <QSet>

#include <functional>
#include <limits>

namespace malachi {
namespace pendingdraft {

QString messageId(const QString &id) {
    return QLatin1String(Prefix) + id;
}

bool draftId(const QString &id, QString *out) {
    const QLatin1String prefix(Prefix);
    if (!id.startsWith(prefix) || id.size() == prefix.size()) {
        if (out)
            out->clear();
        return false;
    }
    if (out)
        *out = id.mid(prefix.size());
    return true;
}

bool is(const QString &id) {
    return draftId(id, nullptr);
}

MessageSummary summary(const Draft &d, const QString &folder, const Address &self) {
    MessageSummary s;
    s.id = messageId(d.id);
    s.accountId = d.accountId;
    s.folderId = folder;
    s.to = d.to;
    s.subject = d.subject;
    s.date = d.updatedAt;
    s.snippet = snippet(d.textBody);
    s.flags = QStringList{QString::fromLatin1(flag::Seen), QString::fromLatin1(flag::Draft)};
    if (!self.address.isEmpty() || !self.name.isEmpty())
        s.from = {self};
    for (const DraftAttachment &a : d.attachments) {
        if (!a.isInline) {
            s.hasAttachments = true;
            break;
        }
    }
    return s;
}

QString snippet(const QString &text) {
    QString b;
    int n = 0;
    bool space = false;
    const QList<uint> runes = text.toUcs4();
    for (const uint r : runes) {
        if (QChar::isSpace(char32_t(r))) {
            space = !b.isEmpty();
            continue;
        }
        if (QChar::category(char32_t(r)) == QChar::Other_Control)
            continue;
        if (n >= SnippetRunes || (space && n + 1 >= SnippetRunes))
            break;
        if (space) {
            b.append(QLatin1Char(' '));
            ++n;
            space = false;
        }
        const char32_t c = char32_t(r);
        b.append(QStringView(QChar::fromUcs4(c)));
        ++n;
    }
    return b;
}

ThreadSummary thread(const MessageSummary &s) {
    ThreadSummary t;
    t.id = s.id;
    t.accountId = s.accountId;
    t.subject = s.subject;
    t.participants = s.from;
    t.messageCount = 1;
    t.latestDate = s.date;
    t.latest = s;
    t.snippet = s.snippet;
    t.flags = s.flags;
    t.hasAttachments = s.hasAttachments;
    t.folderIds = {s.folderId};
    return t;
}

namespace {

// The date's place on the time line; no date is before every date (Go's
// zero time).
qint64 when(const QDateTime &d) {
    return d.isValid() ? d.toMSecsSinceEpoch() : std::numeric_limits<qint64>::min();
}

bool flagged(const QStringList &flags) {
    return flags.contains(QLatin1String(flag::Flagged));
}

// Where a row dated as s goes in a list ordered newest first, or flagged
// first and then newest first: a pending draft is never flagged, so it
// goes before the first unflagged row that is older, at the end when
// there is none.
template <typename T>
qsizetype place(const QList<T> &list, const MessageSummary &s, const std::function<std::pair<bool, qint64>(const T &)> &row) {
    const qint64 at = when(s.date);
    for (qsizetype i = 0; i < list.size(); ++i) {
        const auto [isFlagged, date] = row(list.at(i));
        if (!isFlagged && date < at)
            return i;
    }
    return list.size();
}

} // namespace

QList<MessageSummary> mergeMessages(const QList<MessageSummary> &rows, const QList<MessageSummary> &drafts) {
    QList<MessageSummary> out = rows;
    QSet<QString> seen;
    for (const MessageSummary &r : std::as_const(out))
        seen.insert(r.id);
    const std::function<std::pair<bool, qint64>(const MessageSummary &)> row = [](const MessageSummary &r) {
        return std::make_pair(flagged(r.flags), when(r.date));
    };
    for (const MessageSummary &d : drafts) {
        if (seen.contains(d.id))
            continue;
        seen.insert(d.id);
        out.insert(place(out, d, row), d);
    }
    return out;
}

QList<ThreadSummary> mergeThreads(const QList<ThreadSummary> &rows, const QList<MessageSummary> &drafts) {
    QList<ThreadSummary> out = rows;
    QSet<QString> seen;
    for (const ThreadSummary &r : std::as_const(out))
        seen.insert(r.id);
    const std::function<std::pair<bool, qint64>(const ThreadSummary &)> row = [](const ThreadSummary &r) {
        return std::make_pair(flagged(r.flags), when(r.latestDate));
    };
    for (const MessageSummary &d : drafts) {
        const ThreadSummary t = thread(d);
        if (seen.contains(t.id))
            continue;
        seen.insert(t.id);
        out.insert(place(out, d, row), t);
    }
    return out;
}

Reading message(const Draft &d, const MessageSummary &s) {
    Reading out;
    static_cast<MessageSummary &>(out.message) = s;
    out.message.cc = d.cc;
    out.message.bcc = d.bcc;
    out.message.attachments = {};
    out.body.text = d.textBody;
    return out;
}

} // namespace pendingdraft
} // namespace malachi
