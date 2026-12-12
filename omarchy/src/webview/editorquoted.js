// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The user script of a read-only document of the editor's view: the quoted
// original of a reply or a forward, which is somebody else's mail and is
// shown, never edited. It is not the bridge (editorbridge.js) and holds
// none of it: no editing command, no paste, no drop, no rewrite, nothing
// that changes the document for the message. What showing needs, and no
// more:
//
// - "ready", once everything below is in place;
// - flush(): the content once, as the bridge's "changed" (the compose
//   session reads the plain text of the quote from it);
// - the height of the sized mode, measured as editorshim.js does;
// - setPalette(), trimQuote() (the line of the attribution, for the eye
//   only) and padBottom();
// - fire(): the host's timers, as in editorshim.js.
//
// Like the shim it runs once per document in the application's own script
// world, takes what it uses of the document from the prototypes, and
// speaks to the host in console lines that start with the document's
// token. core/editorbridge.h (quotedScript) puts the two @…@ marks in.
(() => {
  if (window !== window.top) return;
  const token = "@TOKEN@", sized = @SIZED@;
  const realDocument = document, realWindow = window;
  const D = Document.prototype, E = EventTarget.prototype, N = Node.prototype, El = Element.prototype;
  const getter = (p, n) => Object.getOwnPropertyDescriptor(p, n).get;
  const getBody = getter(D, 'body'), getRoot = getter(D, 'documentElement'), getHead = getter(D, 'head');
  const getNodeType = getter(N, 'nodeType'), appendChild = N.appendChild, createElement = D.createElement;
  const getInnerHTML = getter(El, 'innerHTML'), getInnerText = getter(HTMLElement.prototype, 'innerText');
  const addEventListener = E.addEventListener;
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
  const body = () => getBody.call(realDocument);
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
  // Nothing is dropped on mail.
  addEventListener.call(realDocument, 'dragover', e => { e.preventDefault(); if (e.dataTransfer) e.dataTransfer.dropEffect = 'none'; }, true);
  addEventListener.call(realDocument, 'drop', e => { e.preventDefault(); e.stopPropagation(); }, true);
  let seq = 0;
  const api = {
    flush() {
      const b = body();
      send(stringify({type: 'changed', seq: ++seq, html: getInnerHTML.call(b), text: getInnerText.call(b)}));
      return seq;
    },
    fire(id) {
      const f = timers.get(id);
      if (f) { timers.delete(id); f(); }
    },
    padBottom(px) { body().style.paddingBottom = (px > 0 ? px : 0) + 'px'; scheduleHeight(); },
    trimQuote(a) {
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
    },
    setPalette(dark, text, background, link, quoteLine, quoteText) {
      const root = getRoot.call(realDocument), style = root.style;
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
    }
  };
  realWindow.malachi = api;
  send('{"type":"ready"}');
})();
