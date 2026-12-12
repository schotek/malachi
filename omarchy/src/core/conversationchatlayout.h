// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/conversation_chat_layout.go except chatNear,
// chatLive and chatActivate, which need the controller
// (conversationcontroller.h). Swift-first rules of the macOS client:
// MalachiCore/Model/ConversationChatBody.swift and
// ConversationLayout.swift (chatGap, chatBubbleMax).
//
// The chat layout's rules that need no widgets: how wide a bubble gets
// and whether its header shows the short date, whether the viewport shows
// the end of the chat and where it goes to show it, what a change of the
// viewport's size asks for, which variant of a loaded body a bubble reads
// and its text in every state of that body, whether that text is plain
// text (monospace), what the bubble's header shows of the attachments,
// which rows get a web view, and the shortened bubbles. No new msgid:
// every text is the timeline's.
//
// Names are Go's without the "conv" prefix, in namespace convview.
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"
#include "core/conversationchat.h"
#include "core/conversationlayout.h"
#include "core/loadedmessage.h"

#include <QString>

namespace malachi {
namespace convview {

// The chat's empty side of a row (chatGap): at least ChatGapMin, else
// ChatGapRatio of the column.
inline constexpr double ChatGapMin = 24.0;
inline constexpr double ChatGapRatio = 0.2;
// How close to the end of the chat the viewport's bottom may be and still
// count as at the end.
inline constexpr double ChatEndSlack = 4.0;

// The chat's empty side of a row: the larger of ChatGapMin and
// ChatGapRatio of the column (the clamp's inner width, chatColumn).
double chatGap(double column);
// The widest a chat bubble gets in a column column wide: the column less
// the avatar's gutter and chatGap; never negative.
double chatBubbleMax(double column);
// The chat's column in a pane pane wide: at most MaxWidth, less the two
// SideInset; never negative.
double chatColumn(double pane);
// Whether the bubbles of a column column wide show the list's short date.
bool chatCompactDates(double column);
// Whether the quick-reply bar in a pane pane wide shows its mode button as
// the icon alone (the bubbles show the short date).
bool quickReplyIconOnly(double pane);
// Whether a viewport viewport tall whose top is at top shows the end of a
// document document tall (within slack).
bool chatAtEnd(double top, double viewport, double document, double slack = ChatEndSlack);
// Where the viewport's top goes to show the end of the document; never
// above its top.
double chatEndTop(double viewport, double document);

// What a change of the chat's viewport size asks for (chatResize).
struct ChatResizing {
    // The width changed: the bubbles reflow and the short dates may switch.
    bool width = false;
    // The viewport ends at the end of the chat again, as it did before
    // the change (or the end was pinned); else the row read keeps its
    // place.
    bool toEnd = false;
    bool operator==(const ChatResizing &o) const { return width == o.width && toEnd == o.toEnd; }
};

// What the viewport going from (fromW, fromH) to (toW, toH) asks for; false
// when neither the width nor the height changed by half a pixel or more.
bool chatResize(double fromW, double fromH, double toW, double toH, bool pinned, bool wasAtEnd, ChatResizing *out);

// The variant of lm's body a bubble reads: the one without the quoted
// history, even when the user revealed it in the timeline (the trimmed
// variant kept aside while the whole body shows, else the body). Null: no
// body yet, or no entry.
reading::BodyPtr chatBody(const reading::LoadedMessage *lm);
// Whether the bubble reads the trimmed variant kept aside, whose body's
// error then does not count.
bool chatBodyAside(const reading::LoadedMessage &lm);

// The text of a bubble and whether it is the placeholder.
struct BubbleBody {
    QString text;
    bool placeholder = false;
};
// The text of the bubble of a message whose cache entry is lm (null:
// nothing asked for yet) and whose summary's snippet is snippet: the
// snippet as a placeholder until a body or its error is there; the error
// of message.body as the cards say it ("Loading the message"); a body in a
// state other than fetched as the cards say it; else the body's text
// cleaned (bubbleText), "(Empty message)" when nothing is left.
BubbleBody bubbleBody(const reading::LoadedMessage *lm, const QString &snippet, const Catalog &tr);

// The body whose sanitised HTML the bubble shows in a locked web view
// (the preference conversation-chat-html, setting): the variant the chat
// reads, fetched, with HTML that is not withheld; null when the bubble
// reads as text.
reading::BodyPtr bubbleHtml(const reading::LoadedMessage *lm, bool setting);

// The minimum height of the text of a bubble that wants its HTML but shows
// no web view now: the document's height as last reported, so that the
// row keeps its allocation; 0 while the view shows, before a report, and
// once the bubble wants no HTML.
int bubbleFrozenHeight(bool wantsHtml, bool web, bool reported, int height);

// Whether the bubble's text is in the monospaced font: only with the
// setting, and only for a fetched body that is plain text (not derived
// from HTML).
bool bubbleMonospace(const reading::LoadedMessage *lm, bool monospace);

// What the header of a message bubble shows of its attachments: a
// paperclip pill, with how many once known.
struct BubbleAttachments {
    bool shown = false;
    // The number of chips the timeline's card shows (more than zero), 0 for
    // the pill without a number.
    int count = 0;
    bool operator==(const BubbleAttachments &o) const { return shown == o.shown && count == o.count; }
};
// calendar.InvitationReading through CardModeOf: the calendar part of
// message m's invitation card when one shows (cardOn: the account shows
// invitation cards, or the window shows this card), "" when none does;
// that part gets no chip (reading::chipAttachments' cardPartId).
QString shownCardPart(const Message &m, bool cardOn);

// The attachments pill of the bubble of a message whose summary is s and
// whose cache entry is lm: once message.get answered, the number of chips
// the card shows (none when there are none); before, the pill alone when
// the summary has attachments. cardOn: the account shows invitation cards
// (the calendar part of the card shown is no chip).
BubbleAttachments bubbleAttachmentBadge(const MessageSummary &s, const reading::LoadedMessage *lm, bool cardOn);

// Where the chat keeps the viewport: open at the end, and while the
// viewport shows the end (and until the user scrolls away from it) the end
// stays in view as bodies arrive and members come; otherwise the row under
// the viewport's top keeps its place.
class ChatScroll {
public:
    // A conversation shown anew (or the chat shown again) opens at the end.
    void open();
    // Forgets the conversation.
    void clear();
    // The user scrolled; the end is no longer pinned.
    void scrolled();
    // Records whether the viewport, at rest, shows the end of the document.
    void measure(double top, double viewport, double document);
    // Whether a change being laid out leaves the viewport at the end.
    bool toEnd() const;
    bool pinned() const { return m_pinned; }
    bool atEnd() const { return m_atEnd; }

private:
    bool m_pinned = false;
    bool m_atEnd = false;
};

// liveCards for the rows of a chat, measured from the end: of rows equally
// near the visible part the newest (the last) get the limit's web views
// first. Mail's chat (MaxLiveWebViews) and the board's share it.
Live chatLiveRows(const QList<Span> &frames, const QList<bool> &html, const Span &visible, int limit);

// Whether the chat row r shows the shortened preview: a message's bubble
// by its side (the user's own on the right) and the preferences mineOn and
// othersOn unless the user expanded it; a draft's always; never a centred
// row.
bool chatRowShortened(bool mineOn, bool othersOn, const conversation::Expanded &e, const conversation::ChatRow &r);
// Whether a single click on the bubble of r opens it (a draft) instead of
// expanding it.
bool chatClickOpens(const conversation::ChatRow &r);
// Records the user's click on the shortened bubble of r (a message's);
// false for a row nothing expands.
bool chatExpandRow(conversation::Expanded *e, const conversation::ChatRow &r);
// Forgets the expanded bubbles when the conversation shown (now) is another
// than the one they belong to (*scope); a layout switch keeps them.
void chatExpandedScope(conversation::Expanded *e, QString *scope, const QString &now);
// The height of a shortened HTML bubble's document: ChatPreviewLines lines
// of the chat's font; 0 for no known line height.
int chatPreviewHeight(double lineHeight);
// How tall an HTML bubble's view stands: the document's height, clipped to
// the preview while shortened (preview 0: not clipped).
int chatShownHeight(int document, int preview, bool shortened);
// Whether a shortened HTML bubble hides part of its document (the fade and
// "Show More").
bool chatHtmlOverflows(bool reported, int document, int preview, bool shortened);

// The date of a bubble's header and its tooltip: in full, or in a narrow
// column the list's short form with the full one as the tooltip; empty for
// no date.
struct ChatDate {
    QString text;
    QString tooltip;
};
ChatDate chatDateText(const QString &full, const QString &shortForm, bool compact);
// The second line of a centred event row: who and when, joined by a middle
// dot (a name and a date, nothing to translate).
QString chatEventMeta(const QString &sender, const QString &when);
// The accessible name of a bubble: the non-empty parts joined by ", ".
QString chatAccessibleName(const QStringList &parts);

} // namespace convview
} // namespace malachi
