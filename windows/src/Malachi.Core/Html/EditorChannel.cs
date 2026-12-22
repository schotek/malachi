// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the bridge half of macos/Sources/MalachiMail/Compose/
// ComposeEditorView.swift (load, flush, receive, flushed, resolveWaiters,
// drainWaiters, crashed, exec, focusStart, rewriteTarget, applyRewrite);
// GTK: ui/internal/editor/editor.go (Load, Flush, onMessage, Exec,
// FocusStart, RewriteTarget, ApplyRewrite, answerRewrites).
//
// What the compose editor view does with the bridge, without the WebView2:
// the last content the page reported, the ready state, and the flush
// protocol. A flush evaluates window.malachi.flush(), which posts a changed
// and returns its seq; a waiter is resolved once the changed with that seq
// (or a later one) has arrived, as on macOS (GTK, blind to the returned seq,
// settles for the next changed). WebView2 delivers the changed before the
// ExecuteScriptAsync result (15 of 15 in the spike), the order in which
// macOS's echo check fails: the compose window would see the flush's own
// changed before it recorded what the flush saved, and mark every saved
// draft dirty again. So a changed that arrives while a flush's result is
// outstanding is held back: its content is taken at once and due waiters
// are resolved (their done records the flushed HTML in the window's
// FlushEcho), and Changed is raised for it only once no flush result is
// outstanding. The echo check then sees the record in either order, which
// is GTK's semantics (the record happens before OnChanged of the same
// message) with macOS's seq precision. UI-thread-affine (§7.1): the view
// calls it from the WebView2's events.
//
// The assistant's rewrite is GTK's: the page posts the passage as a
// "rewrite" message, which answers every rewrite waiting (answerRewrites),
// and a bridge that is not running answers at once with the empty target
// (macOS answers nil there and when its evaluation failed). As the flush
// waiters here, and beyond GTK, which answers them only when the web
// process ends, the rewrites waiting are answered with the empty target
// when the document goes (Load), when the page died (Crashed) and when the
// evaluation failed (RewriteFailed): a rewrite must never hang.
//
// The paste of Markdown is GTK's too: the page holds a paste of plain text
// that looks like Markdown and posts it as "paste" (PasteRequested); the
// compose window asks the daemon (ComposeDraftController.PasteMarkdown:
// draft.markdown) and the view evaluates PastedScript, with the HTML or null
// for the text as it is. The page answers only its latest paste, so an
// answer that comes late or for another document does nothing. A picture
// pasted (a screenshot) is held by the page too and posted as "pasteImage"
// (PasteImageRequested, only while the bridge runs and the document is
// editable): the compose window reads the clipboard and inserts the picture
// as its Insert Image does.
//
// The sized mode is GTK's (editor.go OnHeight, bridge.go validHeight; macOS
// ComposeEditorView.sizeReported): the page posts the document's height as
// "height" on every input, paste and resize, and a channel made sized (the
// board's inline reply) raises SizeReported with it, only a finite number
// that is not negative, capped at MaxReportedHeight; any other channel, and
// any other value, ignores it. The host scales it by its zoom and clamps it
// (Board.EditorHeight).

using System;
using System.Collections.Generic;
using System.Text.Json;

namespace Malachi.Core.Html;

/// <summary>The compose editor's side of the bridge: content, readiness and flushes.</summary>
public sealed class EditorChannel
{
    /// <summary>
    /// editor.maxReportedHeight: the largest height, in CSS pixels,
    /// <see cref="SizeReported"/> carries; a taller document reports this.
    /// </summary>
    public const double MaxReportedHeight = 1 << 20;

    private readonly List<Waiter> waiters = [];
    private readonly List<Action<RewriteTarget>> rewrites = [];
    private long nextWaiterId;
    private int heldChanges;

    /// <summary>
    /// A channel; <paramref name="sized"/> makes it report the document's
    /// height (<see cref="SizeReported"/>), <paramref name="readOnly"/> is a
    /// document shown without being editable, where nothing is pasted
    /// (<see cref="PasteImageRequested"/>).
    /// </summary>
    public EditorChannel(bool sized = false, bool readOnly = false)
    {
        Sized = sized;
        IsReadOnly = readOnly;
    }

    /// <summary>Fires once the bridge runs in a document the view loaded.</summary>
    public event EventHandler? Ready;

    /// <summary>
    /// Fires after the page reported new content (debounced, or a flush):
    /// <see cref="Html"/> and <see cref="Text"/> hold it. Raised only while no
    /// flush result is outstanding, after the waiters it resolved.
    /// </summary>
    public event EventHandler? Changed;

    /// <summary>Fires when the formatting at the caret changed.</summary>
    public event EventHandler<EditorState>? StateChanged;

