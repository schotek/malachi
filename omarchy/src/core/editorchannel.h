// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the bridge state of ui/internal/editor/editor.go (Editor: Load,
// HTML, Text, Ready, Flush, Exec, SetBottomPadding, TrimQuoteDisplay,
// FocusStart, RewriteTarget, ApplyRewrite, onMessage, paste) without its
// web view: what the host knows of the page and what it asks of it. The
// view (src/webview, MailEditor) feeds it the console lines of its page and
// evaluates the scripts it emits; nothing here knows a web engine, so the
// whole exchange is tested without one.
//
// Every message is taken only from the editor's own script, with the token
// of the document on display, in a shape decodeMessage reads
// (core/editorbridge.h); everything else is counted and dropped.
#pragma once

#include "core/editorbridge.h"

#include <QList>
#include <QObject>
#include <QString>

#include <functional>

namespace malachi::editor {

class EditorChannel : public QObject {
    Q_OBJECT

public:
    explicit EditorChannel(QObject *parent = nullptr);

    // Load: a new document around bodyHtml is on its way into the view. The
    // bridge is not running until its "ready" comes; whoever waited for the
    // page before is answered now. Returns the document's token.
    QString load(const QString &bodyHtml);
    // The token of the document on display; "" before the first.
    QString token() const { return m_token; }

    // The body's last known innerHTML (what was loaded until the page
    // reports) and innerText.
    QString html() const { return m_html; }
    QString text() const { return m_text; }
    // The bridge is running.
    bool isReady() const { return m_ready; }
    // The formatting at the caret, as last reported.
    State state() const { return m_state; }

    // Flush: asks the page for its content and calls done once a fresh
    // "changed" has arrived; at once when the bridge is not running, and
    // (this client's) after FlushTimeoutMs when the page does not answer,
    // with what was known last.
    void flush(std::function<void()> done);
    static constexpr int FlushTimeoutMs = 5000;

    // Exec: one editing command on the selection (isEditingCommand).
    // Ignored until the document is ready.
    void exec(const QString &command, const QString &argument = QString());
    // SetBottomPadding: room under the document's last line, CSS pixels.
    void setBottomPadding(int px);
    // TrimQuoteDisplay: for a read-only view of a quoted original, for
    // showing only. Ignored for an editable page and until it is ready.
    void trimQuoteDisplay(const QString &attribution);
    // FocusStart: the caret at the beginning of the body. The view takes
    // the keyboard itself.
    void focusStart();

    // RewriteTarget: notes the passage the assistant's rewrite works on and
    // calls done with it; with an empty target when the bridge is not
    // running or the page goes away.
    void rewriteTarget(const QString &attribution, std::function<void(RewriteTarget)> done);
    // ApplyRewrite.
    void applyRewrite(const QString &text, bool below);

    // ReadOnly: the page shows a body without editing it. Set before load.
    void setReadOnly(bool readOnly) { m_readOnly = readOnly; }
    bool isReadOnly() const { return m_readOnly; }

    // The answer to pasteRequested(id): the HTML to insert in place of the
    // held-back text, or "" for the text as it is. A page loaded meanwhile
    // ignores it.
    void answerPaste(int id, const QString &html);

    // One console line of the view's page. Returns whether it was a
    // message of the bridge.
    bool consoleMessage(const QString &sourceId, const QString &message);
    // The renderer died: the bridge is gone until the next load.
    void rendererGone();
    // Close: the view goes; nothing is reported any more.
    void close();

    // How many console lines were not the bridge's (the engine's reports,
    // a wrong token, a wrong source) and how many of the bridge's were not
    // messages.
    int foreignLines() const { return m_foreign; }
    int badMessages() const { return m_bad; }
    int pendingTimers() const { return m_timers; }

signals:
    // A script for the view to run in the application's world.
    void evaluate(const QString &script);
    // OnReady, OnChanged, OnState, OnHeight.
    void ready();
    void changed();
    void stateChanged();
    void heightReported(double css);
    // OnPaste: pasted plain text that looks like Markdown is held back;
    // answerPaste(id, …) must follow, once. Without a receiver the text is
    // pasted as it is.
    void pasteRequested(int id, const QString &text);
    // A picture was pasted (a screenshot on the clipboard); the page left
    // it out, the host reads the clipboard and inserts it.
    void pasteImageRequested();

private:
    void handle(const BridgeMessage &message);
    void startTimer(const BridgeMessage &message);
    void answerWaiters();
    void answerRewrites(const RewriteTarget &target);

    QString m_token;
    QString m_html;
    QString m_text;
    State m_state;
    bool m_ready = false;
    bool m_readOnly = false;
    bool m_closed = false;
    int m_bottomPadding = 0;
    int m_generation = 0;
    int m_timers = 0;
    int m_foreign = 0;
    int m_bad = 0;
    QList<std::function<void()>> m_waiters;
    QList<std::function<void(RewriteTarget)>> m_rewrites;
};

} // namespace malachi::editor
