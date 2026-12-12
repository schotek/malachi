// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/conversation_controller.go (the controller
// and its host), conversation_fanout.go (the fan-out to the two layouts)
// and chatNear, chatLive and chatActivate of conversation_chat_layout.go.
// Swift: macos/Sources/MalachiCore/Controllers/ConversationController.swift
// and the host's part of MalachiMail/MessageView/
// ConversationHostViewController.swift.
//
// The conversation view of the reading pane, the controller half: which
// conversation the pane shows, its model (conversation.h), the members'
// bodies as the cards ask for them, and the model kept in step with the
// list while it is shown. No widgets: the pane's two layouts (the timeline
// and the chat) lay the cards or bubbles out and tell the controller which
// of them are near enough to need a body. The host (ConversationHost) is
// what the controller needs of the window: the list's members of a
// conversation, the accounts and the message cache. The production host
// over ListController and the reader's cache is conversationlisthost.h.
//
// Names are Go's without the "conv" prefix, in namespace convview.
#pragma once

#include "core/apicompose.h"
#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/capabilities.h"
#include "core/catalog.h"
#include "core/conversation.h"
#include "core/conversationchat.h"
#include "core/conversationdrafts.h"
#include "core/conversationlayout.h"
#include "core/liststate.h"
#include "core/loadedmessage.h"
#include "core/quoted.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace malachi {
namespace convview {

// convHeldBytes: the held entries' bodies beyond which the entries of
// cards the pane does not keep near are let go (trim).
inline constexpr qint64 HeldBytes = qint64(64) << 20;

// convHost: what the controller needs of the window.
class ConversationHost {
public:
    virtual ~ConversationHost() = default;
    // What the list knows of the folder members of tid (a thread key of the
    // list), null when the conversation is not listed. The controller only
    // reads it. *token names the members object: the list gives a new
    // token whenever it replaces the object (it listed the folder again,
    // forgot the members, or thread.get answered). Go compares the
    // pointers of the objects.
    virtual const ThreadMembers *members(const QString &tid, quint64 *token) const = 0;
    // The summary of the listed conversation row of tid.
    virtual std::optional<ThreadSummary> summary(const QString &tid) const = 0;
    // Has the list ask for the folder members of tid unless it knows them,
    // or asks already, and run then once they are known: at once when they
    // are. A failure only changes the list, which calls membersChanged.
    virtual void ensureMembers(const QString &tid, std::function<void()> then) = 0;
    // The account id, if known.
    virtual std::optional<Account> account(const QString &id) const = 0;
    // Some enabled account composes (the forward of an issue goes out from
    // a mail account).
    virtual bool composeAccount() const = 0;
    // Has the message cache fetch message s: its body (message.body) and,
    // with full, the whole message (message.get) as well, each only when
    // the cache lacks it and no request is in flight. quoted is the
    // variant of the body the card shows; a variant held shows at once
    // wherever the message is on display. then runs after every answer
    // with the cache entry so far, and at once when the entry has what was
    // asked for.
    virtual void fetch(const MessageSummary &s, bool full, bool quoted,
                       std::function<void(const reading::LoadedPtr &)> then) = 0;
    // Opens message s as a double click on its row in the list does: in a
    // window of its own, a message of a Drafts folder in the compose
    // window.
    virtual void openMessage(const MessageSummary &s) = 0;
    // Opens the user's unsent reply d in the compose window, a comment
    // draft in the comment window, or raises the window that edits it.
    virtual void editDraft(const Draft &d) = 0;
};

// rowAccount: the account of a conversation row, its newest member's, else
// its summary's.
QString rowAccount(const ListRow &row);

// conversationController: which conversation the pane shows and what of
// it is loaded. The members come from the list (ensureMembers), with the
// user's replies in Sent the folder lacks (sent cards: never marked read,
// never among the members the actions take), the bodies from the message
// cache, one card at a time and only for the cards the pane asks for
// (needsBody): message.body alone, and message.get too only for a card that
// needs what it adds to the summary. The entries of the cards are held here
// (loaded), so a long conversation does not lose them to the cache's caps
// while it is shown.
class ConversationController : public QObject {
    Q_OBJECT

public:
    // convChange: what changed, for the pane.
    enum Change {
        // A conversation was selected; its members are on their way (no
        // model).
        Loading,
        // The model was built anew; the pane lays the stack out and opens
        // at its start.
        Opened,
        // The shown conversation changed (a member arrived or went, its
        // flags or issue changed, the daemon rebuilt its messages); the pane
        // reconciles its cards by id and keeps what the user reads in place.
        Updated,
        // Nothing is shown any more.
        Cleared,
    };
    Q_ENUM(Change)

    // A controller over host; tr gives the texts of the model (it must
    // outlive the controller).
    ConversationController(ConversationHost *host, const Catalog *tr, QObject *parent = nullptr);

