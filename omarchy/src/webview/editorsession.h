// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// One editor: the object behind one MailEditor (MailEditor.qml), which
// holds no logic of its own. It makes the editor's documents
// (core/editordocument.h), publishes them for the view, keeps the exchange
// with the page (core/editorchannel.h) and offers the commands of a compose
// window. The view feeds it the console lines of its page and runs the
// scripts it emits, in the application's script world.
//
// Port of the rest of ui/internal/editor/editor.go (New, Load, Close, the
// crash handling) for this client's engine. README.md, "The editor".
//
// It is the compose session's editor (core/composeeditor.h ComposeEditor):
// setHtml, html, text, requestContent, isEmpty, focus, focusStart and the
// signals ready() and changed() are that interface's.
#pragma once

#include "core/composeeditor.h"
#include "core/editorchannel.h"
#include "core/editordocument.h"

#include <QColor>
#include <QQuickWebEngineProfile>
#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>

namespace malachi::webview {

class EditorRealm;

class EditorSession : public ComposeEditor {
    Q_OBJECT
    // What the view loads and runs: the document's address and its user
    // script. Both change together (documentChanged).
    Q_PROPERTY(QUrl address READ address NOTIFY documentChanged)
    Q_PROPERTY(QString script READ script NOTIFY documentChanged)
    Q_PROPERTY(QString scriptName READ scriptName CONSTANT)
    // There is an editor at all (the locked profile could be had).
    Q_PROPERTY(bool available READ isAvailable CONSTANT)
    // The realm of the window this editor is in (EditorWeb::realm): set
    // before the view exists, never changed after. The view's profile is
    // the realm's.
    Q_PROPERTY(QString realm READ realm WRITE setRealm NOTIFY realmChanged)
    Q_PROPERTY(QQuickWebEngineProfile *profile READ profile NOTIFY realmChanged)
    // The size of the text the user writes, in CSS pixels; 0 is the
    // page's own. Not for a read-only document, which is mail.
    Q_PROPERTY(int textSize READ textSize WRITE setTextSize NOTIFY textSizeChanged)
    // The face the user writes in (editor::isFontFamily); "" the page's own.
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontFamilyChanged)
    // The bridge of the document on display is running.
    Q_PROPERTY(bool ready READ isReady NOTIFY readyChanged)
    // Shows a body without editing it (the quoted original). Takes effect
    // with the next document.
    Q_PROPERTY(bool readOnly READ isReadOnly WRITE setReadOnly NOTIFY readOnlyChanged)
    // The sized mode: the page reports its height (documentHeight) and its
    // body is as tall as what it holds. Takes effect with the next document.
    Q_PROPERTY(bool sized READ isSized WRITE setSized NOTIFY sizedChanged)
    // The document's height in pixels, whole, rounded up; -1 while it is
    // not known. Only in the sized mode.
    Q_PROPERTY(int documentHeight READ documentHeight NOTIFY documentHeightChanged)
    // The colours of the page (core/editordocument.h Palette). A change is
    // followed at once, without a new document. While any of them is not
    // set the page has its own (black on white).
    Q_PROPERTY(QColor textColor MEMBER m_text NOTIFY paletteChanged)
    Q_PROPERTY(QColor paperColor MEMBER m_paper NOTIFY paletteChanged)
    Q_PROPERTY(QColor linkColor MEMBER m_link NOTIFY paletteChanged)
    Q_PROPERTY(QColor quoteLineColor MEMBER m_quoteLine NOTIFY paletteChanged)
    Q_PROPERTY(QColor quoteTextColor MEMBER m_quoteText NOTIFY paletteChanged)
    Q_PROPERTY(bool dark MEMBER m_dark NOTIFY paletteChanged)
    // The document is a whole existing draft (Edit from Drafts), not only
    // what the user writes now: it is shown on white paper like a message
    // being read, whatever the theme (core/editordocument.h paletteFor). A
    // read-only document always is.
    Q_PROPERTY(bool wholeDraft MEMBER m_wholeDraft NOTIFY paletteChanged)
    // The paper the page is on: the canvas under it.
    Q_PROPERTY(QColor shownPaper READ shownPaper NOTIFY paletteChanged)
    // The formatting at the caret (editor.State).
    Q_PROPERTY(bool bold READ bold NOTIFY stateChanged)
    Q_PROPERTY(bool italic READ italic NOTIFY stateChanged)
    Q_PROPERTY(bool underline READ underline NOTIFY stateChanged)
    Q_PROPERTY(bool strike READ strike NOTIFY stateChanged)
    Q_PROPERTY(bool unorderedList READ unorderedList NOTIFY stateChanged)
    Q_PROPERTY(bool orderedList READ orderedList NOTIFY stateChanged)
    Q_PROPERTY(bool link READ link NOTIFY stateChanged)
    Q_PROPERTY(QString block READ block NOTIFY stateChanged)
    Q_PROPERTY(QString align READ align NOTIFY stateChanged)

public:
    explicit EditorSession(QObject *parent = nullptr);
    ~EditorSession() override;

