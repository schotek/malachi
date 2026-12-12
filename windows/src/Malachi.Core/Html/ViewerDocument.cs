// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/HTML/ViewerDocument.swift; GTK:
// ui/internal/htmlview/document.go (CSP, columnCSS, baseCSS, compactCSS,
// Document, CompactDocument); ChatDocument, the chat bubble's variant
// (the preference conversation-chat-html), is the clients' own.
//
// The page the message viewer loads, byte for byte GTK's and macOS's with
// one addition: a fixed <title> right after the charset (docs/windows-port.md
// §6.2). WebView2 reports the document's title to its host, which shows it
// in places other processes can read (UI Automation, the window title if a
// host ever used it); a <title> the sanitised fragment might carry comes
// after this one, and only the first counts. The WebView2 layer sends the
// CSP as a response header as well.

using System;
using System.Linq;

namespace Malachi.Core.Html;

/// <summary>The document around a sanitised message body.</summary>
public static class ViewerDocument
{
    /// <summary>
    /// htmlview.CSP: the document's Content-Security-Policy: no network at
    /// all, images only from the application's own scheme (message parts)
    /// and data: URIs (what the daemon inlined), styles only inline.
    /// </summary>
    public const string Csp = "default-src 'none'; img-src malachi-cid: data:; style-src 'unsafe-inline'";

    /// <summary>The document's fixed title (a brand name, not translated).</summary>
    public const string Title = "Malachi Mail"; // Windows-only string

    /// <summary>
    /// htmlview.baseCSS: the author-level baseline under the message's own
    /// styles: a light canvas whatever the desktop theme, pictures and
    /// preformatted text that do not overflow, a plain sans-serif for text
    /// the mail leaves unstyled. The message sits in #malachi-column, the
    /// column of the headers above it: 900 wide at most, centred, its text 24
    /// in from the sides like theirs; a classic scrollbar narrows the page but
    /// not the headers' pane, so the column moves right by half its width
    /// while there is room.
    /// </summary>
    public const string BaseCss = ColumnHead + "12px 24px 24px" + ColumnTail;

    /// <summary>
    /// htmlview.compactCSS: <see cref="BaseCss"/> for a card of the
    /// conversation view: 4 above and below the body, the card's 14 at the
    /// sides (ConversationLayout.CardPaddingH). The card's own header sits
    /// right above the body and its edges are the card's.
    /// </summary>
    public const string CompactCss = ColumnHead + "4px 14px" + ColumnTail;

    // htmlview.columnCSS around its padding.
    private const string ColumnHead =
        "html, body { margin: 0; padding: 0; background: #ffffff; color: #000000; }\n"
        + "body { font-family: sans-serif; line-height: 1.35; overflow-wrap: anywhere; }\n"
        + "#malachi-column { display: block !important; box-sizing: border-box !important; width: min(100%, 900px) !important; margin: 0 auto !important; padding: ";

    private const string ColumnTail =
        " !important; position: relative !important; left: min(calc((100vw - 100%) / 2), max(0px, calc((100% - 900px) / 2))) !important; }\n"
        // The column's first block loses its top margin: a message that
        // opens with a paragraph starts as far under the headers as one
        // that opens with bare text, and as plain text does.
        + "#malachi-column > :first-child { margin-top: 0 !important; }\n"
        + "img { max-width: 100%; }\n"
        + "pre { white-space: pre-wrap; }\n"
        + "table { max-width: 100%; }\n"
        + "blockquote { margin: 0.5em 0 0.5em 1em; padding-left: 0.75em; border-left: 2px solid #c0c0c0; }\n"
        + FoldCss;

