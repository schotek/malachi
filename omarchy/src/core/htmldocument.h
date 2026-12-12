// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/htmlview/document.go, fold.go and size.go: the page a
// locked web view loads for a sanitised body, byte for byte the GTK
// client's, the fold of the quoted history and what the host takes from the
// two scripts of its own.
//
// Nothing here knows a web engine. The fragment handed to document() is the
// sanitiser's output (message.body's html) and nothing else may ever be
// passed; the result goes to the locked view only.
#pragma once

#include <QJsonValue>
#include <QString>

namespace malachi::htmlview {

// The document's Content-Security-Policy: no network at all, images only
// from the application's own scheme (message parts) and data: URIs (what
// the daemon inlined), styles only inline. The view's own default policy is
// the same string; the document repeats it as a <meta>.
extern const QString CSP;

// The sheets (baseCSS, compactCSS, printCSS of the Go package).
QString columnCSS(const QString &padding);
QString baseCSS();
QString compactCSS();
QString printCSS();
// The fold's part of every sheet but the chat's.
extern const QString foldCSS;

// An sRGB colour of the chat's document, written as #rrggbb.
struct Colour {
    quint8 r = 0;
    quint8 g = 0;
    quint8 b = 0;
    QString css() const;
};

// The dark style of the reader's and the cards' page (Omarchy, the
// owner's wish; GTK keeps those on white and darkens only the chat's
// bubbles): the theme's background under the mail, its text and link
// colours over every colour of the content, as the chat's dark style.
struct PageStyle {
    bool dark = false;
    Colour back;
    Colour text;
    Colour link;
    // A font family every element of the page takes (the system font, when
    // the preference uniform-message-font is on); "" leaves the message's own.
    QString font;
    // With font, the size every element takes, in CSS pixels (the plain
    // body's); 0 leaves the message's own sizes.
    double fontPx = 0;
};
// The sheet's tail for `style`: dark, everything in the theme's colours;
// light, the theme's paper under the page and its ink where the message
// sets none; "" without colours.
QString pageDarkCSS(const PageStyle &style);
// The sheet's tail for `style.font`; "" when it has none.
QString pageFontCSS(const PageStyle &style);

// The page of the reader, of a conversation card and of the print.
QString document(const QString &body, const PageStyle &style = PageStyle());
QString compactDocument(const QString &body, const PageStyle &style = PageStyle());
QString printDocument(const QString &body);

// How a bubble of the chat layout shows a message's HTML (ChatStyle).
struct ChatStyle {
    bool dark = false;
    Colour text;
    Colour link;
    QString font;      // "" = the system UI stack
    double fontPx = 0; // 0 = the document's own sizes
};

extern const QString chatSystemFonts;
extern const QString chatNeutralCSS;
extern const QString chatFitCSS;
// A family name as a CSS string, or "" when it holds anything but letters,
// digits, spaces, '-', '_' and '.'.
QString chatFontFamily(const QString &name);
QString chatFontCSS(const ChatStyle &style);
QString chatCSS(const ChatStyle &style);
QString chatDocument(const QString &body, const ChatStyle &style);

// --- the fold of the quoted history (fold.go) ---------------------------------

// The toggle's tooltip and accessible name while the history is hidden
// (show) and while it shows (hide), translated by the caller.
struct FoldLabels {
    QString show;
    QString hide;
};

// The toggle exactly as the sanitiser writes it.
extern const QString foldToggle;

// html.EscapeString of Go: & < > " ' as &amp; &lt; &gt; &#34; &#39;.
QString escapeHtml(const QString &text);

// `body` with its fold (if any) open or closed and labelled. Only the first
// toggle is the sanitiser's; a body without one comes back as it is.
QString folded(const QString &body, bool open, const FoldLabels &labels);

// --- the view's own scripts (size.go, fold.go) -------------------------------

// The isolated script world of the two scripts, and their handlers, which
// are registered in that world alone.
extern const QString sizeWorld;   // "malachi-size"
extern const QString sizeHandler; // "size"
extern const QString foldHandler; // "fold"
// A reported height is capped at this many CSS pixels.
inline constexpr double MaxReportedCSS = 1 << 20;

// The post function of WebKitGTK for a handler:
// "window.webkit.messageHandlers.<handler>.postMessage".
QString webkitPost(const QString &handler);

// The size script: reports {h: <height of #malachi-column in CSS pixels>,
// v: <the report followed a change of the view's height alone>} whenever
// the height changes. `post` is the JavaScript expression of a function
// taking the one value; empty = webkitPost(sizeHandler), which gives the
// GTK client's script byte for byte.
QString sizeScript(const QString &post = QString());
// The fold script: reports true (opened) or false (closed) when the user
// toggles the fold, and swaps the toggle's title and aria-label. `post` as
// above; empty = webkitPost(foldHandler).
QString foldScript(const QString &post = QString());

// A reported height as the host takes it: a finite number that is not
// negative, capped at MaxReportedCSS; false for anything else.
bool validHeight(double h, double *out);

// A message of the size script: an object whose h is a number
// (validHeight) and whose v, when a boolean, is the viewport flag.
// Anything else is dropped (false).
bool readSize(const QJsonValue &message, double *css, bool *viewport);
// A message of the fold script: a boolean and nothing else.
bool readFold(const QJsonValue &message, bool *open);

// CSS pixels of the document as device-independent pixels of a view with
// the zoom factor: rounded up.
int sizePixels(double css, double zoom);

} // namespace malachi::htmlview