    // Takes the list's selection: a conversation row (rowShowsConversation)
    // is shown here, and true is returned; anything else clears the
    // conversation and returns false. The same conversation announced again
    // keeps what is shown.
    bool show(const ListRow &row);
    // Shows nothing (another kind of row, or none, is selected).
    void clear();
    // The list changed, or the asked members arrived: the model is built the
    // first time, then kept in step (merge, remove, mergeSent); members the
    // list lost to a reload are asked for again; when thread.get failed,
    // the conversation is built from what the listing told and nothing is
    // marked read.
    void membersChanged();
    // The daemon rebuilt the messages of conversation tid in place
    // (notify.messagesChanged): the held entries go and the pane is told the
    // conversation changed.
    void refresh(const QString &tid);
    // The members opening the conversation marks read, once per selection:
    // empty before the members arrived, after thread.get failed, and every
    // time after the first.
    QStringList takeMarkRead();
    // The card of member id is near the viewport: its body is fetched
    // unless held already (message.get as well with details, attachments,
    // a bulk offer, an invitation or a signature). An event has no body.
    void needsBody(const QString &id, bool details);
    // Whether the quoted history of the card of member id shows.
    bool quotedRevealed(const QString &id) const;
    // The user opened (on) or closed the fold of the quoted history in the
    // HTML of the card of member id; nothing is asked for.
    void setFoldOpen(const QString &id, bool on);
    // The card's Show Quoted Text (on) or Hide Quoted Text: the choice holds
    // while the conversation is shown, and the card's body switches to that
    // variant.
    void setQuoted(const QString &id, bool on, bool details);
    // The window has news about member id, and the card's entry is lm from
    // now on; the card follows the variant the entry shows.
    void adopt(const QString &id, const reading::LoadedPtr &lm);
    // Another view of message id switched the shared entry to the variant
    // on; the card follows it.
    void followQuoted(const QString &id, bool on);
    // Lets go of the entries of the cards not in near while the held bodies
    // are above budget bytes, the largest first (then by id).
    void trim(const QSet<QString> &near, qint64 budget);
    // The shown member id, as the model has it now.
    std::optional<MessageSummary> member(const QString &id) const;
    // The buttons the card of s offers: none for an unknown account.
    capabilities::Actions actions(const MessageSummary &s) const;

    // What the quick-reply bar needs of the conversation shown
    // (quickreply::Controller::update): its model, the actions of the card
    // the reply goes to (none without a target) and that card's account.
    struct QuickReplyInput {
        conversation::Model model;
        capabilities::Actions actions;
        Account account;
    };
    // None while there is no model.
    std::optional<QuickReplyInput> quickReplyInput() const;

    // The conversation on display (the list's thread key), "" when the pane
    // shows something else, and its account.
    QString thread() const { return m_thread; }
    QString account() const { return m_account; }
    // Its model; null while the members are on their way.
    const conversation::Model *model() const { return m_model ? &*m_model : nullptr; }
    // What the model's issue card was built from.
    const std::optional<IssueInfo> &issue() const { return m_issue; }
    // The draft cards of the user's unsent replies, newest first.
    const QList<conversation::DraftCard> &drafts() const { return m_drafts; }
    // The entry held for member id; null when none.
    reading::LoadedPtr loaded(const QString &id) const { return m_loaded.value(id); }
    QStringList loadedIds() const { return m_loaded.keys(); }
    // The summary as last known.
    const ThreadSummary &summary() const { return m_summary; }
    ConversationHost *host() const { return m_host; }
    const Catalog &catalog() const { return *m_tr; }

signals:
    // After every change of thread or model.
    void changed(malachi::convview::ConversationController::Change change);
    // A card's entry has news (a half of it arrived through needsBody).
    void loadedChanged(const QString &id);

private:
    // needsBody's answer, while the controller is alive.
    void fetched(quint64 g, quint64 bg, const QString &id, bool full, const reading::LoadedPtr &lm);
    void reset();
    void requestMembers();
    void open(const QList<MessageSummary> &members, const QList<MessageSummary> &sent, const QJsonArray &drafts,
              const Account &own);
    void buildFromListing(const ThreadMembers &mem);
    Account ownAccount() const;

