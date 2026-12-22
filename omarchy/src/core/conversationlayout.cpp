// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationlayout.h"

#include <algorithm>
#include <cmath>

namespace malachi {
namespace convview {

double Span::distance(const Span &o) const {
    if (max < o.min)
        return o.min - max;
    if (min > o.max)
        return min - o.max;
    return 0;
}

Span spanOf(double minY, double maxY) {
    return Span{minY, std::max(minY, maxY)};
}

Live liveCards(const QList<Span> &frames, const QList<bool> &html, const Span &visible, double screens, int limit) {
    const double height = std::max(visible.max - visible.min, 1.0);
    const Span window = spanOf(visible.min - screens * height, visible.max + screens * height);
    Live out;
    struct Candidate {
        int index;
        double distance;
    };
    QList<Candidate> candidates;
    for (int i = 0; i < frames.size(); ++i) {
        const Span &f = frames.at(i);
        if (f.distance(window) != 0)
            continue;
        out.near.insert(i);
        if (i < html.size() && html.at(i))
            candidates.append(Candidate{i, f.distance(visible)});
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
        if (a.distance != b.distance)
            return a.distance < b.distance;
        return a.index < b.index;
    });
    const int cap = std::max(limit, 0);
    for (int i = 0; i < candidates.size() && i < cap; ++i)
        out.web.insert(candidates.at(i).index);
    return out;
}

double anchoredTop(double itemTop, double offset, double documentHeight, double viewportHeight) {
    const double maxTop = std::max(0.0, documentHeight - viewportHeight);
    return std::min(std::max(0.0, itemTop + offset), maxTop);
}

double pageTop(double from, bool up, double viewportHeight, double documentHeight, double overlap) {
    double step = std::max(viewportHeight - overlap, viewportHeight / 2);
    if (up)
        step = -step;
    const double maxTop = std::max(0.0, documentHeight - viewportHeight);
    return std::min(std::max(0.0, from + step), maxTop);
}

int rootOf(const QList<conversation::Item> &items) {
    for (int i = 0; i < items.size(); ++i) {
        const conversation::Item &it = items.at(i);
        if (it.kind == conversation::ItemKind::Message && it.message.issue
            && it.message.issue->item == IssueItemKind::Description)
            return i;
    }
    if (!items.isEmpty() && items.first().kind == conversation::ItemKind::Message)
        return 0;
    return -1;
}

Display displayOrder(const QList<conversation::Item> &items) {
    Display d;
    const int root = rootOf(items);
    if (root >= 0) {
        d.items.append(items.at(root));
        d.root = 0;
        d.opening = items.at(root).message.id;
    }
    QList<conversation::Item> truncated;
    for (int i = int(items.size()) - 1; i >= 0; --i) {
        if (i == root)
            continue;
        if (items.at(i).kind == conversation::ItemKind::Truncated)
            truncated.append(items.at(i));
        else
            d.items.append(items.at(i));
    }
    d.items.append(truncated);
    d.folded = conversation::defaultFolds(items, d.opening);
    d.rootFolded = root >= 0 && d.folded.value(d.opening);
    return d;
}

QList<Rail> rails(const QList<conversation::Item> &items) {
    QList<Rail> out;
    out.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const conversation::Item &it = items.at(i);
        Rail r;
        r.marker = Marker::Dot;
        r.above = i > 0;
        r.below = i < items.size() - 1;
        if (it.kind == conversation::ItemKind::Message) {
            r.marker = Marker::Avatar;
            r.accent = it.mine;
        }
        out.append(r);
    }
    return out;
}

QList<conversation::Item> withDrafts(const QList<conversation::Item> &items, int at, int n) {
    at = std::max(0, std::min(at, int(items.size())));
    QList<conversation::Item> out;
    out.reserve(items.size() + std::max(n, 0));
    out.append(items.mid(0, at));
    for (int i = 0; i < n; ++i) {
        conversation::Item draft;
        draft.kind = conversation::ItemKind::Message;
        draft.mine = true;
        out.append(draft);
    }
    out.append(items.mid(at));
    return out;
}

double cardWidth(double pane) {
    return std::max(0.0, std::min(pane, double(MaxWidth)) - 2 * SideInset - Avatar - GutterGap);
}

bool compactDates(double pane) {
    return cardWidth(pane) - 2 * CardPaddingH < CompactHeader;
}

bool picturesArrived(const MessageBody *before, const MessageBody *now) {
    return before && now && before != now && before->messageId == now->messageId && before->remotePictures > 0;
}

bool PictureReloads::note(const QString &id, const std::shared_ptr<const MessageBody> &now) {
    // A body that went for a while (fetched again after a download) keeps
    // the one before, so that its successor is compared with it.
    if (!now)
        return false;
    const std::shared_ptr<const MessageBody> before = m_bodies.value(id);
    m_bodies.insert(id, now);
    if (!picturesArrived(before.get(), now.get()))
        return false;
    m_revisions[id] += 1;
    return true;
}

QString clampText(const QString &s, int n) {
    n = std::max(n, 0);
    if (s.size() <= n)
        return s;
    // n code points: a surrogate pair counts once and is never split.
    qsizetype i = 0;
    for (int k = 0; k < n && i < s.size(); ++k) {
        if (s.at(i).isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate())
            i += 2;
        else
            i += 1;
    }
    return s.left(i);
}

} // namespace convview
} // namespace malachi
