// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The bridge script of the compose editor: a copy of bridgeJS of
// ui/internal/editor/bridge.go, character for character (the GTK client
// embeds it in Go source, so it cannot be read from there at build time).
// tests/core/tst_editorbridge.cpp fails when the two differ: change it
// there first, then copy it here. What this client's browser engine needs
// around it is in editorshim.js, never here. Everything from the first line
// that is not a comment is the script.
(() => {
  const post = m => window.webkit.messageHandlers.malachi.postMessage(JSON.stringify(m));
  let seq = 0, timer = null;
  let lastHeight = -1, heightTimer = null;
  const postHeight = () => {
    const h = document.documentElement.scrollHeight;
    if (h !== lastHeight) { lastHeight = h; post({type: 'height', h: h}); }
  };
  const scheduleHeight = () => { if (heightTimer) clearTimeout(heightTimer); heightTimer = setTimeout(postHeight, 100); };
  try {
    new ResizeObserver(scheduleHeight).observe(document.documentElement);
  } catch (e) {}
  window.addEventListener('load', scheduleHeight);
  const flush = () => {
    if (timer) { clearTimeout(timer); timer = null; }
    post({type: 'changed', seq: ++seq, html: document.body.innerHTML, text: document.body.innerText});
    return seq;
  };
  const schedule = () => { if (timer) clearTimeout(timer); timer = setTimeout(flush, 250); scheduleHeight(); };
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
    if (!e.ctrlKey || e.altKey || e.metaKey) return;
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
  let passage = null;
  const collapsed = s => String(s || '').replace(/\s+/g, ' ').trim();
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
    },
    rewriteTarget(attribution) {
      const sel = document.getSelection();
      passage = null;
      if (sel.rangeCount && !sel.isCollapsed && document.body.contains(sel.getRangeAt(0).commonAncestorContainer) &&
          sel.toString().trim()) {
        passage = sel.getRangeAt(0).cloneRange();
        post({type: 'rewrite', selected: true, text: sel.toString()});
        return;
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
      post({type: 'rewrite', selected: false, text});
    },
    rewriteApply(below, c, a) {
      if (!passage) return;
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
    },
    pasted(id, h) {
      if (!pending || pending.id !== id) return;
      const p = pending;
      pending = null;
      document.body.focus();
      const sel = document.getSelection();
      if (p.range) { sel.removeAllRanges(); sel.addRange(p.range); }
      document.execCommand(h ? 'insertHTML' : 'insertText', false, h || p.text);
      schedule();
      state();
    }
  };
  post({type: 'ready'});
})();
