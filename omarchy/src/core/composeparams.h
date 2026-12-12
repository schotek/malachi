// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// What opens a compose window: the request the actions layer hands to
// whoever owns the compose sessions (ActionsController::composeRequested).
// The names are those of ui/internal/compose/prefill.go (Kind, Source) and
// of what ui/internal/window/compose_open.go and drafts.go put together
// before a window opens.
//
// In the GTK client the main window calls draft.create itself and opens the
// compose window with the answer. Here the request carries what that call
// needs (createParams), and the compose session makes it: the session is
// what turns the answer into its fields, and what falls back to the plain
// quote (source) when the daemon cannot answer. Whoever takes a request
// tells the actions controller how it ended (composeOpened or
// composeAbandoned with requestId), which releases the one-window-per-
// message guard and lets the quick-reply bar clear its text.
#pragma once

#include "core/apicompose.h"
#include "core/apimessages.h"

#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {

// compose.Kind.
enum class ComposeKind { New, Reply, ReplyAll, Forward, Edit };

// Kind.Mode: the mode of draft.create; New for what creates nothing.
inline ComposeMode composeModeOf(ComposeKind kind) {
    switch (kind) {
    case ComposeKind::Reply:
        return ComposeMode::Reply;
    case ComposeKind::ReplyAll:
        return ComposeMode::ReplyAll;
    case ComposeKind::Forward:
        return ComposeMode::Forward;
    case ComposeKind::New:
    case ComposeKind::Edit:
        break;
    }
    return ComposeMode::New;
}

// compose.Source: what the caller knows about the message being replied to
// or forwarded. Every field is hostile input.
struct ComposeSource {
    QString id;
    QList<Address> from;
    QList<Address> replyTo;
    QList<Address> to;
    QList<Address> cc;
    QString subject;
    QDateTime date; // invalid when unknown
    QString text;   // the plain text of the body, when it was loaded
};

struct ComposeParams {
    // Names the request to composeOpened and composeAbandoned; 0 for a
    // request nothing waits for (a new message, a draft already opened).
    int requestId = 0;
    ComposeKind kind = ComposeKind::New;
    // The account the draft is written in; "" leaves a new message its
    // first identity.
    QString accountId;
    // Reply, ReplyAll, Forward: the message. Forward of several: messageIds
    // (2 to MaxForwardMessages) and no messageId.
    QString messageId;
    QStringList messageIds;
    // The account of the message when it is not accountId's (a forward of
    // an issue written in a mail account).
    QString messageAccountId;
    // The line above the quote, for draft.create and for the fallback.
    QString attribution;
    // The user's own text written before the window (the quick-reply bar),
    // as HTML of the editor; the window opens changed with it.
    QString ownHtml;
    // New: a mailto: URI the daemon parses (draft.create's mailto).
    QString mailto;
    // Reply on an account that comments: the window is a comment's. There
    // is no attribution, and no fallback either: without a comment draft
    // from the daemon there is nothing to write, only the toast.
    bool comment = false;
    // What the pane knows of the message, for the plain quote when the
    // daemon cannot answer (compose.Prefill); none for a comment, for
    // several messages and for a draft.
    std::optional<ComposeSource> source;
    // Edit: the draft as draft.open answered it (the saved draft the
    // message is the copy of, or one built from it with `replaces`), with
    // what its sanitiser removed. The session edits it and calls nothing.
    std::optional<Draft> draft;
    BlockedContent blocked;
    // Edit of a saved draft known by its id only (a conversation's draft
    // card): the session reads it with draft.get.
    QString draftId;

    // The parameters of draft.create for this request (Reply, ReplyAll,
    // Forward, and New with a mailto).
    DraftCreateParams createParams() const {
        DraftCreateParams p;
        p.accountId = accountId;
        p.mode = composeModeOf(kind);
        p.messageId = messageId;
        p.messageIds = messageIds;
        p.messageAccountId = messageAccountId;
        p.attribution = attribution;
        p.mailto = mailto;
        return p;
    }
};

} // namespace malachi

Q_DECLARE_METATYPE(malachi::ComposeParams)