    /// <summary>
    /// htmlview.foldCSS: the folded quoted history of a body (message.body
    /// foldQuoted, docs/api.md): the daemon puts a
    /// <c>&lt;details class="malachi-quoted"&gt;</c> toggle where the history
    /// starts and marks its nodes <c>malachi-quoted-more</c>; this sheet hides
    /// them while the toggle is closed and draws the toggle as the small
    /// "•••" button. A bubble of the chat hides the toggle too
    /// (<see cref="ChatFitCss"/>). On Windows the toggle's face is a link
    /// (<see cref="Folded"/>): the view's page script is off, so the host
    /// opens and closes it (<see cref="FoldToggleScript"/>). The link covers
    /// the whole button and the summary takes neither a click nor the focus:
    /// a summary toggles its details by itself, which the host would never
    /// hear of, and the card would keep the height of the other state.
    /// </summary>
    public const string FoldCss =
        "html:has(details.malachi-quoted:not([open])) .malachi-quoted-more { display: none !important; }\n"
        + "details.malachi-quoted { display: block !important; margin: 10px 0 !important; padding: 0 !important; border: 0 !important; }\n"
        + "details.malachi-quoted > summary { display: inline-block !important; list-style: none !important; margin: 0 !important; padding: 0 !important; border: 0 !important; border-radius: 6px !important; background: #e9e9ee !important; color: #5c5c66 !important; font: 700 12px/1 sans-serif !important; letter-spacing: 1px !important; cursor: default !important; -webkit-user-select: none !important; user-select: none !important; pointer-events: none !important; }\n"
        + "details.malachi-quoted > summary::-webkit-details-marker { display: none !important; }\n"
        + "details.malachi-quoted > summary:hover { background: #dedee5 !important; }\n"
        + "details.malachi-quoted[open] > summary { background: #d4d4dc !important; }\n"
        + "details.malachi-quoted > summary:focus { outline: none !important; }\n"
        + "details.malachi-quoted > summary:focus-visible { outline: 2px solid Highlight !important; outline-offset: 1px !important; }\n"
        + "details.malachi-quoted > summary > a { display: inline-block !important; padding: 2px 9px 4px !important; border-radius: 6px !important; color: inherit !important; text-decoration: none !important; cursor: default !important; outline: none !important; pointer-events: auto !important; }\n"
        + "details.malachi-quoted > summary > a:focus-visible { outline: 2px solid Highlight !important; outline-offset: 3px !important; }";

    /// <summary>
    /// The address of the toggle's link (<see cref="Folded"/>): a reserved
    /// name (<c>.invalid</c>), which the view never loads; a navigation to it
    /// is the user's click on the toggle, and the view answers it with
    /// <see cref="FoldToggleScript"/>.
    /// </summary>
    public const string FoldToggleUri = "https://fold.malachi.invalid/";

    // The toggle exactly as the sanitiser writes it
    // (backend/internal/sanitize/fold.go). Only the sanitiser writes the
    // class, so only its toggle matches.
    private const string FoldToggle = "<details class=\"malachi-quoted\"><summary>\u2022\u2022\u2022</summary>";

    /// <summary>
    /// htmlview.Folded: <paramref name="body"/> with its fold (if any) open or
    /// closed and labelled: the <c>open</c> attribute, the summary's
    /// <c>title</c> and <c>aria-label</c>, and the two labels for
    /// <see cref="FoldToggleScript"/> (<c>data-malachi-show</c>,
    /// <c>data-malachi-hide</c>; the sanitiser drops every <c>data-</c>
    /// attribute of the mail, so these are the application's). The three
    /// bullets are a link to <see cref="FoldToggleUri"/>, whose activation
    /// the host turns into the toggle, since no script of the page runs.
    /// Only the first toggle is the sanitiser's fold; a body without one is
    /// returned as it is.
    /// </summary>
    public static string Folded(string body, bool open, string show, string hide)
    {
        ArgumentNullException.ThrowIfNull(body);
        var i = body.IndexOf(FoldToggle, StringComparison.Ordinal);
        if (i < 0)
        {
            return body;
        }
        var label = open ? hide : show;
        var toggle = "<details class=\"malachi-quoted\"" + (open ? " open=\"\"" : "") + "><summary tabindex=\"-1\" title=\"" + Escape(label)
            + "\" data-malachi-show=\"" + Escape(show) + "\" data-malachi-hide=\"" + Escape(hide) + "\"><a href=\"" + FoldToggleUri
            + "\" aria-label=\"" + Escape(label) + "\">\u2022\u2022\u2022</a></summary>";
        return string.Concat(body.AsSpan(0, i), toggle, body.AsSpan(i + FoldToggle.Length));
    }

