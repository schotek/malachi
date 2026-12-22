// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What stands around the bridge script (editorbridge.js, the GTK client's)
// in this client's browser engine. The whole is one user script of the
// editor's view, run once per document in the application's own script
// world (README.md, "The editor"); the document's world runs no script at
// all. core/editorbridge.h (bridgeScript) puts the three @…@ marks in.
//
// The bridge is run unchanged, as a function whose `document`, `window`,
// `setTimeout` and `clearTimeout` are the objects below:
//
// - `document` and `window` hold what the bridge uses of the real ones,
//   each taken from the prototypes before anything of the document is
//   looked at and called on the real object. An element of the message
//   named "body" or "execCommand" replaces that property of the document
//   object, and one with the id "addEventListener" that of the window; the
//   bridge would post an image's empty innerHTML as the draft.
// - `window.webkit.messageHandlers.malachi.postMessage` is the transport:
//   one console line, the document's token and the message's JSON. The
//   token is 128 random bits the host made for this document and that
//   exist in this world only.
// - Timers: the engine runs none for a document whose script is off, in
//   any world. `setTimeout` asks the host ("timer": id, ms), which calls
//   fire(id) when the time has passed.
// - The bridge's "height" is dropped: it is the root's scrollHeight, which
//   in this engine is never less than the view. The sized mode's height is
//   measured below: where the body ends, with its margin.
// - Its "ready" is held back until everything below it is in place.
//
// - Rich text pasted from another application is not left to the engine's
//   own paste (a fragment with a stylesheet link and an importing <style>
//   ends the renderer of Qt WebEngine 6.12.1). The clipboard's HTML is
//   parsed into a document of its own, which loads and runs nothing, what
//   loads or carries a sheet is taken out (the engine's paste drops most
//   of it too) and the rest goes in as one editing command, like the
//   bridge's own paste of Markdown: one step of undo, and "changed".
//
// - Rich text dropped from another application goes the same way, at the
//   place of the drop.
// - The caret is put at the start of an editable document before "ready"
//   is sent, and the host's focusStart leaves the caret alone once the
//   user has typed or clicked.
//
// A read-only document (the quoted original) does not get this script at
// all, but editorquoted.js, which has no editing in it.
//
// Beside the bridge's own functions window.malachi (of this world; the
// document's has none) gets fire, exec, padBottom, trimQuote, setPalette
// setTextSize and setFontFamily;
// the Windows client's bridge has exec, padBottom and trimQuote for the same
// reason: the engine has no editing-command API for the host.
(() => {
  if (window !== window.top) return;
  const token = "@TOKEN@", sized = @SIZED@;
  const realDocument = document, realWindow = window;
  const D = Document.prototype, E = EventTarget.prototype, N = Node.prototype;
  const getter = (p, n) => Object.getOwnPropertyDescriptor(p, n).get;
  const getBody = getter(D, 'body'), getRoot = getter(D, 'documentElement'), getNodeType = getter(N, 'nodeType');
  const getSelection = D.getSelection, queryCommandState = D.queryCommandState, queryCommandValue = D.queryCommandValue;
  const execCommand = D.execCommand, createRange = D.createRange, createElement = D.createElement;
  const getHead = getter(D, 'head'), appendChild = N.appendChild;
  const El = Element.prototype;
  const querySelectorAll = D.querySelectorAll, removeElement = El.remove, getAttributeNames = El.getAttributeNames;
  const removeAttribute = El.removeAttribute, getInnerHTML = getter(El, 'innerHTML');
  const Parser = DOMParser, parseFromString = DOMParser.prototype.parseFromString;
  const getClipboard = getter(ClipboardEvent.prototype, 'clipboardData'), getData = DataTransfer.prototype.getData;
  const getTypes = getter(DataTransfer.prototype, 'types'), getDefaultPrevented = getter(Event.prototype, 'defaultPrevented');
  const getDragTransfer = getter(DragEvent.prototype, 'dataTransfer'), getInputTransfer = getter(InputEvent.prototype, 'dataTransfer');
  const getInputType = getter(InputEvent.prototype, 'inputType'), caretRangeFromPoint = D.caretRangeFromPoint;
  const getClientX = getter(MouseEvent.prototype, 'clientX'), getClientY = getter(MouseEvent.prototype, 'clientY');
  const preventDefault = Event.prototype.preventDefault, includes = Array.prototype.includes, forEach = Array.prototype.forEach;
  const addEventListener = E.addEventListener, dispatchEvent = E.dispatchEvent;
  const log = console.log, stringify = JSON.stringify;
  const send = s => log.call(console, token + s);
  const timers = new Map();
  let timerSeq = 0;
  const setTimeout = (f, ms) => {
    const id = ++timerSeq;
    timers.set(id, f);
    send(stringify({type: 'timer', id: id, ms: +ms || 0}));
    return id;
  };
  const clearTimeout = id => { timers.delete(id); };
  let readyHeld = false, sizeRule = false, fontSheet = null;
  const doc = {
    get body() { return getBody.call(realDocument); },
    get documentElement() { return getRoot.call(realDocument); },
    getSelection: () => getSelection.call(realDocument),
    queryCommandState: c => queryCommandState.call(realDocument, c),
    queryCommandValue: c => queryCommandValue.call(realDocument, c),
    execCommand: (c, ui, a) => execCommand.call(realDocument, c, ui, a),
    createRange: () => createRange.call(realDocument),
    addEventListener: (type, f, options) => addEventListener.call(realDocument, type, f, options)
  };
  const win = {
    webkit: {messageHandlers: {malachi: {postMessage: s => {
      if (s === '{"type":"ready"}') { readyHeld = true; return; }
      if (String(s).startsWith('{"type":"height"')) return;
      send(s);
    }}}},
    addEventListener: (type, f, options) => addEventListener.call(realWindow, type, f, options),
    malachi: null
  };
  (function (document, window, setTimeout, clearTimeout) {
@BRIDGE@
  })(doc, win, setTimeout, clearTimeout);
  const api = win.malachi;
  if (!api) return;
  const body = () => getBody.call(realDocument);
  const changed = () => dispatchEvent.call(realDocument, new Event('selectionchange'));
  let lastHeight = -1, heightTimer = null;
  const postHeight = () => {
    heightTimer = null;
    let h;
    try {
      const b = body(), r = b.getBoundingClientRect();
      h = Math.ceil(r.bottom + realWindow.scrollY + (parseFloat(getComputedStyle(b).marginBottom) || 0));
    } catch (e) { return; }
    if (h !== lastHeight) { lastHeight = h; send(stringify({type: 'height', h: h})); }
  };
  const scheduleHeight = () => { if (sized && heightTimer === null) heightTimer = setTimeout(postHeight, 100); };
  if (sized) {
    try { new ResizeObserver(scheduleHeight).observe(body()); } catch (e) {}
    addEventListener.call(realWindow, 'load', scheduleHeight);
    addEventListener.call(realWindow, 'resize', scheduleHeight);
    scheduleHeight();
  }
  // Pasted rich text. After the bridge's own listener: Markdown it took
  // and a picture (pasteImage) it took (defaultPrevented) are its. Plain
  // text and other files stay the engine's.
  const dropped = 'script,style,link,meta,base,title,iframe,frame,frameset,object,embed,applet,portal,fencedframe,template,noscript';
  const maxPaste = 8 * 1024 * 1024;
  const cleaned = html => {
    const parsed = parseFromString.call(new Parser(), html, 'text/html');
    forEach.call(querySelectorAll.call(parsed, dropped), n => removeElement.call(n));
    forEach.call(querySelectorAll.call(parsed, '*'), n => {
      forEach.call(getAttributeNames.call(n), a => { if (/^on/i.test(a)) removeAttribute.call(n, a); });
    });
    const b = getBody.call(parsed);
    return b ? getInnerHTML.call(b) : '';
  };
  // What is left of html goes in as one editing command, or the plain
  // text when nothing is left.
  const insertRich = (html, plain) => {
    let h = '';
    try { if (html.length <= maxPaste) h = cleaned(html); } catch (x) { h = ''; }
    if (h) execCommand.call(realDocument, 'insertHTML', false, h);
    else if (plain) execCommand.call(realDocument, 'insertText', false, plain);
    changed();
  };
  // The rich text a clipboard or a drag carries; null for files, for
  // plain text and for none.
  const richOf = d => {
    if (!d) return null;
    const types = getTypes.call(d) || [];
    if (includes.call(types, 'Files') || !includes.call(types, 'text/html')) return null;
    return getData.call(d, 'text/html') || null;
  };
  addEventListener.call(realDocument, 'paste', e => {
    if (getDefaultPrevented.call(e)) return;
    const d = getClipboard.call(e);
    const html = richOf(d);
    if (!html) return;
    // Whatever happens below, the engine does not paste this itself.
    preventDefault.call(e);
    insertRich(html, getData.call(d, 'text/plain'));
  });
  // Rich text dropped from another application is pasted rich text that
  // came another way: the same cleaning, at the place of the drop, and
  // never the engine's own insertion. A drag that started in this document
  // moves the document's own content and stays the engine's.
  let ownDrag = false;
  addEventListener.call(realDocument, 'dragstart', () => { ownDrag = true; }, true);
  addEventListener.call(realDocument, 'dragend', () => { ownDrag = false; }, true);
  addEventListener.call(realDocument, 'drop', e => {
    if (ownDrag) return;
    const d = getDragTransfer.call(e);
    const html = richOf(d);
    if (!html) return;
    preventDefault.call(e);
    try {
      const r = caretRangeFromPoint.call(realDocument, getClientX.call(e), getClientY.call(e));
      if (r && body().contains(r.startContainer)) {
        body().focus();
        const sel = getSelection.call(realDocument);
        sel.removeAllRanges();
        sel.addRange(r);
      }
    } catch (x) {}
    insertRich(html, getData.call(d, 'text/plain'));
  }, true);
  addEventListener.call(realDocument, 'beforeinput', e => {
    if (ownDrag || getInputType.call(e) !== 'insertFromDrop') return;
    if (richOf(getInputTransfer.call(e))) preventDefault.call(e);
  }, true);
  // Files are the window's (attachments), never the page's: a dropped file
  // would put its local address into the message.
  const hasFiles = e => !!e.dataTransfer && Array.prototype.includes.call(e.dataTransfer.types || [], 'Files');
  addEventListener.call(realDocument, 'dragover', e => { if (hasFiles(e)) { e.preventDefault(); e.dataTransfer.dropEffect = 'none'; } }, true);
  addEventListener.call(realDocument, 'drop', e => { if (hasFiles(e)) { e.preventDefault(); e.stopPropagation(); } }, true);
  api.fire = id => {
    const f = timers.get(id);
    if (f) { timers.delete(id); f(); }
  };
  api.exec = (c, a) => {
    execCommand.call(realDocument, c, false, a == null ? null : a);
    changed();
  };
  api.padBottom = px => { body().style.paddingBottom = (px > 0 ? px : 0) + 'px'; scheduleHeight(); };
  api.trimQuote = a => {
    try {
      const b = body();
      const collapsed = s => String(s || '').replace(/\s+/g, ' ').trim();
      const blank = n => {
        const t = getNodeType.call(n);
        if (t === 3) return !String(n.textContent).trim();
        if (t !== 1) return true;
        return n.tagName === 'BR' || (!String(n.textContent).trim() && !n.querySelector('img,hr,table'));
      };
      const trim = () => { while (b.firstChild && blank(b.firstChild)) b.removeChild(b.firstChild); };
      trim();
      const want = collapsed(a), first = b.firstElementChild;
      if (want && first && collapsed(first.textContent) === want) b.removeChild(first);
      trim();
      b.style.marginTop = '4px';
      scheduleHeight();
    } catch (e) {}
  };
  api.setPalette = (dark, text, background, link, quoteLine, quoteText) => {
    const root = getRoot.call(realDocument), style = root.style;
    // A document made before the theme's colours were known has no rule
    // that uses them (core/editordocument.cpp paletteCSS has the same).
    if (!getComputedStyle(root).getPropertyValue('--malachi-text')) {
      try {
        const sheet = createElement.call(realDocument, 'style');
        sheet.textContent = ' body { color: var(--malachi-text); background: var(--malachi-background); caret-color: var(--malachi-text); }'
          + ' a { color: var(--malachi-link); }'
          + ' blockquote[type=cite] { border-left-color: var(--malachi-quote-line); color: var(--malachi-quote-text); }';
        appendChild.call(getHead.call(realDocument), sheet);
      } catch (e) {}
    }
    style.setProperty('color-scheme', dark ? 'dark' : 'light');
    style.setProperty('--malachi-text', text);
    style.setProperty('--malachi-background', background);
    style.setProperty('--malachi-link', link);
    style.setProperty('--malachi-quote-line', quoteLine);
    style.setProperty('--malachi-quote-text', quoteText);
  };
  api.setTextSize = px => {
    const root = getRoot.call(realDocument);
    // A document made without a text size has no rule that uses one
    // (core/editordocument.cpp textSizeCSS has the same).
    if (!sizeRule && !getComputedStyle(root).getPropertyValue('--malachi-text-size')) {
      try {
        const sheet = createElement.call(realDocument, 'style');
        sheet.textContent = ' body { font-size: var(--malachi-text-size, 15px); }';
        appendChild.call(getHead.call(realDocument), sheet);
      } catch (e) {}
    }
    sizeRule = true;
    // None is the template's own size (the document's sheet may name
    // another).
    root.style.setProperty('--malachi-text-size', (px > 0 ? px : 15) + 'px');
  };
  // The face the user writes in: a sheet of this script's own after the
  // document's, so it wins over core/editordocument.cpp fontFamilyCSS and
  // "" gives the document's face back. The host checked the name
  // (isFontFamily).
  api.setFontFamily = family => {
    try {
      if (!fontSheet) {
        fontSheet = createElement.call(realDocument, 'style');
        appendChild.call(getHead.call(realDocument), fontSheet);
      }
      fontSheet.textContent = family ? ' body { font-family: "' + family + '", monospace; }' : '';
    } catch (e) {}
  };
  // The host's focusStart ("start writing at the top") comes as a script,
  // and keys can overtake a script: it must not take the caret back to the
  // top from under somebody who is already typing. Once the user has
  // typed, clicked, pasted or dropped, it gives the document the keyboard
  // and leaves the caret alone.
  let touched = false;
  forEach.call(['keydown', 'mousedown', 'input', 'paste', 'drop'], t => {
    addEventListener.call(realDocument, t, e => { if (e.isTrusted) touched = true; }, true);
  });
  const focusStart = api.focusStart;
  api.focusStart = () => {
    if (!touched) { focusStart(); return; }
    try { body().focus(); } catch (e) {}
  };
  realWindow.malachi = api;
  // The caret is in the document before the host hears "ready": a key
  // typed the moment the editor is ready is text. (The host's own
  // focusStart comes as a script, and a key can overtake a script.)
  try {
    if (body().isContentEditable && !getSelection.call(realDocument).rangeCount) focusStart();
  } catch (e) {}
  if (readyHeld) send('{"type":"ready"}');
})();
