// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The rules of opening a compose window from mail: a port of the pure
// parts of ui/internal/window/compose_open.go (composeSource,
// forwardNeedsDownload, replyNeedsDownload, askForwardWithout, composeWhat,
// composeFallbackText), of ui/internal/window/drafts.go
// (draftOpenUnsupported, draftOpenErrorText, skippedText), of
// compose.Attribution (ui/internal/compose/prefill.go) and of the two
// toasts of ui/internal/compose/draft.go (QueuedText, SendFailedText).
#pragma once

#include "core/catalog.h"
#include "core/composeparams.h"
#include "core/loadedmessage.h"
#include "core/rpcclient.h"

namespace malachi::composeopen {

// composeTimeout bounds draft.create and draft.open: the daemon re-reads
// the original and copies its pictures.
inline constexpr int ComposeTimeoutMs = 30000;

// The line above a quote in the user's language: "On <date>, <sender>
// wrote:" for a reply, the header block of a forwarded message. Plain text,
// lines separated by "\n", nothing escaped. Nothing for a new message or a
// draft. Never longer than MaxDraftAttributionBytes of UTF-8.
QString attribution(ComposeKind kind, const ComposeSource &src, const Catalog &tr);

// What the pane knows about the message: the summary, bettered by the full
// headers and the text when they were loaded.
ComposeSource composeSource(const QString &id, const MessageSummary &s, const reading::LoadedPtr &lm);

// Whether a forward of the message should download it first: an attachment
// is on the mail server only, or the body has not been downloaded yet.
// Without the full message in the cache nothing is known, so it downloads
// as well.
bool forwardNeedsDownload(const reading::LoadedPtr &lm);

// Whether a reply should download the message first: the body on display
// counts pictures of the quote that are on the mail server only.
bool replyNeedsDownload(const reading::LoadedPtr &lm);

// Whether a failed download before a forward is a question for the user
// (forward without the attachments, or not at all): not without a daemon
// to ask, for a daemon that cannot download, or for a message over the
// daemon's cap.
bool askForwardWithout(const CallError &error);

// Names the action for an error toast.
QString composeWhat(ComposeKind kind, const Catalog &tr);

// The toast when draft.create failed and the window opens with the plain
// quote instead: "" when there is no daemon to ask or it does not offer the
// call (the fallback is the normal course then).
QString composeFallbackText(const QString &what, const CallError &error, const Catalog &tr);

// A daemon that does not offer draft.open.
bool draftOpenUnsupported(const CallError &error);
// The toast for a failed draft.open.
QString draftOpenErrorText(const CallError &error, const Catalog &tr);
// How many parts of a draft could not be taken along.
QString skippedText(int n, const Catalog &tr);

// The toast after Send: "Message queued for sending", or a comment's.
QString queuedText(bool comment, const Catalog &tr);
// The toast after a failed send of what sends without a window.
QString sendFailedText(const CallError &error, const Catalog &tr);

} // namespace malachi::composeopen
