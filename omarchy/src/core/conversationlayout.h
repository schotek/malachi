// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/conversation_layout.go (and of
// picturesArrived, conversation_card.go, and clampText,
// conversation_rows.go). Swift:
// macos/Sources/MalachiCore/Model/ConversationLayout.swift.
//
// The arithmetic of the conversation view that needs no widgets: which
// cards are near enough to the viewport to hold a body and a web view,
// where the viewport goes to keep an item in place and for a page of
// Space, the timeline in the gutter beside the cards (which item gets an
// avatar and which a dot, where the line runs), the order the pane shows
// the model in, and the short dates of a narrow pane. The card's web view
// height is webheightgovernor.h.
//
// The names are Go's without the "conv" prefix, in namespace convview
// (the window package's port): convSpan is Span, convLiveScreens is
// LiveScreens, and so on.
#pragma once

#include "core/apireading.h"
#include "core/conversation.h"
#include "core/conversationfold.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <memory>

namespace malachi {
namespace convview {

// The conversation view's rules for keeping cards cheap: a body is fetched
// only for the cards within LiveScreens screens of the viewport, and a
// web view exists only for at most MaxLiveWebViews of those, the nearest
// first.
inline constexpr double LiveScreens = 2.0;
inline constexpr int MaxLiveWebViews = 8;
// The height a card's body is given until it is known, and the height a
// web view starts from before its document reports one.
inline constexpr int EstimatedBodyHeight = 160;
inline constexpr int InitialWebHeight = 120;

// The measures of the conversation's column, in pixels: a gutter with the
// timeline, and beside it the cards.
inline constexpr int MaxWidth = 900;     // the widest the column gets, the gutter included
inline constexpr int SideInset = 16;     // between the pane's edge and the column, on both sides
inline constexpr int Avatar = 28;        // the avatar of a message, also the gutter's width
inline constexpr int GutterGap = 12;     // between the gutter and the cards
inline constexpr int ItemGap = 12;       // between two items of the stack
inline constexpr int Dot = 7;            // the dot of an event and of the row of older messages
inline constexpr int Line = 1;           // the line's width
inline constexpr int LineBreak = 3;      // between the line's end and its avatar or dot
inline constexpr int CardRadius = 10;    // a card's corner radius
inline constexpr int CardPaddingV = 10;  // the padding inside a card
inline constexpr int CardPaddingH = 14;
inline constexpr int CompactHeader = 420; // a narrower header shows the list's short date

// A vertical stretch of the stack, in the document's coordinates (top
// down).
struct Span {
    double min = 0;
    double max = 0;

    // How far this is from o: 0 when they overlap (touching counts).
    double distance(const Span &o) const;
    bool operator==(const Span &o) const { return min == o.min && max == o.max; }
};

// The stretch from minY to maxY; an inverted one is empty at its top.
Span spanOf(double minY, double maxY);

// What liveCards decided: the items near the viewport (a body is fetched
// for them) and those of them that get a web view.
struct Live {
    QSet<int> near;
    QSet<int> web;
};

// The items of the stack at frames near visible (within screens viewport
// heights of it; an empty viewport counts as one pixel), and of those the
// ones whose body is HTML (html, same indices as frames) that get a web
// view: the nearest to the visible part first, ties by position, at most
// limit.
Live liveCards(const QList<Span> &frames, const QList<bool> &html, const Span &visible, double screens, int limit);

// Where the viewport's top goes to keep an item in place: the item that was
// offset below the viewport's top is at itemTop now; clamped to the
// document.
double anchoredTop(double itemTop, double offset, double documentHeight, double viewportHeight);

// Where the viewport's top goes for one page down (or up) of Space: the
// viewport's height less overlap, at least half a viewport, clamped to the
// document.
double pageTop(double from, bool up, double viewportHeight, double documentHeight, double overlap);

// What marks an item on the timeline.
enum class Marker {
    Avatar, // the sender's avatar, its top at the top of the card
    Dot,    // a small dot beside the first line of the text
};

// An item's piece of the timeline.
struct Rail {
    Marker marker = Marker::Dot;
    // Tints the avatar with the accent colour: the user's own message.
    // Never set for a dot.
    bool accent = false;
    // The line runs from the item above down to the marker, and from the
    // marker down to the item below.
    bool above = false;
    bool below = false;

    bool operator==(const Rail &o) const {
        return marker == o.marker && accent == o.accent && above == o.above && below == o.below;
    }
};

// The stack as the pane shows it (displayOrder): the items in order, which
// of them opened the conversation (root, an index into items; -1 when it
// is not shown) and its id (opening, "" then), whether that card starts
// folded, and how every card starts (folded, by message id:
// conversation::defaultFolds).
struct Display {
    QList<conversation::Item> items;
    int root = -1;
    QString opening;
    bool rootFolded = false;
    conversation::FoldState folded;
};

// The order the pane shows the model's items in, as Jira shows an issue:
// what opened the conversation first (root: the issue's description, or
// the oldest message of a mail conversation thread.get did not cut), then
// the rest newest first, and the row of older members left out last. The
// cards start as conversation::defaultFolds says. items is not changed.
Display displayOrder(const QList<conversation::Item> &items);

// The index in items (oldest first) of the item that opened the
// conversation: the description of a Jira issue wherever it is, else the
// oldest member when it is a message card; -1 for none.
int rootOf(const QList<conversation::Item> &items);

// The timeline of items, one piece each: a message has its sender's
// avatar (accent-tinted when it is the user's own), an event and the row of
// older messages a dot. The line runs from the first item's marker to the
// last item's, so one item has none.
QList<Rail> rails(const QList<conversation::Item> &items);

// items (as the pane shows them) with n draft cards at at, each a message
// card of the user's own, for rails: the timeline runs through the drafts
// as through the cards.
QList<conversation::Item> withDrafts(const QList<conversation::Item> &items, int at, int n);

// The width of the cards in a pane pane wide: the column less the insets
// and the gutter; never negative.
double cardWidth(double pane);

// Whether the cards of a pane pane wide show the short date (their header
// is narrower than CompactHeader).
bool compactDates(double pane);

// conversation_card.go picturesArrived: the body shown again after its
// pictures kept on the mail server were downloaded (the same message, a
// new answer, pictures counted on the server before): the card reloads its
// document. before and now are compared as objects, so the same answer
// held twice (one pointer) is no arrival.
bool picturesArrived(const MessageBody *before, const MessageBody *now);

// The reloads of the documents of a conversation's cards and bubbles
// (conversation_card.go renderBody, conversation_chat_row.go setHTML): the
// body each message showed last, and how often its pictures arrived since
// (picturesArrived). The page of a body whose pictures were downloaded is
// the same text as before, so its view is told by the revision, not by the
// page.
class PictureReloads {
public:
    // The body message id shows now (none: the one before is kept); true
    // when its pictures arrived (the revision grew).
    bool note(const QString &id, const std::shared_ptr<const MessageBody> &now);
    // The revision of message id: 0 until its pictures first arrive.
    int revision(const QString &id) const { return m_revisions.value(id, 0); }
    // Another conversation: the bodies go. The revisions only grow, so that
    // a view still showing an old one never misses the next.
    void clearBodies() { m_bodies.clear(); }

private:
    QHash<QString, std::shared_ptr<const MessageBody>> m_bodies;
    QHash<QString, int> m_revisions;
};

// conversation_rows.go clampText: s cut to n characters (code points), for
// the status label of a link (content of the mail).
QString clampText(const QString &s, int n);

} // namespace convview
} // namespace malachi
