// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// ui/internal/editor/bridge.go: the script that runs in the compose
// editor's page and the messages it posts.

import Foundation

/// editor.bridgeJS, byte for byte, with three additions for WKWebView: the
/// keydown shortcut test accepts the Command key as well as Control;
/// `window.malachi.exec(cmd, arg)` runs an editing command from Swift
/// (WKWebView has no native editing-command API; GTK calls WebKit's); and
/// the assistant's rewrite (ui/internal/assistant, the In App target; GTK's
/// bridge has the same two, posting the passage as a "rewrite" message
/// instead of returning it): `window.malachi.rewriteTarget(attribution)`
/// notes the passage to rewrite and returns it as JSON (`RewriteTarget`), the selection when
/// it holds more than white space, otherwise the user's own text, which is
/// everything before the first `div` whose text is the attribution line
/// the compose window put above the quoted original (white space compared
/// collapsed), or the whole body when there is none;
/// `window.malachi.rewriteApply(below, cmd, arg)` selects that passage
/// again (its end when `below`) and runs one editing command there
/// (`rewriteInsertion`), which the page's undo takes back as one step, and
/// reports the change as typing does. It runs in a content world of its
/// own (`WKContentWorld.defaultClient`, sharing the DOM) after the
/// document is parsed, only observes (content changes, selection
/// formatting) and handles the Ctrl/Cmd+B/I/U keys; every other formatting
/// command comes from Swift. Messages to Swift are JSON strings posted to
/// the "malachi" script message handler.
///
/// A paste of plain text that looks like Markdown, with no rich HTML
/// flavour on the clipboard, goes to the app as "paste" {id, text} (as in
/// GTK's bridge); the app asks the daemon (draft.markdown) and answers with
/// `window.malachi.pasted(id, html)`, or `pasted(id, null)` for the plain
/// text (`pastedScript`). A picture on the clipboard (a screenshot; a file
/// item of an image type) is held back and posted as "pasteImage": WebKit
/// would put it in under an address the daemon takes out of the draft
/// (data:, blob:, webkit-fake-url:), so the message would go without it;
/// the window reads the pasteboard itself and inserts the picture as its
/// Insert Image does (an inline cid: part). Everything else is WebKit's
/// own paste.
public let bridgeJS = #"""
(() => {
  const post = m => window.webkit.messageHandlers.malachi.postMessage(JSON.stringify(m));
  let seq = 0, timer = null;
  const flush = () => {
    if (timer) { clearTimeout(timer); timer = null; }
    post({type: 'changed', seq: ++seq, html: document.body.innerHTML, text: document.body.innerText});
    return seq;
  };
  const schedule = () => { if (timer) clearTimeout(timer); timer = setTimeout(flush, 250); };
  const q = c => { try { return document.queryCommandState(c); } catch (e) { return false; } };
  const state = () => post({
    type: 'state',
    bold: q('bold'), italic: q('italic'), underline: q('underline'), strike: q('strikethrough'),
    ul: q('insertUnorderedList'), ol: q('insertOrderedList'),
    block: String(document.queryCommandValue('formatBlock') || '').toLowerCase(),
    align: q('justifyCenter') ? 'center' : q('justifyRight') ? 'right' : 'left',
    link: !!(document.getSelection().anchorNode && document.getSelection().anchorNode.parentElement &&
             document.getSelection().anchorNode.parentElement.closest('a'))
  });
  document.execCommand('styleWithCSS', false, false);
  document.addEventListener('input', () => { schedule(); state(); });
  document.addEventListener('selectionchange', state);
  document.addEventListener('keydown', e => {
    if (!(e.ctrlKey || e.metaKey) || e.altKey) return;
    const cmd = {b: 'bold', i: 'italic', u: 'underline'}[e.key.toLowerCase()];
    if (cmd) { e.preventDefault(); document.execCommand(cmd); state(); }
  });
  let pending = null, pasteSeq = 0;
  const markdownHint = /^ {0,3}(#{1,6} |[-*+] |\d{1,9}[.)] |>|\x60{3}|~~~|\|)|\*\*|__|~~|\x60[^\x60\n]+\x60|\]\(|^ {0,3}(-{3,}|\*{3,}|_{3,}) *$/m;
  const richHTML = /<(h[1-6]|ul|ol|li|b|strong|i|em|a|table|blockquote)[\s>]/i;
  document.addEventListener('paste', e => {
    const d = e.clipboardData;
    if (d && Array.from(d.types || []).includes('Files')) {
      if (Array.from(d.items || []).some(i => i.kind === 'file' && /^image\//i.test(i.type))) {
        e.preventDefault();
        post({type: 'pasteImage'});
      }
      return;
    }
    if (!d) return;
    const text = d.getData('text/plain');
    if (!text || !markdownHint.test(text) || richHTML.test(d.getData('text/html') || '')) return;
    e.preventDefault();
    const sel = document.getSelection();
    pending = {id: ++pasteSeq, text, range: sel.rangeCount ? sel.getRangeAt(0).cloneRange() : null};
    post({type: 'paste', id: pending.id, text});
  });
  window.malachi = {
    flush,
    focusStart() {
      document.body.focus();
      const sel = document.getSelection();
      sel.removeAllRanges();
      const r = document.createRange();
      r.setStart(document.body, 0);
      r.collapse(true);
      sel.addRange(r);
    }
  };
  window.malachi.exec = (c, a) => { document.execCommand(c, false, a == null ? null : a); state(); };
  let passage = null;
  const collapsed = s => String(s || '').replace(/\s+/g, ' ').trim();
  window.malachi.rewriteTarget = attribution => {
    const sel = document.getSelection();
    passage = null;
    if (sel.rangeCount && !sel.isCollapsed && document.body.contains(sel.getRangeAt(0).commonAncestorContainer) &&
        sel.toString().trim()) {
      passage = sel.getRangeAt(0).cloneRange();
      return JSON.stringify({selected: true, text: sel.toString()});
    }
    const r = document.createRange();
    r.selectNodeContents(document.body);
    const want = collapsed(attribution);
    const mark = want && Array.from(document.body.querySelectorAll('div')).find(d => collapsed(d.innerText) === want);
    if (mark) {
      let prev = mark;
      while (prev !== document.body && !prev.previousSibling) prev = prev.parentNode;
      prev = prev === document.body ? null : prev.previousSibling;
      if (prev) r.setEnd(prev, prev.nodeType === Node.TEXT_NODE ? prev.length : prev.childNodes.length);
      else r.collapse(true);
    }
    const saved = sel.rangeCount ? sel.getRangeAt(0).cloneRange() : null;
    sel.removeAllRanges();
    sel.addRange(r);
    const text = sel.toString();
    sel.removeAllRanges();
    if (saved) sel.addRange(saved);
    passage = r;
    return JSON.stringify({selected: false, text});
  };
  window.malachi.rewriteApply = (below, c, a) => {
    if (!passage) return false;
    const r = passage.cloneRange();
    passage = null;
    if (below) r.collapse(false);
    document.body.focus();
    const sel = document.getSelection();
    sel.removeAllRanges();
    sel.addRange(r);
    document.execCommand(c, false, a);
    schedule();
    state();
    return true;
  };
  window.malachi.pasted = (id, h) => {
    if (!pending || pending.id !== id) return;
    const p = pending;
    pending = null;
    document.body.focus();
    const sel = document.getSelection();
    if (p.range) { sel.removeAllRanges(); sel.addRange(p.range); }
    document.execCommand(h ? 'insertHTML' : 'insertText', false, h || p.text);
    schedule();
    state();
  };
  post({type: 'ready'});
})();
"""#

/// editor.State: the formatting at the caret, for toolbar toggles.
public struct EditorState: Sendable, Equatable, Codable {
    public var bold: Bool
    public var italic: Bool
    public var underline: Bool
    public var strike: Bool
    public var ul: Bool
    public var ol: Bool
    public var link: Bool
    /// "p", "h1", "blockquote", …
    public var block: String
    /// left | center | right
    public var align: String

    public init(
        bold: Bool = false, italic: Bool = false, underline: Bool = false, strike: Bool = false,
        ul: Bool = false, ol: Bool = false, link: Bool = false, block: String = "", align: String = ""
    ) {
        self.bold = bold
        self.italic = italic
        self.underline = underline
        self.strike = strike
        self.ul = ul
        self.ol = ol
        self.link = link
        self.block = block
        self.align = align
    }

    private enum CodingKeys: String, CodingKey {
        case bold, italic, underline, strike, ul, ol, link, block, align
    }

    /// A missing field is its zero value, as encoding/json leaves it.
    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        bold = try c.decodeIfPresent(Bool.self, forKey: .bold) ?? false
        italic = try c.decodeIfPresent(Bool.self, forKey: .italic) ?? false
        underline = try c.decodeIfPresent(Bool.self, forKey: .underline) ?? false
        strike = try c.decodeIfPresent(Bool.self, forKey: .strike) ?? false
        ul = try c.decodeIfPresent(Bool.self, forKey: .ul) ?? false
        ol = try c.decodeIfPresent(Bool.self, forKey: .ol) ?? false
        link = try c.decodeIfPresent(Bool.self, forKey: .link) ?? false
        block = try c.decodeIfPresent(String.self, forKey: .block) ?? ""
        align = try c.decodeIfPresent(String.self, forKey: .align) ?? ""
    }
}

/// What the compose window's rewrite works on, as the bridge's
/// `rewriteTarget` reports it (GTK editor.RewriteTarget): the selection
/// (`selected`), or the user's own text above the quoted original, and its
/// text as the page renders it (paragraphs and line breaks as newlines).
/// Mail text: shown and sent only as plain text.
public struct RewriteTarget: Sendable, Equatable, Codable {
    public var selected: Bool
    public var text: String

    public init(selected: Bool, text: String) {
        self.selected = selected
        self.text = text
    }

    private enum CodingKeys: String, CodingKey {
        case selected, text
    }

    /// A missing field is its zero value.
    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        selected = try c.decodeIfPresent(Bool.self, forKey: .selected) ?? false
        text = try c.decodeIfPresent(String.self, forKey: .text) ?? ""
    }

    /// What `rewriteTarget` returned (a JSON string); nil for anything
    /// else.
    public static func decode(_ result: Any?) -> RewriteTarget? {
        guard let raw = result as? String else { return nil }
        return try? JSONDecoder().decode(RewriteTarget.self, from: Data(raw.utf8))
    }

    /// The script that notes the passage and returns it: the selection, or
    /// the text before the div of `attribution` (the whole body when "").
    public static func script(attribution: String) -> String {
        "window.malachi.rewriteTarget(" + jsString(attribution) + ")"
    }
}

/// The editing command that puts the rewrite's answer into the message as
/// plain text: in place of the passage one line with `insertText`, several
/// lines as `escapeText` HTML (each line break a `<br>`) with
/// `insertHTML`; below the passage (`below`) always the latter, on a line
/// of its own (a `<br>` before it, and one after it that the page shows
/// only when the passage's line goes on). Nothing of `text` is ever markup.
public func rewriteInsertion(_ text: String, below: Bool) -> (command: String, argument: String) {
    let text = text.replacingOccurrences(of: "\r\n", with: "\n")
    if below {
        return ("insertHTML", "<br>" + escapeText(text) + "<br>")
    }
    if !text.unicodeScalars.contains("\n") {
        return ("insertText", text)
    }
    return ("insertHTML", escapeText(text))
}

/// The script that puts the rewrite's answer in place of the passage
/// `rewriteTarget` noted, or below it (`rewriteInsertion`).
public func rewriteApplyScript(_ text: String, below: Bool) -> String {
    let (command, argument) = rewriteInsertion(text, below: below)
    return "window.malachi.rewriteApply(" + (below ? "true" : "false") + ", " + jsString(command) + ", "
        + jsString(argument) + ")"
}

/// The script that answers the bridge's "paste" `id`: `html` (the
/// daemon's draft.markdown rendering, sanitised in compose mode) goes in
/// with `insertHTML`; nil or "" pastes the text the bridge kept as plain
/// text. A paste the page no longer waits for is ignored there.
public func pastedScript(id: Int, html: String?) -> String {
    let arg: String
    if let html, !html.isEmpty {
        arg = jsString(html)
    } else {
        arg = "null"
    }
    return "window.malachi.pasted(" + String(id) + ", " + arg + ")"
}

/// editor.bridgeMessage: what the page posts: `ready`, `changed` (with
/// `seq`, `html`, `text`), `state` (with the formatting, flattened into
/// the same object as Go embeds it), `paste` (with `id` and the pasted
/// `text`) or `pasteImage` (no fields: the window reads the pasteboard).
public struct BridgeMessage: Sendable, Equatable, Codable {
    public var type: String
    public var seq: Int
    public var html: String
    public var text: String
    /// A `paste`'s id, for `pastedScript`.
    public var id: Int
    public var state: EditorState

    public init(
        type: String, seq: Int = 0, html: String = "", text: String = "", id: Int = 0, state: EditorState = EditorState()
    ) {
        self.type = type
        self.seq = seq
        self.html = html
        self.text = text
        self.id = id
        self.state = state
    }

    private enum CodingKeys: String, CodingKey {
        case type, seq, html, text, id
    }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        type = try c.decodeIfPresent(String.self, forKey: .type) ?? ""
        seq = try c.decodeIfPresent(Int.self, forKey: .seq) ?? 0
        html = try c.decodeIfPresent(String.self, forKey: .html) ?? ""
        text = try c.decodeIfPresent(String.self, forKey: .text) ?? ""
        id = try c.decodeIfPresent(Int.self, forKey: .id) ?? 0
        state = try EditorState(from: decoder)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(type, forKey: .type)
        try c.encode(seq, forKey: .seq)
        try c.encode(html, forKey: .html)
        try c.encode(text, forKey: .text)
        try c.encode(id, forKey: .id)
        try state.encode(to: encoder)
    }

    /// editor.decodeMessage: one posted JSON string.
    public static func decode(_ raw: String) throws -> BridgeMessage {
        try JSONDecoder().decode(BridgeMessage.self, from: Data(raw.utf8))
    }
}

/// editor.jsString: `s` as a JavaScript string literal, escaped the way
/// encoding/json does it: quotes, backslashes, control characters, `<>&`
/// and U+2028/2029 as escapes, so the result is safe to splice into a
/// script.
public func jsString(_ s: String) -> String {
    var out = "\""
    for u in s.unicodeScalars {
        switch u {
        case "\"": out += "\\\""
        case "\\": out += "\\\\"
        case "\u{08}": out += "\\b"
        case "\u{0C}": out += "\\f"
        case "\n": out += "\\n"
        case "\r": out += "\\r"
        case "\t": out += "\\t"
        case "<": out += "\\u003c"
        case ">": out += "\\u003e"
        case "&": out += "\\u0026"
        case "\u{2028}": out += "\\u2028"
        case "\u{2029}": out += "\\u2029"
        default:
            if u.value < 0x20 {
                out += "\\u00" + String(u.value, radix: 16).leftPadded(to: 2)
            } else {
                out.unicodeScalars.append(u)
            }
        }
    }
    return out + "\""
}

private extension String {
    func leftPadded(to width: Int) -> String {
        count >= width ? self : String(repeating: "0", count: width - count) + self
    }
}
