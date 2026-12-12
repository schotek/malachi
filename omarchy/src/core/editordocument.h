// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/editor/document.go: the page the compose editor
// loads around the body of a message being written, byte for byte the GTK
// client's, and what this client's browser engine needs beside it (the
// Windows client's Malachi.Core EditorDocument has the same additions).
//
// Nothing here knows a web engine. The body is inserted verbatim: callers
// own escaping. The only producers are the prefill of the compose window
// (escaped), draft HTML the daemon returned (sanitised in compose mode) and
// the editor's own previous content.
#pragma once

#include <QString>

namespace malachi::editor {

// The document's Content-Security-Policy, as its <meta> carries it: the
// editor stays offline; no remote pictures, scripts, fonts or frames load
// whatever gets pasted; only inline (cid:) and data: pictures render.
// Scripts, handlers and javascript: addresses of pasted or quoted HTML are
// blocked by it (script-src falls back to default-src).
extern const QString CSP;

// editor.Document: the editor's page around body.
QString document(const QString &body);

// editor.ReadOnlyDocument: the same page with a body that is not editable
// (the compose window's quoted original). Only the template's own tag is
// touched, never the same text inside body.
QString readOnlyDocument(const QString &body);

// --- what this client adds -----------------------------------------------------

// The colours of the page: every one "#rrggbb", or the palette is not used
// at all (isValid). The editor shows what the user writes in the colours of
// the desktop's theme; nothing of it is part of the message (it stands in
// the page's head, and the body's innerHTML is what is saved and sent).
struct Palette {
    QString text;
    QString background;
    QString link;
    // The line and the text of a cited block (blockquote[type=cite]).
    QString quoteLine;
    QString quoteText;
    // The theme is a dark one: the engine's own parts (scroll bars, the
    // caret of a field) follow.
    bool dark = false;

    bool isValid() const;
};

// Whether colour is "#rrggbb" and nothing else.
bool isColour(const QString &colour);

// White paper: the colours mail is written for, the reading view's (black
// on white, the template's link and citation colours).
Palette whitePaper();

// The colours of a page that holds what the editor holds. The user's own
// words are in the theme's colours: a new message, and a reply or a
// forward whose original stands in its own panel under the editor. Somebody
// else's HTML is on white paper, like a message being read, because mail
// assumes white: the read-only page of the quoted original (readOnly), and
// a whole existing draft opened in the editor (wholeDraft: Edit from
// Drafts), which may hold a quoted original or what another client wrote.
Palette paletteFor(const Palette &theme, bool readOnly, bool wholeDraft);

// The sheet of palette; "" for one that is not valid.
QString paletteCSS(const Palette &palette);

// The editable page's body fills the view (less its own margins), so a
// click anywhere under the last line puts the caret there: in this engine
// a click under the body is a click on nothing. Not for a page whose height
// is measured (the sized mode, a read-only page): its body is as tall as
// what it holds.
extern const QString fillCSS;

// The size of the text the user writes, in CSS pixels: the desktop's text
// size, as the window around the editor has it. A size from 6 to 96 is one
// (isTextSize); anything else is the page's own 15 pixels. Like the
// colours it stands in the page's head and is no part of the message.
bool isTextSize(int px);
// The sheet of px; "" for a size that is none.
QString textSizeCSS(int px);

// The face of the text the user writes: a font family name (the system
// font, when the preference uniform-message-font asks for it). A name of
// letters, digits, spaces, dots, dashes and underscores is one (isFontFamily);
// anything else, "" too, is the page's own face. Like the text size it
// stands in the page's head and is no part of the message.
bool isFontFamily(const QString &family);
// The sheet of family; "" for a family that is none.
QString fontFamilyCSS(const QString &family);

struct Options {
    bool readOnly = false;
    // The body fills the view (fillCSS); ignored for a read-only page.
    bool fill = true;
    Palette palette; // not valid: the page's own colours (black on white)
    // The text size (isTextSize); ignored for a read-only page, which is
    // mail and keeps mail's sizes.
    int textPx = 0;
    // The face (isFontFamily); ignored for a read-only page, like textPx.
    QString fontFamily;
};

// document() or readOnlyDocument() with a second sheet after the
// template's own, holding what options ask for. Without any of it the
// result is exactly document() or readOnlyDocument().
QString document(const QString &body, const Options &options);

} // namespace malachi::editor
