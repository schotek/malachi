// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// ui/internal/htmlview/document.go: the page the message view loads.

import Foundation

/// htmlview.CSP: the document's Content-Security-Policy: no network at
/// all, images only from the application's own scheme (message parts) and
/// data: URIs (what the daemon inlined), styles only inline. GTK repeats
/// the view's default policy as a <meta>; a WKWebView has no default
/// policy, so the <meta> is the only carrier and must stay identical.
public let viewerCSP = "default-src 'none'; img-src malachi-cid: data:; style-src 'unsafe-inline'"

/// htmlview.baseCSS: the author-level baseline under the message's own
/// styles: a light canvas whatever the desktop theme (a mail designed for
/// white stays readable; adapting colours a mail did not set while
/// keeping the ones it did cannot be done safely), pictures and
/// preformatted text that do not overflow, and a plain sans-serif for
/// text the mail leaves unstyled.
///
/// The message sits in #malachi-column, the column of the headers above
/// it: 900 wide at most, centred, its text 24 in from the sides like
/// theirs (MessageViewController's clamps, whose tightening threshold
/// equals the maximum so that the two match). Text wraps at that width and
/// a centred newsletter stays centred; a layout with wider fixed widths (a
/// table quoted from Outlook) starts at the column's edge and reaches out
/// to the right, so the text above and below stays in line with the
/// headers. The column is our own element, !important, because mails reset
/// body's margins and padding in their <style> (which the sanitiser keeps).
/// A classic scrollbar narrows the page but not the headers' pane, so the
/// column moves right by half its width while there is room: `left` is
/// the smaller of half the scrollbar and half the room beside a 900 column.
/// The column's first block loses its top margin: a message that opens with
/// a paragraph then starts as far under the headers as one that opens with
/// bare text, and as plain text does.
///
/// A card of the conversation view (`viewerDocument(body:compact:)`) uses
/// the same sheet with the column's padding cut to the card's: the card's
/// own header sits right above the body and its edges are the card's, so
/// the reader's page margins would set the text a whole gap below the
/// header and in from the card's edge (`viewerCompactCSS`).
let viewerBaseCSS = viewerCSS(columnPadding: "12px 24px 24px")

/// `viewerBaseCSS` for a conversation card: 4 above and below the body,
/// the card's 14 at the sides (ConversationLayout.Metrics.cardPaddingH).
let viewerCompactCSS = viewerCSS(columnPadding: "4px 14px")

/// The sheet with the column's padding (`viewerBaseCSS`).
func viewerCSS(columnPadding: String) -> String {
    """
    html, body { margin: 0; padding: 0; background: #ffffff; color: #000000; }
    body { font-family: sans-serif; line-height: 1.35; overflow-wrap: anywhere; }
    #malachi-column { display: block !important; box-sizing: border-box !important; width: min(100%, 900px) !important; margin: 0 auto !important; padding: \(columnPadding) !important; position: relative !important; left: min(calc((100vw - 100%) / 2), max(0px, calc((100% - 900px) / 2))) !important; }
    #malachi-column > :first-child { margin-top: 0 !important; }
    img { max-width: 100%; }
    pre { white-space: pre-wrap; }
    table { max-width: 100%; }
    blockquote { margin: 0.5em 0 0.5em 1em; padding-left: 0.75em; border-left: 2px solid #c0c0c0; }
    """ + "\n" + viewerFoldCSS
}