    /// <summary>
    /// The host's script for a click on the toggle's link: it opens or closes
    /// the fold, swaps the tooltip and the link's accessible name, and
    /// returns whether the fold is open now (JSON <c>true</c>/<c>false</c>,
    /// <c>null</c> without a fold).
    /// </summary>
    public const string FoldToggleScript =
        "(function () { var d = document.querySelector('details.malachi-quoted'); if (!d) { return null; } d.open = !d.open; "
        + "var s = d.querySelector('summary'); var a = s ? s.querySelector('a') : null; "
        + "var l = s ? s.getAttribute(d.open ? 'data-malachi-hide' : 'data-malachi-show') : null; "
        + "if (l) { s.setAttribute('title', l); if (a) { a.setAttribute('aria-label', l); } } return d.open; })()";

    // A label for a double-quoted attribute.
    private static string Escape(string s) =>
        s.Replace("&", "&amp;", StringComparison.Ordinal).Replace("\"", "&quot;", StringComparison.Ordinal)
            .Replace("<", "&lt;", StringComparison.Ordinal).Replace(">", "&gt;", StringComparison.Ordinal);

    /// <summary>
    /// htmlview.Document: wraps a sanitised body fragment in the page the view
    /// loads. The fragment is inserted verbatim: it is the sanitiser's output
    /// and nothing else may ever be passed here.
    /// </summary>
    public static string Document(string body) => Page(body, BaseCss);

    /// <summary>
    /// htmlview.CompactDocument: <see cref="Document"/> for a card of the
    /// conversation view: the same policy, the column's padding cut to the
    /// card's (<see cref="CompactCss"/>). The fragment is the sanitiser's
    /// output of one message and nothing else.
    /// </summary>
    public static string CompactDocument(string body) => Page(body, CompactCss);

    /// <summary>
    /// The stylesheet that neutralises every background of a message in a
    /// bubble of the chat layout (the preference conversation-chat-html): the
    /// bubble's own background (the card colour, the accent tint of the
    /// user's own) shows through the transparent view, whatever the mail
    /// paints. The cards keep their white paper and never get it.
    /// </summary>
    public const string ChatNeutralCss =
        "html, body, *, *::before, *::after { background-color: transparent !important; background-image: none !important; }";

    /// <summary>
    /// The guard of a bubble's document against a scroll bar of its own: the
    /// view is as tall as the document (CardSize, the governor), and a
    /// rounding difference must never show a bar; the column is a block
    /// formatting context (flow-root), so that without its padding the
    /// margins of the message's first and last blocks stay inside it and
    /// CardSize, which measures the column, covers the whole document.
    /// </summary>
    public const string ChatFitCss =
        "details.malachi-quoted { display: none !important; }\n"
        + "html, body { overflow: hidden !important; margin: 0 !important; }\n"
        + "#malachi-column { display: flow-root !important; }";

    /// <summary>
    /// <see cref="CompactCss"/> for a bubble of the chat layout: no padding
    /// of the column (the bubble's own padding frames the document, as it
    /// does its text), <see cref="ChatNeutralCss"/> and
    /// <see cref="ChatFitCss"/>.
    /// </summary>
    public const string ChatCss = ColumnHead + "0" + ColumnTail + "\n" + ChatNeutralCss + "\n" + ChatFitCss;