    /// <summary>Fires for Escape (<c>escape</c>) and Ctrl+K (<c>link</c>) in the page.</summary>
    public event EventHandler<string>? KeyPressed;

    /// <summary>
    /// Fires for a <c>paste</c>: plain text that looks like Markdown, which
    /// the page holds until <see cref="PastedScript"/> answers its
    /// <see cref="BridgeMessage.Id"/> (the message's <see cref="BridgeMessage.Text"/>
    /// is the pasted text).
    /// </summary>
    public event EventHandler<BridgeMessage>? PasteRequested;

    /// <summary>
    /// Fires for a <c>pasteImage</c>: a picture pasted (a screenshot), which
    /// the page left out; the host reads it from the clipboard and inserts
    /// it. Only while the bridge runs (<see cref="IsReady"/>) and never for a
    /// <see cref="IsReadOnly"/> document.
    /// </summary>
    public event EventHandler? PasteImageRequested;

    /// <summary>
    /// editor.OnHeight: in the sized mode, the document's height in CSS
    /// pixels as the page last reported it (<see cref="ValidHeight"/>), on
    /// input, paste and resize. Never raised by a channel that is not
    /// <see cref="Sized"/>.
    /// </summary>
    public event EventHandler<double>? SizeReported;

    /// <summary>The channel reports the document's height (the board's inline reply).</summary>
    public bool Sized { get; }

    /// <summary>The document is shown without being editable (the quoted original's panel).</summary>
    public bool IsReadOnly { get; }

    /// <summary>editor.Ready: whether the bridge runs in the current document.</summary>
    public bool IsReady { get; private set; }

    /// <summary>editor.HTML: the body's last known innerHTML (or what was loaded).</summary>
    public string Html { get; private set; } = "";

    /// <summary>editor.Text: the body's last known innerText.</summary>
    public string Text { get; private set; } = "";

    /// <summary>The <c>seq</c> of the last <c>changed</c> of the current document.</summary>
    public long LastSeq { get; private set; }

    /// <summary>
    /// editor.Load: a new document with <paramref name="bodyHtml"/> (already
    /// safe for the page) is being loaded; the view navigates to
    /// <see cref="EditorDocument.Document"/> of it. Callers waiting on a flush
    /// of the old document are released, as they would be were the page not
    /// ready, rewrites waiting get the empty target, and its held changes are
    /// dropped.
    /// </summary>
    public void Load(string bodyHtml)
    {
        ArgumentNullException.ThrowIfNull(bodyHtml);
        IsReady = false;
        Html = bodyHtml;
        Text = "";
        LastSeq = 0;
        heldChanges = 0;
        Drain();
        AnswerRewrites(new RewriteTarget());
    }

    /// <summary>
    /// editor.onMessage: one message the page posted (the view has checked
    /// that it came from the current document). Anything that is not a
    /// string holding a message of a known kind is dropped (null); the view
    /// logs that without the content. Returns the message, so the view can
    /// take a <c>drop</c>'s files from the event.
    /// </summary>
    public BridgeMessage? Receive(string? raw)
    {
        var message = BridgeMessage.TryDecode(raw);
        switch (message?.Type)
        {
            case BridgeMessage.Kinds.Ready:
                IsReady = true;
                Ready?.Invoke(this, EventArgs.Empty);
                return message;
            case BridgeMessage.Kinds.Changed:
                Html = message.Html;
                Text = message.Text;
                LastSeq = message.Seq;
                if (Outstanding())
                {
                    heldChanges++;
                    Resolve();
                }
                else
                {
                    Resolve();
                    Changed?.Invoke(this, EventArgs.Empty);
                }
                return message;
            case BridgeMessage.Kinds.State:
                StateChanged?.Invoke(this, message.State);
                return message;
            case BridgeMessage.Kinds.Rewrite:
                AnswerRewrites(new RewriteTarget { Selected = message.Selected, Text = message.Text });
                return message;
            case BridgeMessage.Kinds.Paste:
                PasteRequested?.Invoke(this, message);
                return message;
            case BridgeMessage.Kinds.PasteImage:
                if (IsReady && !IsReadOnly)
                {
                    PasteImageRequested?.Invoke(this, EventArgs.Empty);
                }
                return message;
            case BridgeMessage.Kinds.Key:
                KeyPressed?.Invoke(this, message.Key);
                return message;
            case BridgeMessage.Kinds.Drop:
                return message;
            case BridgeMessage.Kinds.Height:
                if (Sized && ValidHeight(message.H) is { } css)
                {
                    SizeReported?.Invoke(this, css);
                }
                return message;
            default:
                return null;
        }
    }