/// The folded quoted history (message.body `foldQuoted`, docs/api.md): the
/// daemon puts a `<details class="malachi-quoted">` toggle where the
/// history starts and marks its nodes `malachi-quoted-more`; this sheet
/// hides them while the toggle is closed and draws the toggle as the small
/// "•••" button, so a click shows the history in place, without asking the
/// daemon or loading the document again. !important, because the mail's
/// own <style> comes later.
let viewerFoldCSS = """
    html:has(details.malachi-quoted:not([open])) .malachi-quoted-more { display: none !important; }
    details.malachi-quoted { display: block !important; margin: 10px 0 !important; padding: 0 !important; border: 0 !important; }
    details.malachi-quoted > summary { display: inline-block !important; list-style: none !important; margin: 0 !important; padding: 2px 9px 4px !important; border: 0 !important; border-radius: 6px !important; background: #e9e9ee !important; color: #5c5c66 !important; font: 700 12px/1 system-ui, sans-serif !important; letter-spacing: 1px !important; cursor: default !important; -webkit-user-select: none !important; user-select: none !important; }
    details.malachi-quoted > summary::-webkit-details-marker { display: none !important; }
    details.malachi-quoted > summary:hover { background: #dedee5 !important; }
    details.malachi-quoted[open] > summary { background: #d4d4dc !important; }
    details.malachi-quoted > summary:focus { outline: none !important; }
    details.malachi-quoted > summary:focus-visible { outline: 2px solid Highlight !important; outline-offset: 1px !important; }
    details.malachi-quoted > summary > a { color: inherit !important; text-decoration: none !important; cursor: default !important; outline: none !important; }
    details.malachi-quoted > summary > a:focus-visible { outline: 2px solid Highlight !important; outline-offset: 3px !important; }
    """

/// What a chat bubble's document takes of the text bubbles
/// (`viewerChatCSS`): their text and link colours in the dark appearance as
/// CSS values (`labelColor` and `linkColor`, resolved by the view), and
/// their body font size in points at 100 % text zoom (the view's page zoom
/// scales it with the setting, as `Typo.body(zoom:)` scales the text
/// bubbles').
public struct ViewerChatColours: Sendable, Equatable {
    public var text: String
    public var link: String
    public var fontSize: Double

    public init(text: String, link: String, fontSize: Double = 13) {
        self.text = text
        self.link = link
        self.fontSize = fontSize
    }
}

/// The font rule of a chat bubble's document: every element in the system
/// font at the text bubbles' size, whatever the message set; weights,
/// italics, underlines stay the message's.
func viewerChatFontCSS(size: Double) -> String {
    let px = size == size.rounded() ? String(Int(size)) : String(format: "%.1f", size)
    return "html, body, * { font-family: -apple-system, system-ui, sans-serif !important; font-size: \(px)px !important; line-height: 1.3 !important; }"
}

/// The background rule of a chat bubble's document: every background of
/// the content goes, so the bubble's own (the card colour, the user's
/// accent tint) shows through the transparent web view, whatever the
/// message painted.
public let viewerChatBackgroundCSS =
    "html, body, *, *::before, *::after { background-color: transparent !important; background-image: none !important; }"

/// The sizing rules of a chat bubble's document (`viewerChatCSS`).
public let viewerChatFitCSS = """
    details.malachi-quoted { display: none !important; }
    html, body { overflow: hidden !important; margin: 0 !important; }
    #malachi-column { display: flow-root !important; }
    #malachi-column > :first-child { margin-top: 0 !important; }
    #malachi-column > :last-child { margin-bottom: 0 !important; }
    """

/// The sheet of a chat bubble (macOS-first; `viewerDocument(body:compact:chat:)`):
/// the compact sheet with no column padding (the bubble's own padding is
/// around the web view, so the document lines up with a text bubble's
/// text), no backgrounds (`viewerChatBackgroundCSS`), and in the dark
/// appearance the text and links in the bubble's colours, since a mail's
/// dark text would sit on the dark bubble. In the light appearance the
/// message keeps its text colours.
///
/// Without padding, the column's first and last children's margins would
/// collapse through it, and the size script, which measures where the
/// column ends, would miss the last one: the document would be taller
/// than the view and scroll. The column is therefore a block formatting
/// context of its own (`flow-root`), its first and last children have no
/// outer margin (the bubble's padding is the gap), and the page never
/// scrolls (`viewerChatFitCSS`).
func viewerChatCSS(_ colours: ViewerChatColours) -> String {
    viewerCSS(columnPadding: "0")
        + viewerChatFitCSS + "\n"
        + viewerChatFontCSS(size: colours.fontSize) + "\n"
        + viewerChatBackgroundCSS + "\n"
        + "@media (prefers-color-scheme: dark) { * { color: \(colours.text) !important; } a, a * { color: \(colours.link) !important; } }\n"
}