    /// <summary>
    /// <see cref="CompactDocument"/> for a bubble of the chat layout
    /// (<see cref="ChatCss"/>): the same policy and fragment, no background of
    /// the mail, no frame of its own. <paramref name="palette"/> (the dark
    /// theme, high contrast) forces the text and the links to the colours of
    /// the bubbles' text, because the mail's dark text would sit on a dark
    /// bubble; null (the light theme) keeps the mail's colours. The fragment
    /// is the sanitiser's output of one message and nothing else.
    /// </summary>
    public static string ChatDocument(string body, ChatPalette? palette) => ChatDocument(body, palette, ChatFontSize);

    /// <summary>
    /// The text bubbles' body size at 100 % text zoom, in CSS pixels (Mail's
    /// chat BaseBodyFontSize, 14 DIPs); the text zoom scales it as it scales
    /// the text bubbles, through the document's CSS zoom (ViewerZoom).
    /// </summary>
    public const double ChatFontSize = 14;

    /// <summary>The text bubbles' font (the system UI font of WinUI's TextBlock), for every element of a chat bubble's document.</summary>
    public const string ChatFontFamily = "\"Segoe UI Variable Text\", \"Segoe UI\", system-ui, sans-serif";

    /// <summary>
    /// <see cref="ChatDocument(string, ChatPalette?)"/> with the text bubbles'
    /// font at <paramref name="fontSize"/> CSS pixels (before the text zoom)
    /// forced on every element: the message's own families and sizes give
    /// way, its weights, styles and decorations stay.
    /// </summary>
    public static string ChatDocument(string body, ChatPalette? palette, double fontSize)
    {
        if (!(fontSize > 0) || double.IsInfinity(fontSize) || fontSize > 200)
        {
            fontSize = ChatFontSize;
        }
        var size = fontSize.ToString("0.##", System.Globalization.CultureInfo.InvariantCulture);
        var css = ChatCss + "\n* { font-family: " + ChatFontFamily + " !important; font-size: " + size
            + "px !important; line-height: 1.33 !important; }";
        if (palette is not null && IsColor(palette.Text) && IsColor(palette.Link))
        {
            css += "\n* { color: " + palette.Text + " !important; }\na, a * { color: " + palette.Link + " !important; }";
        }
        return Page(body, css);
    }

    // A colour the app passes in (never the mail's): rgb()/rgba() with
    // numbers, #rrggbb(aa), or a CSS keyword such as CanvasText; anything
    // else is left out, so nothing but a colour reaches the stylesheet.
    internal static bool IsColor(string? c)
    {
        if (string.IsNullOrEmpty(c) || c.Length > 40)
        {
            return false;
        }
        if (c.All(char.IsAsciiLetter))
        {
            return true;
        }
        if (c[0] == '#')
        {
            return c.Length is 7 or 9 && c.Skip(1).All(char.IsAsciiHexDigit);
        }
        if ((c.StartsWith("rgb(", StringComparison.Ordinal) || c.StartsWith("rgba(", StringComparison.Ordinal)) && c[^1] == ')')
        {
            var inner = c[(c.IndexOf('(', StringComparison.Ordinal) + 1)..^1];
            return inner.All(ch => char.IsAsciiDigit(ch) || ch is ',' or '.' or ' ');
        }
        return false;
    }

    private static string Page(string body, string css)
    {
        ArgumentNullException.ThrowIfNull(body);
        return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>" + Title
            + "</title><meta http-equiv=\"Content-Security-Policy\" content=\"" + Csp + "\"><style>" + css
            + "</style></head><body><div id=\"malachi-column\">" + body + "</div></body></html>";
    }
}

/// <summary>
/// The colours a bubble of the chat layout forces on its document
/// (<see cref="ViewerDocument.ChatDocument"/>): the bubbles' text and link
/// colours of the dark theme, or the system colours of high contrast.
/// </summary>
/// <param name="Text">The text's colour (rgb(a), #hex or a CSS keyword).</param>
/// <param name="Link">The links' colour.</param>
public sealed record ChatPalette(string Text, string Link);