    /// <summary>
    /// editor.Flush: asks for the page's current content. Returns null after
    /// calling <paramref name="done"/> at once when the bridge is not
    /// running; otherwise the flush's id: the view evaluates
    /// <see cref="EditorBridge.FlushScript"/> and hands its result to
    /// <see cref="Flushed"/>, and <paramref name="done"/> runs once the
    /// <c>changed</c> it produced has arrived. A failed evaluation calls it
    /// too: a save must never hang.
    /// </summary>
    public long? BeginFlush(Action done)
    {
        ArgumentNullException.ThrowIfNull(done);
        if (!IsReady)
        {
            done();
            return null;
        }
        var id = nextWaiterId++;
        waiters.Add(new Waiter(id, done));
        return id;
    }

    /// <summary>
    /// The page's <c>flush()</c> returned: <paramref name="scriptResult"/> is
    /// the JSON of <c>ExecuteScriptAsync</c> (the <c>seq</c>), null when the
    /// evaluation failed. An id that is no longer waiting (a new document, a
    /// crash) is ignored.
    /// </summary>
    public void Flushed(long id, string? scriptResult)
    {
        var index = waiters.FindIndex(w => w.Id == id);
        if (index < 0)
        {
            return;
        }
        if (ParseFlushResult(scriptResult) is { } seq)
        {
            waiters[index].Seq = seq;
            Resolve();
        }
        else
        {
            var waiter = waiters[index];
            waiters.RemoveAt(index);
            waiter.Done();
        }
        Release();
    }

    /// <summary>
    /// editor.Exec (macOS <c>exec</c>): the script that runs an editing
    /// command through the bridge (<see cref="EditorBridge.ExecScript"/>);
    /// null until the bridge runs in the current document, which ignores the
    /// command as GTK and macOS do. An empty argument is no argument.
    /// </summary>
    public string? ExecScript(string command, string? argument)
    {
        ArgumentNullException.ThrowIfNull(command);
        return IsReady ? EditorBridge.ExecScript(command, argument) : null;
    }

    /// <summary>
    /// editor.FocusStart (macOS <c>focusStart</c>): the script that puts the
    /// caret at the start of the body (<see cref="EditorBridge.FocusStartScript"/>);
    /// null until the bridge runs. The view focuses itself either way.
    /// </summary>
    public string? FocusStartScript() => IsReady ? EditorBridge.FocusStartScript : null;

    /// <summary>
    /// macOS <c>setBottomPadding</c>: the script that gives the document
    /// room under its last line (<see cref="EditorBridge.BottomPaddingScript"/>);
    /// null until the bridge runs. The view applies it again on every
    /// <see cref="Ready"/>: a new document starts without it.
    /// </summary>
    public string? BottomPaddingScript(double pixels) => IsReady ? EditorBridge.BottomPaddingScript(pixels) : null;

    /// <summary>
    /// macOS <c>trimQuoteDisplay</c>: the script that trims the display of a
    /// quoted original (<see cref="EditorBridge.TrimQuoteScript"/>); null
    /// until the bridge runs. It changes what the view shows, never
    /// <see cref="Html"/> or <see cref="Text"/> as they stand.
    /// </summary>
    public string? TrimQuoteScript(string attribution)
    {
        ArgumentNullException.ThrowIfNull(attribution);
        return IsReady ? EditorBridge.TrimQuoteScript(attribution) : null;
    }

    /// <summary>
    /// editor.RewriteTarget (macOS <c>rewriteTarget</c>): notes the passage
    /// the assistant's rewrite works on, the selection or the user's own
    /// text, everything above the line <paramref name="attribution"/> (the
    /// whole body when "" or not found), and calls <paramref name="done"/>
    /// with it. Returns the script the view evaluates
    /// (<see cref="EditorBridge.RewriteTargetScript"/>); null after calling
    /// <paramref name="done"/> at once with the empty target when the bridge
    /// is not running. <paramref name="done"/> runs when the page's
    /// <c>rewrite</c> arrives (every rewrite waiting gets it, as in GTK), or
    /// with the empty target when the document goes (<see cref="Load"/>,
    /// <see cref="Crashed"/>) or the evaluation failed
    /// (<see cref="RewriteFailed"/>).
    /// </summary>
    public string? BeginRewriteTarget(string attribution, Action<RewriteTarget> done)
    {
        ArgumentNullException.ThrowIfNull(attribution);
        ArgumentNullException.ThrowIfNull(done);
        if (!IsReady)
        {
            done(new RewriteTarget());
            return null;
        }
        rewrites.Add(done);
        return EditorBridge.RewriteTargetScript(attribution);
    }

