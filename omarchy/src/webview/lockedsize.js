// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The size script of the locked view (README.md, "The sized view"): one
// user script per document, run in an isolated world of the application's
// own (LockedWeb::SizeWorld), never in the document's, where no script runs
// at all. It only reads the layout and reports one thing: the document's
// height in CSS pixels, a whole number, whenever it changes. The transport
// is the editor's: one console line, the document's token and the number.
// The token is 128 random bits the host made for this document; it exists
// in this world only. lockedweb.cpp (sizeScript) puts it in.
//
// The height is where the column the application puts a message in ends
// (#malachi-column), its overflow included, so it does not depend on the
// view's own height unless the message's CSS makes it; without the column,
// the height of the root element's content. The functions and getters are
// taken from the prototypes before anything of the document is looked at
// and called on the real objects: an element of the message named
// "getElementById", "body" or "documentElement" replaces that property of
// the document object (in this engine only in the document's world, which
// the canary records; the script does not rely on it).
//
// It measures when it starts, at every load of the document and of any of
// its pictures, when a <details> opens or closes (the "•••" of the quoted
// history) and whenever a ResizeObserver sees the root or the column
// change. Timers run in no world of a document whose script is off; none is
// used. Nothing is written into the document.
(() => {
  if (window !== window.top) return;
  const token = "@TOKEN@";
  try {
    const realDocument = document, realWindow = window, realConsole = console;
    const log = realConsole.log;
    const getter = (p, n) => Object.getOwnPropertyDescriptor(p, n).get;
    const scrollHeight = getter(Element.prototype, 'scrollHeight');
    const clientWidth = getter(Element.prototype, 'clientWidth');
    const getRoot = getter(Document.prototype, 'documentElement');
    const byId = Document.prototype.getElementById;
    const rect = Element.prototype.getBoundingClientRect;
    const rectTop = getter(DOMRectReadOnly.prototype, 'top'), rectHeight = getter(DOMRectReadOnly.prototype, 'height');
    const listen = EventTarget.prototype.addEventListener;
    const max = Math.max, ceil = Math.ceil, finite = Number.isFinite, toText = String;
    const Observer = ResizeObserver, observe = ResizeObserver.prototype.observe;
    let last = -1;
    const measure = () => {
      try {
        // A document laid out before the view gave it its width is as
        // tall as a column of single words: no height until it has one.
        const top = getRoot.call(realDocument);
        if (!top || clientWidth.call(top) < 1) return;
        const col = byId.call(realDocument, 'malachi-column');
        let h = null;
        if (col) {
          const r = rect.call(col);
          h = rectTop.call(r) + realWindow.scrollY + max(rectHeight.call(r), scrollHeight.call(col));
        } else {
          const root = getRoot.call(realDocument);
          if (root) h = scrollHeight.call(root);
        }
        if (typeof h !== 'number' || !finite(h) || h < 0) return;
        h = ceil(h);
        if (h === last) return;
        last = h;
        log.call(realConsole, token + toText(h));
      } catch (e) {}
    };
    try {
      const watcher = new Observer(() => measure());
      const root = getRoot.call(realDocument);
      if (root) observe.call(watcher, root);
      const col = byId.call(realDocument, 'malachi-column');
      if (col) observe.call(watcher, col);
    } catch (e) {}
    listen.call(realDocument, 'load', () => measure(), true);
    listen.call(realDocument, 'toggle', () => measure(), true);
    listen.call(realWindow, 'load', () => measure());
    measure();
  } catch (e) {}
})();
