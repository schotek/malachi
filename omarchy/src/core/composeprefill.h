// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// What a compose window starts with: the port of
// ui/internal/compose/prefill.go (Params, FromDraft, Prefill, ReplySubject,
// ForwardSubject), of bodyLayout of ui/internal/compose/quoted.go and of
// ui/internal/compose/mailto.go (ParseMailto).
//
// Go's compose.Params is ComposeContent here: ComposeParams
// (core/composeparams.h) is the request that opens a window, this is what
// the window's fields are filled with once draft.create, draft.open or the
// fallback answered. Kind and Source are ComposeKind and ComposeSource of
// composeparams.h; Attribution is composeopen::attribution.
//
// Everything of a Source is hostile input: the fallback quote escapes all
// of it, only this file's own tags exist in the HTML it builds.
#pragma once

#include "core/apicompose.h"
#include "core/apireading.h"
#include "core/catalog.h"
#include "core/composebody.h"
#include "core/composeparams.h"

#include <optional>

namespace malachi::composeprefill {

// compose.Params.
struct ComposeContent {
    ComposeKind kind = ComposeKind::New;
    // Preselects the From identity; "" means the first account.
    QString accountId;
    QList<Address> to;
    QList<Address> cc;
    QList<Address> bcc;
    QString subject;
    // Goes into the editor document verbatim and must be safe: only the
    // daemon's sanitiser (fromDraft through composebody::draftBody),
    // prefill and parseMailto produce it.
    QString bodyHtml;
    QString inReplyTo;
    QString forwarding;
    // What the daemon imported for the draft; the first draft.save binds
    // them.
    QList<DraftAttachment> attachments;
    // What the daemon's sanitiser removed from the quoted original.
    BlockedContent blocked;
    // How many parts of the original draft.create did not take along.
    int skipped = 0;
    // The saved draft the window edits; "" for a new one. replaces is the
    // message of the Drafts folder the first save takes over.
    QString draftId;
    int version = 0;
    QString replaces;
    // The issue a comment draft goes to; none for an e-mail.
    std::optional<DraftComment> comment;
    // The line above the quoted original, "" when not known.
    QString attribution;
    // The user's own text to start the editor with (safe HTML); "" = the
    // editor starts empty.
    QString ownHtml;
};

// A draft.create or draft.open result as window content.
ComposeContent fromDraft(ComposeKind kind, const Draft &draft, const BlockedContent &blocked);

// The reply / reply-all / forward content built here: the fallback when
// draft.create cannot be asked, quoting the plain text only.
ComposeContent prefill(ComposeKind kind, const ComposeSource &src, const Address &self, const Catalog &tr);

// "Re: " + subject without existing prefixes (idempotent). The prefixes
// are not translated.
QString replySubject(const QString &subject);
// "Fwd: " + subject without existing prefixes.
QString forwardSubject(const QString &subject);

// The body laid out: only a window shows an original apart and starts with
// the user's own text; an inline pane and a draft opened from Drafts keep
// the body whole.
composebody::Layout bodyLayout(const ComposeContent &content, bool window = true);

// A mailto: URI as content; only to, cc, bcc, subject and body are
// honoured, the body escaped. False for what is not a mailto: URI.
bool parseMailto(const QString &uri, ComposeContent *out);

} // namespace malachi::composeprefill
