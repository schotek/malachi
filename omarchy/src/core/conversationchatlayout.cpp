// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationchatlayout.h"

#include "core/attachmentrules.h"
#include "core/readerformat.h"
#include "core/readerrules.h"

#include <algorithm>
#include <cmath>

namespace malachi {
namespace convview {

using reading::BodyPtr;
using reading::LoadedMessage;

double chatGap(double column) {
    return std::max(ChatGapMin, ChatGapRatio * column);
}

double chatBubbleMax(double column) {
    return std::max(0.0, column - Avatar - GutterGap - chatGap(column));
}

double chatColumn(double pane) {
    return std::max(0.0, std::min(pane, double(MaxWidth)) - 2 * SideInset);
}

bool chatCompactDates(double column) {
    return chatBubbleMax(column) - 2 * CardPaddingH < CompactHeader;
}

bool quickReplyIconOnly(double pane) {
    return chatCompactDates(chatColumn(pane));
}

bool chatAtEnd(double top, double viewport, double document, double slack) {
    return top + viewport >= document - slack;
}

double chatEndTop(double viewport, double document) {
    return std::max(0.0, document - viewport);
}

bool chatResize(double fromW, double fromH, double toW, double toH, bool pinned, bool wasAtEnd, ChatResizing *out) {
    const bool width = std::abs(toW - fromW) >= 0.5;
    const bool height = std::abs(toH - fromH) >= 0.5;
    if (!width && !height)
        return false;
    if (out)
        *out = ChatResizing{width, pinned || wasAtEnd};
    return true;
}

BodyPtr chatBody(const LoadedMessage *lm) {
    if (!lm)
        return nullptr;
    if (lm->quotedShown && lm->otherBody)
        return lm->otherBody;
    return lm->body;
}

bool chatBodyAside(const LoadedMessage &lm) {
    return lm.quotedShown && lm.otherBody;
}

BubbleBody bubbleBody(const LoadedMessage *lm, const QString &snippet, const Catalog &tr) {
    if (!lm)
        return BubbleBody{conversation::bubbleText(snippet), true};
    if (!chatBodyAside(*lm) && lm->err)
        return BubbleBody{reading::rpcErrorText(tr.t(QStringLiteral("Loading the message")), *lm->err, tr), false};
    const BodyPtr b = chatBody(lm);
    if (!b)
        return BubbleBody{conversation::bubbleText(snippet), true};
    switch (b->bodyState) {
    case BodyState::Pending:
    case BodyState::TooBig:
    case BodyState::Failed:
        return BubbleBody{reading::bodyText(b.get(), tr), false};
    default:
        break;
    }
    const QString t = conversation::bubbleText(b->text);
    if (!t.isEmpty())
        return BubbleBody{t, false};
    return BubbleBody{reading::bodyText(nullptr, tr), false};
}

BodyPtr bubbleHtml(const LoadedMessage *lm, bool setting) {
    if (!setting || !lm)
        return nullptr;
    if (!chatBodyAside(*lm) && lm->err)
        return nullptr;
    const BodyPtr b = chatBody(lm);
    if (!b || b->bodyState != BodyState::Fetched)
        return nullptr;
    if (!conversation::bubbleRendersHtml(setting, !b->html.isEmpty(), b->htmlWithheld))
        return nullptr;
    return b;
}

int bubbleFrozenHeight(bool wantsHtml, bool web, bool reported, int height) {
    if (!wantsHtml || web || !reported || height <= 0)
        return 0;
    return height;
}

bool bubbleMonospace(const LoadedMessage *lm, bool monospace) {
    if (!monospace || !lm)
        return false;
    if (!chatBodyAside(*lm) && lm->err)
        return false;
    const BodyPtr b = chatBody(lm);
    return b && b->bodyState == BodyState::Fetched && !b->hasHtml;
}

// calendar.InvitationReading through CardModeOf: the part of the
// invitation card the account shows (cardOn), "" when no card shows.
QString shownCardPart(const Message &m, bool cardOn) {
    if (!cardOn || m.invitationCard.isEmpty())
        return QString();
    if (m.invitationCard.value(QStringLiteral("state")).toString() == QLatin1String("invalid"))
        return QString();
    const QString kind = m.invitationCard.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("reply") || kind == QLatin1String("cancelled") || kind == QLatin1String("invitation")
        || kind == QLatin1String("update"))
        return m.invitationPartId;
    return QString();
}

BubbleAttachments bubbleAttachmentBadge(const MessageSummary &s, const LoadedMessage *lm, bool cardOn) {
    if (lm && lm->msg) {
        const int n = int(
            reading::chipAttachments(reading::tileAttachments(*lm->msg), lm->body.get(), shownCardPart(*lm->msg, cardOn)).size());
        if (n > 0)
            return BubbleAttachments{true, n};
        return BubbleAttachments{};
    }
    return BubbleAttachments{s.hasAttachments, 0};
}

void ChatScroll::open() {
    m_pinned = true;
    m_atEnd = true;
}

void ChatScroll::clear() {
    m_pinned = false;
    m_atEnd = false;
}

void ChatScroll::scrolled() {
    m_pinned = false;
}

void ChatScroll::measure(double top, double viewport, double document) {
    m_atEnd = chatAtEnd(top, viewport, document, ChatEndSlack);
}

bool ChatScroll::toEnd() const {
    return m_pinned || m_atEnd;
}

Live chatLiveRows(const QList<Span> &frames, const QList<bool> &html, const Span &visible, int limit) {
    const int n = int(frames.size());
    QList<Span> revFrames(n);
    QList<bool> revHtml(n, false);
    for (int i = 0; i < n; ++i) {
        revFrames[n - 1 - i] = frames.at(i);
        revHtml[n - 1 - i] = i < html.size() && html.at(i);
    }
    const Live rev = liveCards(revFrames, revHtml, visible, LiveScreens, limit);
    Live out;
    for (int i = 0; i < n; ++i) {
        if (rev.near.contains(n - 1 - i))
            out.near.insert(i);
        if (rev.web.contains(n - 1 - i))
            out.web.insert(i);
    }
    return out;
}

bool chatRowShortened(bool mineOn, bool othersOn, const conversation::Expanded &e, const conversation::ChatRow &r) {
    switch (r.kind) {
    case conversation::ChatRowKind::Bubble:
        return conversation::bubbleShortened(mineOn, othersOn, r.side == conversation::ChatSide::Right,
                                             e.is(r.item.message.id));
    case conversation::ChatRowKind::Draft:
        return true;
    default:
        return false;
    }
}

bool chatClickOpens(const conversation::ChatRow &r) {
    return r.kind == conversation::ChatRowKind::Draft;
}

bool chatExpandRow(conversation::Expanded *e, const conversation::ChatRow &r) {
    if (r.kind != conversation::ChatRowKind::Bubble || r.item.message.id.isEmpty())
        return false;
    e->expand(r.item.message.id);
    return true;
}

void chatExpandedScope(conversation::Expanded *e, QString *scope, const QString &now) {
    if (now != *scope) {
        e->reset();
        *scope = now;
    }
}

int chatPreviewHeight(double lineHeight) {
    if (!(lineHeight > 0))
        return 0;
    return int(std::ceil(double(conversation::ChatPreviewLines) * lineHeight));
}

int chatShownHeight(int document, int preview, bool shortened) {
    if (shortened && preview > 0 && document > preview)
        return preview;
    return document;
}

bool chatHtmlOverflows(bool reported, int document, int preview, bool shortened) {
    return shortened && reported && preview > 0 && document > preview;
}

ChatDate chatDateText(const QString &full, const QString &shortForm, bool compact) {
    if (full.isEmpty())
        return ChatDate{};
    if (compact)
        return ChatDate{shortForm, full};
    return ChatDate{full, QString()};
}

QString chatEventMeta(const QString &sender, const QString &when) {
    if (sender.isEmpty())
        return when;
    if (when.isEmpty())
        return sender;
    return sender + QStringLiteral(" · ") + when;
}

QString chatAccessibleName(const QStringList &parts) {
    QString out;
    for (const QString &p : parts) {
        if (p.isEmpty())
            continue;
        if (!out.isEmpty())
            out += QStringLiteral(", ");
        out += p;
    }
    return out;
}

} // namespace convview
} // namespace malachi
