// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/composebody/layout.go: the body of a compose window
// in two parts. A new reply or forward starts with the daemon's complete
// quoted original (draft.create), which the window shows apart from the
// editor, in a read-only panel under it; the editor starts empty. The
// panel's checkbox decides whether the saved draft and the message include
// the original. Anything else, a draft opened from the Drafts folder above
// all (its body may hold the user's edits) and a comment, opens whole in
// the editor: nothing here looks for a quotation inside a body or splits
// one. Pure logic.
#pragma once

#include "core/apicompose.h"

#include <QString>

namespace malachi::composebody {

// The editor's body above an original shown apart (EmptyBody).
inline constexpr char EmptyBody[] = "<p><br></p>";

// The body's two parts: what the editor shows and the original the panel
// shows (empty without one).
struct Layout {
    QString editorHtml;
    QString quotedHtml;

    // New: lays bodyHtml out for a window of `mode`. A reply, a reply to
    // all or a forward that is not a comment, with a body, has its body as
    // the original and an empty editor; everything else has its body in
    // the editor. A caller that must keep a body whole (a draft opened
    // from Drafts) passes ComposeMode::New.
    static Layout make(ComposeMode mode, bool comment, const QString &bodyHtml);

    // WithOwn: this layout with `own`, the user's own text written before
    // the window opened (the quick-reply bar; already safe HTML), in the
    // editor in place of what it would start with; the original apart
    // stays as it is. An empty `own` changes nothing.
    Layout withOwn(const QString &own) const;

    // Whether the window shows an original apart.
    bool hasQuote() const { return !quotedHtml.isEmpty(); }

    // The body to save and send: the editor's own HTML, and below it, when
    // included, the original.
    QString html(const QString &own, bool include) const;

    // The plain text of the body to save and send: the editor's own text
    // and, when included, a blank line and the panel's text of the
    // original.
    QString text(const QString &own, const QString &quote, bool include) const;
};

// DraftBody: the body of a draft (draft.create, draft.open) as HTML for a
// window or a quick reply: its htmlBody, safe since the daemon's sanitiser
// produced it; a draft without one has its textBody escaped (escapeText).
QString draftBody(const Draft &draft);

// EscapeText: escapes plain text for HTML as Go's html.EscapeString does
// (& < > " ' become &amp; &lt; &gt; &#34; &#39;) and turns newlines (CRLF
// included) into <br>.
QString escapeText(const QString &text);

} // namespace malachi::composebody
