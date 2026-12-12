// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// What the compose session needs of an editor, so that the session and its
// tests need no web view: the calls of webview::EditorSession under the
// same names (the window's adapter only forwards), which are those the
// Go pane makes of ui/internal/editor (Load, HTML, Text, Flush, GrabFocus,
// FocusStart, OnReady, OnChanged).
#pragma once

#include <QObject>
#include <QString>

#include <functional>

namespace malachi {

class ComposeEditor : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    // Loads the document with this body; ready() follows once the editor
    // can be asked.
    virtual void setHtml(const QString &html) = 0;
    // The content as the editor last reported it.
    virtual QString html() const = 0;
    virtual QString text() const = 0;
    // Asks the editor for its current content (the flush); done runs once
    // it reported it, after html() and text() hold it.
    virtual void requestContent(std::function<void(const QString &html, const QString &text)> done) = 0;
    void requestHtml(std::function<void(const QString &html)> done)
    {
        requestContent([done](const QString &html, const QString &) {
            if (done)
                done(html);
        });
    }
    void requestText(std::function<void(const QString &text)> done)
    {
        requestContent([done](const QString &, const QString &text) {
            if (done)
                done(text);
        });
    }
    // Nothing of the user's in it, as last reported.
    virtual bool isEmpty() const = 0;
    virtual void focus() = 0;
    // The caret at the start of the document (a reply is written above
    // what it answers).
    virtual void focusStart() = 0;
    // For a read-only view of a quoted original (TrimQuoteDisplay of the
    // Go editor): the line that says who wrote it leaves the view, which
    // is for the eye only; nothing of what the message carries changes.
    virtual void trimQuote(const QString &attribution) { Q_UNUSED(attribution); }
    // The assistant's rewrite (RewriteTarget and ApplyRewrite of the Go
    // editor): the passage it works on, the selection or the user's own
    // text above the line attribution, is noted by the editor and handed
    // to done (selected: it is the selection); an editor without the
    // bridge answers with nothing. applyRewrite puts text, plain text,
    // in place of the noted passage or below it.
    virtual void rewriteTarget(const QString &attribution, std::function<void(bool selected, const QString &text)> done)
    {
        Q_UNUSED(attribution);
        if (done)
            done(false, QString());
    }
    virtual void applyRewrite(const QString &text, bool below)
    {
        Q_UNUSED(text);
        Q_UNUSED(below);
    }

signals:
    // The document is loaded; after every setHtml.
    void ready();
    // The content changed (debounced by the editor); html() and text()
    // hold it. A flush reports with a changed too.
    void changed();
};

} // namespace malachi