    QUrl address() const { return m_address; }
    QString script() const { return m_script; }
    QString scriptName() const { return editor::bridgeScriptName; }
    bool isAvailable() const;
    QString realm() const { return m_realm; }
    void setRealm(const QString &realm);
    QQuickWebEngineProfile *profile() const;
    int textSize() const { return m_textSize; }
    void setTextSize(int px);
    QString fontFamily() const { return m_fontFamily; }
    void setFontFamily(const QString &family);
    bool isReady() const { return m_channel.isReady(); }
    bool isReadOnly() const { return m_channel.isReadOnly(); }
    void setReadOnly(bool readOnly);
    bool isSized() const { return m_sized; }
    void setSized(bool sized);
    int documentHeight() const { return m_documentHeight; }
    bool bold() const { return m_channel.state().bold; }
    bool italic() const { return m_channel.state().italic; }
    bool underline() const { return m_channel.state().underline; }
    bool strike() const { return m_channel.state().strike; }
    bool unorderedList() const { return m_channel.state().ul; }
    bool orderedList() const { return m_channel.state().ol; }
    bool link() const { return m_channel.state().link; }
    QString block() const { return m_channel.state().block; }
    QString align() const { return m_channel.state().align; }

    editor::EditorChannel *channel() { return &m_channel; }
    editor::Palette palette() const;
    QColor shownPaper() const;

    // Load: replaces the document with one around body (already safe for
    // the page: escaped text, the daemon's draft HTML, the editor's own).
    Q_INVOKABLE void setHtml(const QString &body) override;
    // The body's innerHTML and innerText as last reported (what was loaded
    // until then); requestHtml and requestText ask the page first.
    Q_INVOKABLE QString html() const override { return m_channel.html(); }
    Q_INVOKABLE QString text() const override { return m_channel.text(); }
    // One question to the page for both; at once with what is known when
    // the bridge is not running.
    void requestContent(std::function<void(const QString &html, const QString &text)> done) override;
    // Nothing was written, as last reported: no text but white space and
    // no picture, rule or table.
    Q_INVOKABLE bool isEmpty() const override;
    static bool isEmptyBody(const QString &html, const QString &text);

    // The caret at the start of the body, and the keyboard in the view.
    Q_INVOKABLE void focusStart() override;
    // The keyboard in the view, the caret where it was.
    Q_INVOKABLE void focus() override;