/// The fold of a quoted history in a body (`viewerFoldCSS`) as the view
/// shows it: open or closed, and the toggle's tooltip and accessibility
/// label in either state (Show Quoted Text, Hide Quoted Text), which the
/// view's own script swaps when the user toggles it.
public struct ViewerFold: Sendable, Equatable {
    public var open: Bool
    public var show: String
    public var hide: String

    public init(open: Bool, show: String, hide: String) {
        self.open = open
        self.show = show
        self.hide = hide
    }

    /// The fold with the application's labels.
    public static func labelled(open: Bool) -> ViewerFold {
        ViewerFold(
            open: open, show: Conversation.quotedTextLabel(shown: false), hide: Conversation.quotedTextLabel(shown: true))
    }
}

/// The toggle of a folded quoted history exactly as the sanitiser writes
/// it (backend/internal/sanitize/fold.go). Only the sanitiser writes the
/// class, so only its toggle matches.
let viewerFoldToggle = "<details class=\"malachi-quoted\"><summary>\u{2022}\u{2022}\u{2022}</summary>"

/// `body` with its fold (if any) in the state and with the labels of
/// `fold`: the `open` attribute, and the summary's `title`, `aria-label`
/// and the two labels for the view's script (`data-malachi-show`,
/// `data-malachi-hide`; the sanitiser drops every `data-` attribute of the
/// mail, so these are the application's). Only the first toggle is the
/// sanitiser's fold; a body without one is returned as it is.
func viewerFolded(_ body: String, _ fold: ViewerFold) -> String {
    guard let r = body.range(of: viewerFoldToggle) else { return body }
    let label = fold.open ? fold.hide : fold.show
    let toggle = "<details class=\"malachi-quoted\"" + (fold.open ? " open=\"\"" : "") + "><summary title=\""
        + attributeEscaped(label) + "\" aria-label=\"" + attributeEscaped(label)
        + "\" data-malachi-show=\"" + attributeEscaped(fold.show) + "\" data-malachi-hide=\""
        + attributeEscaped(fold.hide) + "\">\u{2022}\u{2022}\u{2022}</summary>"
    return body.replacingCharacters(in: r, with: toggle)
}

/// `s` escaped for a double-quoted attribute value.
private func attributeEscaped(_ s: String) -> String {
    var out = ""
    for c in s {
        switch c {
        case "&": out += "&amp;"
        case "\"": out += "&quot;"
        case "<": out += "&lt;"
        case ">": out += "&gt;"
        default: out.append(c)
        }
    }
    return out
}

/// htmlview.Document: wraps a sanitised body fragment in the page the view
/// loads. The fragment is inserted verbatim: it is the sanitiser's output
/// and nothing else may ever be passed here. `compact` takes the sheet of
/// a conversation card (`viewerCompactCSS`); `chat` the sheet of a chat
/// bubble with its dark colours (`viewerChatCSS`, over `compact`); the
/// policy is the same. `fold` gives a folded quoted history its state and
/// labels (`viewerFolded`); nil leaves the body as it is.
public func viewerDocument(
    body: String, compact: Bool = false, chat: ViewerChatColours? = nil, fold: ViewerFold? = nil
) -> String {
    let css = chat.map(viewerChatCSS) ?? (compact ? viewerCompactCSS : viewerBaseCSS)
    let body = fold.map { viewerFolded(body, $0) } ?? body
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" content=\""
        + viewerCSP + "\"><style>" + css
        + "</style></head><body><div id=\"malachi-column\">" + body + "</div></body></html>"
}