    ConversationHost *m_host;
    const Catalog *m_tr;
    QString m_thread;
    QString m_account;
    std::optional<conversation::Model> m_model;
    std::optional<IssueInfo> m_issue;
    QHash<QString, reading::LoadedPtr> m_loaded;
    QList<MessageSummary> m_members;
    QList<MessageSummary> m_sent;
    QList<conversation::DraftCard> m_drafts;
    reading::QuotedReveal m_quoted;
    QHash<QString, bool> m_pending;
    QSet<QString> m_noGet;
    ThreadSummary m_summary;
    std::optional<quint64> m_asked;
    std::optional<quint64> m_failed;
    bool m_listing = false;
    bool m_markTaken = false;
    quint64 m_gen = 0;
    quint64 m_bodyGen = 0;
};

// convIssueOf: the issue a model's card is built from, the thread's, else
// the newest member's.
std::optional<IssueInfo> issueOf(const ThreadSummary &t, const QList<MessageSummary> &members);

// wantsOffer (bulk.go): a newsletter or a mailing list, whose strip offers
// to unsubscribe (message.get tells how).
bool wantsOffer(const MessageSummary &s);

// convLayout: one layout of the conversation in the reading pane as the
// fan-out drives it.
class ConversationLayout {
public:
    virtual ~ConversationLayout() = default;
    // The controller's change. A hidden layout only forgets what goes, or
    // notes what to catch up with; it builds nothing.
    virtual void changed(ConversationController::Change change) = 0;
    // The news of a member's entry, for the layout shown only.
    virtual void loaded(const QString &id, const reading::LoadedPtr &lm) = 0;
    // Shows the layout (it catches up and opens at its start: the
    // timeline's top, the chat's end) or hides it (it lets go of its web
    // views and asks for nothing).
    virtual void setShown(bool on) = 0;
    // Scrolls one page down (up) for Space (Shift+Space) in the list; true
    // when the key was used.
    virtual bool pageBy(bool up) = 0;
};

// convFanout: the host's fan-out of the controller to its two layouts.
// Every change goes to both layouts, the news of a body only to the layout
// shown; the members that open the conversation are armed for the window's
// delayed mark-read once per selection, whichever layout shows; the
// controller's bodies are trimmed only with the near set of the layout
// shown; Space pages the layout shown.
class ConversationFanout {
public:
    ConversationFanout(ConversationController *ctrl, ConversationLayout *timeline, ConversationLayout *chat);

    // Makes the fan-out the controller's subscriber (connects its signals).
    void attach();
    // The layout shown (the timeline before showLayout ran).
    ConversationLayout *shown() const;
    // A change of the controller to both layouts; Opened arms the
    // mark-read (takeMarkRead).
    void changed(ConversationController::Change change);
    // The news of a member's entry to the layout shown.
    void loaded(const QString &id);
    // Shows the chat (chat) or the timeline: the other is hidden first.
    // False when that layout shows already.
    bool showLayout(bool chat);
    // The members whose bodies layout from keeps near: the controller
    // trims with them, only for the layout shown.
    void near(ConversationLayout *from, const QSet<QString> &near);
    // Pages the layout shown.
    bool pageBy(bool up);

    bool chatShown() const { return m_chatShown; }
    bool started() const { return m_started; }

    // Arms the window's delayed mark-read for members.
    std::function<void(const QStringList &)> markRead;
    // The host's own part of a change (the spinner), before the layouts.
    std::function<void(ConversationController::Change)> onChange;
    // The controller's budget of held bodies for trim; 0 is HeldBytes.
    qint64 heldBytes = 0;

private:
    ConversationController *m_ctrl;
    ConversationLayout *m_timeline;
    ConversationLayout *m_chat;
    bool m_chatShown = false;
    bool m_started = false;
};

// What chatLive decided: the bubbles near the viewport (their bodies are
// asked for) and those of them that show their HTML in a web view.
struct ChatLiveSet {
    QSet<QString> near;
    QSet<QString> web;
};

// chatLive: asks for the bodies of the bubbles near the viewport (ids, the
// messages of the rows at frames), each with message.get as well when the
// summary has attachments, and of those whose body renders as HTML (html,
// same indices) the ones that get a web view: liveCards measured from the
// end, MaxLiveWebViews at most.
ChatLiveSet chatLive(ConversationController *ctrl, const QStringList &ids, const QList<Span> &frames,
                     const QList<bool> &html, const Span &visible);
// chatNear: chatLive without web views; the near set, for the trim.
QSet<QString> chatNear(ConversationController *ctrl, const QStringList &ids, const QList<Span> &frames,
                       const Span &visible);

// What a double click opens (the rule of chatActivate, and of a double
// click on a card's header, which opens as the list's row does).
struct Activation {
    enum Kind {
        None,        // a centred row, a member no longer shown: nothing
        OpenMessage, // the message in a window of its own (a Drafts folder's in compose)
        EditDraft,   // the draft in the compose window (a comment draft in the comment window)
    };
    Kind kind = None;
    MessageSummary message; // OpenMessage
    Draft draft;            // EditDraft
};

// The decision of a double click on the bubble of row, without acting.
Activation chatActivation(const ConversationController &ctrl, const conversation::ChatRow &row);
// The decision of a double click on the header of the card of member id
// in the timeline: the message opens as its list row does.
Activation cardActivation(const ConversationController &ctrl, const QString &id);
// Acts on an activation through the controller's host.
void activate(ConversationController &ctrl, const Activation &a);
// chatActivate: chatActivation, acted on.
void chatActivate(ConversationController &ctrl, const conversation::ChatRow &row);

} // namespace convview
} // namespace malachi
