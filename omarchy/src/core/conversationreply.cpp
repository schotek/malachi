// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationreply.h"

#include "core/composebody.h"
#include "core/listjira.h"

namespace malachi {
namespace conversation {

namespace {

QString T(const char *msgid) {
    return QString::fromUtf8(msgid);
}

// Go's strings.TrimSpace(line) == "".
bool blankLine(QStringView line) {
    for (const QChar c : line) {
        if (!c.isSpace())
            return false;
    }
    return true;
}

// Go's html.EscapeString.
void appendEscaped(QString *out, QStringView line) {
    for (const QChar c : line) {
        switch (c.unicode()) {
        case '&':
            out->append(QLatin1String("&amp;"));
            break;
        case '<':
            out->append(QLatin1String("&lt;"));
            break;
        case '>':
            out->append(QLatin1String("&gt;"));
            break;
        case '"':
            out->append(QLatin1String("&#34;"));
            break;
        case '\'':
            out->append(QLatin1String("&#39;"));
            break;
        default:
            out->append(c);
        }
    }
}

} // namespace

bool quickReplyTarget(const Model &m, Item *out) {
    int newest = -1;
    for (int i = int(m.items.size()) - 1; i >= 0; --i) {
        const Item &it = m.items.at(i);
        if (it.kind != ItemKind::Message)
            continue;
        if (!it.mine && !it.sent) {
            if (out)
                *out = it;
            return true;
        }
        if (newest < 0)
            newest = i;
    }
    if (newest < 0)
        return false;
    if (out)
        *out = m.items.at(newest);
    return true;
}

ComposeMode composeMode(QuickReplyMode m) {
    switch (m) {
    case QuickReplyMode::ReplyAll:
        return ComposeMode::ReplyAll;
    case QuickReplyMode::Forward:
        return ComposeMode::Forward;
    case QuickReplyMode::Reply:
        break;
    }
    return ComposeMode::Reply;
}

QList<QuickReplyMode> quickReplyModes(const capabilities::Actions &a) {
    if (a.comment)
        return {QuickReplyMode::Reply};
    QList<QuickReplyMode> out;
    if (a.reply)
        out.append(QuickReplyMode::Reply);
    if (a.replyAll)
        out.append(QuickReplyMode::ReplyAll);
    if (a.forward)
        out.append(QuickReplyMode::Forward);
    return out;
}

QString quickReplyHtml(const QString &text) {
    QString normal = text;
    normal.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    normal.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QString out;
    out.reserve(normal.size() + 16);
    bool open = false;
    const QStringView all(normal);
    qsizetype start = 0;
    while (start <= all.size()) {
        qsizetype end = all.indexOf(QLatin1Char('\n'), start);
        if (end < 0)
            end = all.size();
        const QStringView line = all.mid(start, end - start);
        start = end + 1;
        if (blankLine(line)) {
            if (open) {
                out.append(QLatin1String("</p>"));
                open = false;
            }
            continue;
        }
        out.append(open ? QLatin1String("<br>") : QLatin1String("<p>"));
        open = true;
        appendEscaped(&out, line);
    }
    if (open)
        out.append(QLatin1String("</p>"));
    return out;
}

bool quickReplyBlank(const QString &text) {
    const QList<uint> points = text.toUcs4();
    for (const uint c : points) {
        if (QChar::isSpace(c))
            continue;
        const QChar::Category cat = QChar::category(c);
        if (cat == QChar::Other_Control || cat == QChar::Other_Format)
            continue;
        return false;
    }
    return true;
}

QString quickReplyBody(ComposeMode mode, const QString &own, const Draft &d) {
    return composebody::Layout::make(mode, d.comment.has_value(), composebody::draftBody(d))
        .html(quickReplyHtml(own), true);
}

QString quickReplyPlaceholder(bool comment, const Catalog &tr) {
    if (comment)
        return tr.t(T("Write a comment…"));
    return tr.t(T("Write a reply…"));
}

QString quickReplyTargetTooltip(QuickReplyMode mode, const QString &sender, const Catalog &tr) {
    if (sender.isEmpty())
        return QString();
    switch (mode) {
    case QuickReplyMode::Reply:
        return tr.t(T("Reply to: %s"), {sender});
    case QuickReplyMode::ReplyAll:
        return tr.t(T("Reply all to: %s"), {sender});
    case QuickReplyMode::Forward:
        break;
    }
    return QString();
}

QString quickReplyOpenWindowLabel(const Catalog &tr) {
    return tr.t(T("Open in a Window"));
}

QString quickReplyForwardLabel(const Catalog &tr) {
    return tr.t(T("Forward…"));
}

Model singleModel(const MessageSummary &s, bool mine) {
    Model m;
    m.thread = s.threadId;
    m.scrollTo = -1;
    if (s.id.isEmpty())
        return m;
    Item it;
    it.kind = ItemKind::Message;
    it.message = s;
    it.sender = sender(s.from);
    it.mine = mine;
    it.unread = !s.isSeen();
    if (listjira::isEvent(s.issue)) {
        it.kind = ItemKind::Event;
        it.unread = false;
    }
    m.items = {it};
    m.scrollTo = 0;
    return m;
}

bool isMine(const MessageSummary &s, const Account &account) {
    return mine(s, account);
}

} // namespace conversation
} // namespace malachi