    /// <summary>
    /// The evaluation of a <see cref="BeginRewriteTarget"/> script failed
    /// (the view's <c>ExecuteScriptAsync</c> threw): the rewrites waiting get
    /// the empty target. Its success says nothing: the passage comes as a
    /// message, whichever of the two WebView2 delivers first.
    /// </summary>
    public void RewriteFailed() => AnswerRewrites(new RewriteTarget());

    /// <summary>
    /// editor.ApplyRewrite (macOS <c>applyRewrite</c>): the script that puts
    /// <paramref name="text"/> in place of the passage
    /// <see cref="BeginRewriteTarget"/> noted, or below it, as plain text
    /// (<see cref="EditorBridge.RewriteApplyScript"/>): one step the page's
    /// undo takes back, reported as typing is. Null until the bridge runs in
    /// the current document, which ignores it as GTK and macOS do. The editor
    /// should have the keyboard.
    /// </summary>
    public string? ApplyRewriteScript(string text, bool below)
    {
        ArgumentNullException.ThrowIfNull(text);
        return IsReady ? EditorBridge.RewriteApplyScript(text, below) : null;
    }

    /// <summary>
    /// The answer to the page's <c>paste</c> <paramref name="id"/>
    /// (<see cref="EditorBridge.PastedScript"/>): <paramref name="html"/>,
    /// the daemon's rendering of the Markdown, or the pasted text as it is
    /// when null or empty. Null until the bridge runs in the current
    /// document, which has no paste waiting then.
    /// </summary>
    public string? PastedScript(long id, string? html) => IsReady ? EditorBridge.PastedScript(id, html) : null;

    /// <summary>
    /// The page's process died, or its document was refused; the view is
    /// blank until <see cref="Load"/> is called again (the compose window
    /// reloads <see cref="Html"/>). Waiters are released and rewrites waiting
    /// get the empty target (editor.go's web process terminated); held
    /// changes are raised after them, their content is the latest known.
    /// </summary>
    public void Crashed()
    {
        IsReady = false;
        Drain();
        AnswerRewrites(new RewriteTarget());
        Release();
    }

    /// <summary>
    /// The <c>seq</c> in the JSON result of the flush script: an integer
    /// number (a whole double as well, as NSNumber reads it); null for
    /// anything else.
    /// </summary>
    public static long? ParseFlushResult(string? json)
    {
        if (string.IsNullOrWhiteSpace(json))
        {
            return null;
        }
        try
        {
            using var document = JsonDocument.Parse(json);
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Number)
            {
                return null;
            }
            if (root.TryGetInt64(out var n))
            {
                return n;
            }
            return root.TryGetDouble(out var d) && Math.Floor(d) == d && Math.Abs(d) < 9.007199254740992E15
                ? (long)d
                : null;
        }
        catch (JsonException)
        {
            return null;
        }
    }

    /// <summary>
    /// editor.validHeight: a reported height as the host takes it, a finite
    /// number that is not negative, capped at <see cref="MaxReportedHeight"/>;
    /// null for anything else.
    /// </summary>
    public static double? ValidHeight(double h) =>
        double.IsFinite(h) && h >= 0 ? Math.Min(h, MaxReportedHeight) : null;

    // A flush result is outstanding: some waiter does not know its seq yet.
    private bool Outstanding() => waiters.Exists(w => w.Seq is null);

    // Calls every waiter whose changed has arrived, in order.
    private void Resolve()
    {
        var due = waiters.FindAll(w => w.Seq is { } seq && seq <= LastSeq);
        if (due.Count == 0)
        {
            return;
        }
        waiters.RemoveAll(due.Contains);
        foreach (var waiter in due)
        {
            waiter.Done();
        }
    }

    // Raises Changed for the held changes once no flush result is
    // outstanding.
    private void Release()
    {
        while (heldChanges > 0 && !Outstanding())
        {
            heldChanges--;
            Changed?.Invoke(this, EventArgs.Empty);
        }
    }

    // Releases every waiter: the document they asked about is gone.
    private void Drain()
    {
        var all = waiters.ToArray();
        waiters.Clear();
        foreach (var waiter in all)
        {
            waiter.Done();
        }
    }

    // editor.answerRewrites: every rewrite waiting gets t, in order.
    private void AnswerRewrites(RewriteTarget t)
    {
        var waiting = rewrites.ToArray();
        rewrites.Clear();
        foreach (var done in waiting)
        {
            done(t);
        }
    }

    private sealed class Waiter(long id, Action done)
    {
        public long Id { get; } = id;

        public Action Done { get; } = done;

        // What the page's flush() returned; null until the evaluation came
        // back.
        public long? Seq { get; set; }
    }
}