    // Exec: one editing command (editor::isEditingCommand).
    Q_INVOKABLE void exec(const QString &command, const QString &argument = QString());
    Q_INVOKABLE void toggleBold() { exec(QStringLiteral("bold")); }
    Q_INVOKABLE void toggleItalic() { exec(QStringLiteral("italic")); }
    Q_INVOKABLE void toggleUnderline() { exec(QStringLiteral("underline")); }
    Q_INVOKABLE void toggleStrike() { exec(QStringLiteral("strikeThrough")); }
    Q_INVOKABLE void toggleBulletList() { exec(QStringLiteral("insertUnorderedList")); }
    Q_INVOKABLE void toggleNumberedList() { exec(QStringLiteral("insertOrderedList")); }
    Q_INVOKABLE void indent() { exec(QStringLiteral("indent")); }
    Q_INVOKABLE void outdent() { exec(QStringLiteral("outdent")); }
    // "p", "h1" … "h6", "pre", "blockquote".
    Q_INVOKABLE void formatBlock(const QString &tag);
    // A quoted block, or out of one (the GTK compose window's toggle).
    Q_INVOKABLE void toggleQuote();
    Q_INVOKABLE void alignLeft() { exec(QStringLiteral("justifyLeft")); }
    Q_INVOKABLE void alignCenter() { exec(QStringLiteral("justifyCenter")); }
    Q_INVOKABLE void alignRight() { exec(QStringLiteral("justifyRight")); }
    // The selection as a link to address, which the caller has checked.
    Q_INVOKABLE void createLink(const QString &address);
    Q_INVOKABLE void unlink() { exec(QStringLiteral("unlink")); }
    // RemoveFormat and Unlink, as the GTK compose window's button.
    Q_INVOKABLE void clearFormatting();
    Q_INVOKABLE void setForeColor(const QColor &color);
    // The inline picture of contentId at the caret; it shows when the id is
    // registered (EditorWeb::pictures()).
    Q_INVOKABLE void insertImage(const QString &contentId);
    Q_INVOKABLE void undo() { exec(QStringLiteral("undo")); }
    Q_INVOKABLE void redo() { exec(QStringLiteral("redo")); }
    Q_INVOKABLE void setBottomPadding(int px) { m_channel.setBottomPadding(px); }
    // For a read-only view of a quoted original (TrimQuoteDisplay).
    Q_INVOKABLE void trimQuote(const QString &attribution) override { m_channel.trimQuoteDisplay(attribution); }
    // The assistant's rewrite (RewriteTarget, ApplyRewrite).
    void rewriteTarget(const QString &attribution, std::function<void(bool selected, const QString &text)> done) override
    {
        m_channel.rewriteTarget(attribution, [done = std::move(done)](const editor::RewriteTarget &t) {
            if (done)
                done(t.selected, t.text);
        });
    }
    void applyRewrite(const QString &text, bool below) override { m_channel.applyRewrite(text, below); }
    // The answer to pasteRequested.
    Q_INVOKABLE void answerPaste(int id, const QString &html) { m_channel.answerPaste(id, html); }

    // --- for the view (MailEditor.qml) only --------------------------------------
    // The view exists: an editor nothing was loaded into shows an empty
    // document.
    Q_INVOKABLE void start();
    Q_INVOKABLE void consoleMessage(const QString &sourceId, const QString &message);
    // Whether url is the document on display: the only navigation there is.
    Q_INVOKABLE bool accepts(const QUrl &url) const;
    Q_INVOKABLE void loadFailed(const QUrl &url);
    // The document is in the view. Its bridge reports at once; a renderer
    // started after another died sometimes loads the document without the
    // view's script (measured, Qt WebEngine 6.12.1), and then the document
    // is loaded again, twice at most.
    Q_INVOKABLE void loadSucceeded(const QUrl &url);
    Q_INVOKABLE void rendererGone();

signals:
    void realmChanged();
    void textSizeChanged();
    void fontFamilyChanged();
    void documentChanged();
    // The view loads the document it shows once more.
    void reloadRequested();
    void evaluate(const QString &script);
    void readyChanged();
    void readOnlyChanged();
    void sizedChanged();
    void documentHeightChanged();
    void paletteChanged();
    void stateChanged();
    // ready(): the bridge of a new document runs (OnReady); changed(): the
    // page reported new content (OnChanged). Both are ComposeEditor's.
    // Pasted plain text that looks like Markdown is held back; answer with
    // answerPaste(id, html), once. Without a receiver it is pasted as it is.
    void pasteRequested(int id, const QString &text);
    // A picture was pasted: the clipboard holds it (pasteImageRequested of
    // the channel).
    void pasteImageRequested();
    // The view should take the keyboard.
    void focusRequested();
    // There is no editor: no profile, the document failed to load, or its
    // renderer died twice (OnCrashed). What was last reported stays
    // readable (html(), text()).
    void unavailable();

protected:
    void connectNotify(const QMetaMethod &signal) override;

private:
    void load(const QString &body);
    EditorRealm *realmObject() const;

    QString m_realm;
    int m_textSize = 0;
    int m_loadedTextSize = 0;
    QString m_fontFamily;
    QString m_loadedFontFamily;

    editor::EditorChannel m_channel;
    QUrl m_address;
    QString m_script;
    bool m_sized = false;
    bool m_loaded = false;
    bool m_retried = false;
    // How often the document on display was loaded again because its
    // bridge did not come up.
    int m_reloads = 0;
    bool m_pasteRelayed = false;
    int m_documentHeight = -1;
    bool m_wholeDraft = false;
    QColor m_text;
    QColor m_paper;
    QColor m_link;
    QColor m_quoteLine;
    QColor m_quoteText;
    bool m_dark = false;
};

} // namespace malachi::webview
