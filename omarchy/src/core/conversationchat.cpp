// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationchat.h"

#include "core/conversationclean.h"

#include <QChar>

#include <algorithm>

namespace malachi {
namespace conversation {

namespace {

// Whether line (trimmed, not empty) is made of separator characters only,
// spaces between them (the daemon's rule for the snippet, mime.isRule).
bool isRule(const QString &line) {
    Runes it(line);
    while (it.hasNext()) {
        const char32_t r = it.next();
        if (QChar::isSpace(r))
            continue;
        if (r == '_' || r == '-' || r == '=' || r == '*' || r == '~' || r == '#' || r == '.'
            || (r >= 0x2010 && r <= 0x2015) || (r >= 0x2500 && r <= 0x257F))
            continue;
        return false;
    }
    return true;
}

// Go's strings.TrimSpace: white space (unicode.IsSpace) at both ends.
QString trimSpace(const QString &s) {
    qsizetype start = 0;
    qsizetype end = s.size();
    while (start < end && QChar::isSpace(s.at(start).unicode()))
        ++start;
    while (end > start && QChar::isSpace(s.at(end - 1).unicode()))
        --end;
    return s.mid(start, end - start);
}

} // namespace

QList<ChatRow> chatRows(const Model &m, const QList<DraftCard> &drafts) {
    QList<ChatRow> rows;
    rows.reserve(m.items.size() + drafts.size());
    for (const Item &it : m.items) {
        if (it.kind == ItemKind::Truncated)
            rows.append(ChatRow{ChatRowKind::Truncated, ChatSide::Center, it, DraftCard()});
    }
    for (const Item &it : m.items) {
        switch (it.kind) {
        case ItemKind::Message:
            rows.append(ChatRow{ChatRowKind::Bubble, it.mine || it.sent ? ChatSide::Right : ChatSide::Left, it,
                                DraftCard()});
            break;
        case ItemKind::Event:
            rows.append(ChatRow{ChatRowKind::Event, ChatSide::Center, it, DraftCard()});
            break;
        case ItemKind::Truncated:
            break;
        }
    }
    QList<DraftCard> oldest = drafts;
    std::stable_sort(oldest.begin(), oldest.end(),
                     [](const DraftCard &a, const DraftCard &b) { return a.draft.updatedAt < b.draft.updatedAt; });
    for (const DraftCard &d : oldest)
        rows.append(ChatRow{ChatRowKind::Draft, ChatSide::Right, Item(), d});
    return rows;
}

int chatScrollTo(const QList<ChatRow> &rows) {
    return int(rows.size()) - 1;
}

QString bubbleText(const QString &text) {
    if (text.isEmpty())
        return QString();
    const QStringList lines = text.split(QLatin1Char('\n'));
    QStringList kept;
    kept.reserve(lines.size());
    for (const QString &l : lines) {
        const QString t = trimSpace(l);
        if (t.isEmpty() || !isRule(t))
            kept.append(l);
    }
    return cleanBlock(kept.join(QLatin1Char('\n')), DraftTextBytes);
}

QString chatToggleLabel(bool on, const Catalog &tr) {
    if (!on)
        // TRANSLATORS: a toggle button above a conversation in the reading pane, off; a click shows the messages as chat bubbles.
        return tr.t(QStringLiteral("Show as Chat"));
    // TRANSLATORS: the same toggle button above a conversation, on (the messages show as chat bubbles); a click goes back to the conversation as cards.
    return tr.t(QStringLiteral("Show as Thread"));
}

QString chatToggleTooltip(bool on, const Catalog &tr) {
    if (!on)
        return tr.t(QStringLiteral("Others on the left, your messages on the right; double-click opens the message"));
    return tr.t(QStringLiteral("Back to the timeline: the messages as cards, newest first"));
}

bool bubbleRendersHtml(bool setting, bool hasHtml, bool withheld) {
    return setting && hasHtml && !withheld;
}

QString chatHtmlRowTitle(const Catalog &tr) {
    return tr.t(QStringLiteral("Render HTML in Chat"));
}

QString chatHtmlRowSubtitle(const Catalog &tr) {
    return tr.t(QStringLiteral(
        "Messages in the chat layout as they were sent, in a locked web view, instead of their plain text"));
}

bool bubbleShortened(bool mineOn, bool othersOn, bool mine, bool expanded) {
    if (expanded)
        return false;
    return mine ? mineOn : othersOn;
}

void Expanded::expand(const QString &id) {
    if (!id.isEmpty())
        m_messages.insert(id);
}

bool Expanded::is(const QString &id) const {
    return !id.isEmpty() && m_messages.contains(id);
}

void Expanded::reset() {
    m_messages.clear();
}

QString chatShowMore(const Catalog &tr) {
    return tr.t(QStringLiteral("Show More"));
}

QString chatPreferencesGroupTitle(const Catalog &tr) {
    return tr.t(QStringLiteral("Conversations"));
}

QString chatTruncateMineRowTitle(const Catalog &tr) {
    return tr.t(QStringLiteral("Shorten My Messages in Chat"));
}

QString chatTruncateOthersRowTitle(const Catalog &tr) {
    return tr.t(QStringLiteral("Shorten Others' Messages in Chat"));
}

QString chatTruncateRowSubtitle(const Catalog &tr) {
    return tr.t(QStringLiteral("About three lines of each message in its bubble; a click shows the whole message"));
}

} // namespace conversation
} // namespace malachi
