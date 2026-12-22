// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The compose windows of the application: the part of the GTK client's
// compose manager (ui/internal/compose/manager.go Open, FindDraft, remove,
// setAccounts) and of its compose window (compose.go: the close request,
// the close and discard questions, the toast of a pane) that is no rule
// about a draft. The rules are the session's (core/composesession.h); a
// window (qml/ComposeWindow.qml) binds to one ComposeHost and draws it.
//
// One window per message being written. A request of the actions
// controller (composeRequested) is always answered: composeOpened once a
// window holds it, composeAbandoned when none will, also when no window
// could be made. A draft that a window already edits raises that window.
//
// The Board's suggested reply is the same pane without a window
// (makeInline, app/boardreplies.h): a host whose session the board owns,
// drawn by qml/ComposePane.qml in the case's detail as the window draws
// it, with the window's keys and parts but its title, From, the quoted
// original, the assistant's row and its questions (the main window asks).
#pragma once

#include "core/actionscontroller.h"
#include "core/catalog.h"
#include "core/composeeditor.h"
#include "core/composeparams.h"
#include "core/composesession.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <functional>

#include <QQmlEngine>
#include <QQuickWindow>
class AssistantBridge;
class ComposeManager;

// One compose window's object (`compose` in qml/ComposeWindow.qml): the
// session, and what the window needs on top of it: one toast, one question
// (closing with unsaved text, discarding), the sheet of its keys.
class ComposeHost : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *session READ sessionObject CONSTANT)
    // True in a test that brings its own editor: the window draws none.
    Q_PROPERTY(bool ownEditor READ ownEditor CONSTANT)
    // The pane of the Board's detail (makeInline): no window of its own.
    Q_PROPERTY(bool inlinePane READ inlinePane CONSTANT)
    // The window edits a whole existing draft (Edit from Drafts): its
    // text is on white paper, like a message being read.
    Q_PROPERTY(bool wholeDraft READ wholeDraft CONSTANT)
    // The realm of this window's editors (webview EditorWeb::realm): a
    // browser profile and the pictures of this draft, which no other
    // window's editors reach. "" in a test that brings its own editor.
    Q_PROPERTY(QString realm READ realm CONSTANT)
    Q_PROPERTY(QString toastText READ toastText NOTIFY toastChanged)
    Q_PROPERTY(QString toastButton READ toastButton CONSTANT)
    Q_PROPERTY(bool questionOpen READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionHeading READ questionHeading NOTIFY questionChanged)
    Q_PROPERTY(QString questionBody READ questionBody NOTIFY questionChanged)
    Q_PROPERTY(QString questionAddress READ empty CONSTANT)
    Q_PROPERTY(QString questionHost READ empty CONSTANT)
    Q_PROPERTY(QString questionConfirm READ questionConfirm NOTIFY questionChanged)
    Q_PROPERTY(QString questionCancel READ questionCancel NOTIFY questionChanged)
    // The third answer of the close question (Discard); "" otherwise.
    Q_PROPERTY(QString questionAlt READ questionAlt NOTIFY questionChanged)
    Q_PROPERTY(QString questionAltKey READ questionAltKey CONSTANT)
    // The question of discarding is GTK's ConfirmDestructive: Enter
    // cancels it and its yes is keytable "composeQuestionConfirm"
    // (Ctrl+Enter). The question on closing has Save Draft as its default
    // answer (pane.go showSaveDraftQuestion), and Enter saves.
    Q_PROPERTY(bool questionDestructive READ questionDestructive NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirmKey READ questionConfirmKey NOTIFY questionChanged)
    // The assistant's writing row and rewrite of this window
    // (assistantbridge.h compose(window): GTK compose/write.go and
    // rewrite.go): {shown, …, rewrite {open, …}}; shown false while the
    // one-shot requests cannot run, and always for a comment.
    Q_PROPERTY(QVariantMap assistant READ assistantState NOTIFY assistantChanged)

public:
    // inlinePane: the Board's pane (makeInline), owned by parent.
    ComposeHost(ComposeManager *manager, int serial, bool inlinePane = false, QObject *parent = nullptr);
    ~ComposeHost() override;

    malachi::ComposeSession *session() { return &m_session; }
    QObject *sessionObject() { return &m_session; }
    QQuickWindow *window() const { return m_window; }
    int serial() const { return m_serial; }
    bool ownEditor() const { return m_ownEditor; }
    bool inlinePane() const { return m_inline; }
    QString realm() const { return m_realm; }
    bool wholeDraft() const { return m_wholeDraft; }

    QString toastText() const { return m_toast; }
    QString toastButton() const { return QString(); }
    QString empty() const { return QString(); }
    bool questionOpen() const { return m_question != Question::None; }
    QString questionHeading() const { return m_heading; }
    QString questionBody() const { return m_body; }
    QString questionConfirm() const { return m_confirm; }
    QString questionCancel() const { return m_cancel; }
    QString questionAlt() const { return m_alt; }
    QString questionAltKey() const;
    bool questionDestructive() const { return m_question == Question::Discard; }
    QString questionConfirmKey() const;

    // The window's editors (MailEditor.session), once they exist.
    Q_INVOKABLE void setEditors(QObject *editor, QObject *quoted);
    // The window is asked to close (its button, Escape, the compositor):
    // true lets it go. False keeps it: a question is on show.
    Q_INVOKABLE bool closing();
    // Escape: as the window's close button.
    Q_INVOKABLE void close();
    Q_INVOKABLE void confirmQuestion();
    Q_INVOKABLE void cancelQuestion();
    Q_INVOKABLE void altQuestion();
    Q_INVOKABLE void dismissToast();
    Q_INVOKABLE void toastAction() {}
    void showToast(const QString &text);

    // The sheet of the window's keys and the key of a hint (keytable.h).
    Q_INVOKABLE QVariantList helpSections();
    Q_INVOKABLE QString keyOf(const QString &id) const;
    // The row of formatting keys: [{id, keys, label}]; of a comment only
    // what a comment keeps (comment.go restrictToolbar).
    Q_INVOKABLE QVariantList formatKeys() const;
    // Whether the key of the table's id acts in this window: a comment on
    // an issue keeps composerules::commentFormats, attaches nothing, has
    // no recipients, no From and no quote; the choice of its visibility
    // only a comment of a service-desk issue has.
    Q_INVOKABLE bool applies(const QString &id) const;
    // Picker rows {id, label, enabled, section, depth}: the identities of
    // From, and the attachments (to remove one).
    Q_INVOKABLE QVariantList fromItems();
    Q_INVOKABLE QVariantList attachmentItems();
    // What the clipboard holds as text, for a paste into a row of
    // recipients (the row's rules split it).
    Q_INVOKABLE QString clipboardText() const;
    // The compose window is the one the user works in. A field asks when
    // it loses the keyboard: the window going to the background is not
    // the user leaving the field.
    Q_INVOKABLE bool windowActive() const;
    // Where the file dialog starts.
    Q_INVOKABLE QUrl attachFolder() const;
    Q_INVOKABLE void attached(const QUrl &folder);
    // Pasted plain text that may be Markdown (the editor's
    // pasteRequested): the daemon converts it (draft.markdown), and the
    // answer goes back to the editor, once.
    Q_INVOKABLE void pasted(QObject *editor, int id, const QString &text);
    // A picture was pasted into the editor (its pasteImageRequested): the
    // clipboard's picture is written to the private directory and goes in
    // as the Picture button's does (ComposeSession::insertImage), so that
    // it is an inline part of the message and not a data: picture, which
    // the daemon takes out of a draft.
    Q_INVOKABLE void pastedImage();

    // The assistant's row (write.go) and rewrite (rewrite.go); each goes
    // to the Go archive with this window's id. assistantQuick is the
    // Assistant button: the rewrite with text, the field without.
    // assistantWrite is the arrow or Enter in the field and
    // assistantRetry Try Again: the editors are flushed first, so that the
    // request has what they show. assistantStop is Stop or Discard.
    QVariantMap assistantState() const { return m_assistant; }
    Q_INVOKABLE void assistantQuick();
    Q_INVOKABLE void assistantWrite(const QString &instruction);
    Q_INVOKABLE void assistantRetry();
    Q_INVOKABLE void assistantStop();
    Q_INVOKABLE void assistantReplace();
    Q_INVOKABLE void rewritePreset(const QString &id);
    Q_INVOKABLE void rewriteActivate(const QString &text);
    Q_INVOKABLE void rewriteApply(bool below);
    Q_INVOKABLE void rewriteClose();
    // The key of the rewrite's preset at index (keytable rewritePresets).
    Q_INVOKABLE QString presetKey(int index) const;

    // Raises the window.
    void present();

signals:
    void toastChanged();
    void questionChanged();
    void assistantChanged();
    // The row sets its field's text (the instruction back after Stop or
    // a failure, empty while it writes or after Replace).
    void assistantInstruction(const QString &text);
    // The keyboard to a field of the row: "instruction" or "custom" (the
    // rewrite's).
    void assistantFocus(const QString &field);

private:
    friend class ComposeManager;
    enum class Question { None, Close, Discard, Consent };

    void makeWindow();
    void finish(bool closeWindow = true);
    // The assistant's row: opened with the window, closed with it.
    void wireAssistant();
    void closeAssistant();
    void syncAssistant();
    void assistantAction(const QString &name, QVariantMap args = {});
    void flushedAction(const QString &name, const QString &instruction);
    void sendRewriteTarget();
    void applyAssistant(const QString &text, bool below, bool own);
    void askConsent(int token, const QString &heading, const QString &body, const QString &allow);
    void answerConsent(bool allowed);

    ComposeManager *m_manager;
    int m_serial;
    bool m_inline = false;
    malachi::ComposeSession m_session;
    QPointer<QQuickWindow> m_window;
    bool m_ownEditor = false;
    QString m_realm;
    bool m_wholeDraft = false;
    bool m_done = false;
    int m_requestId = 0;

    QString m_toast;
    QTimer m_toastTimer;
    Question m_question = Question::None;
    QString m_heading, m_body, m_confirm, m_cancel, m_alt;
    // The consent question's token (Question::Consent).
    int m_consentToken = 0;

    QPointer<AssistantBridge> m_bridge;
    QVariantMap m_assistant;
};

class ComposeManager : public QObject {
    Q_OBJECT

public:
    struct Wiring {
        malachi::RpcClient *client = nullptr;
        const malachi::Catalog *catalog = nullptr;
        malachi::ActionsController *actions = nullptr;
        // The accounts as the sidebar's load listed them.
        std::function<QList<malachi::Account>()> accounts;
        std::function<bool()> confirmDelete;
        std::function<QString()> suggestScope;
        // A sentence for the main window (a message was queued, a window
        // could not open).
        std::function<void(const QString &)> toast;
        // Tests: the editor of a window (quoted: its read-only panel)
        // instead of the window's own MailEditor.
        std::function<malachi::ComposeEditor *(QObject *parent, bool quoted)> editors;
        // The Assistant (assistantbridge.h), for the windows' writing row
        // and rewrite; null or none: no row.
        std::function<AssistantBridge *()> assistant;
        // The private directory a pasted picture is written to before the
        // daemon imports it (the reader's for opened attachments); none:
        // a pasted picture is not inserted.
        std::function<QString()> pasteDirectory;
    };

    explicit ComposeManager(const Wiring &wiring, QObject *parent = nullptr);
    ~ComposeManager() override;

    // The engine the windows are made in (the main window's).
    void setEngine(QQmlEngine *engine) { m_engine = engine; }

    // A request of the actions controller.
    void open(const malachi::ComposeParams &params);
    // The Board's pane (boardreplies.h): a host without a window, its
    // session owned by the board (Owner::Board) and not opened yet; parent
    // owns it. Not among hosts().
    ComposeHost *makeInline(QObject *parent);
    // A window edits the draft: it is raised (true). Discarding a draft of
    // a conversation's card is that window's then (conversation_draft.go).
    bool raiseDraft(const malachi::Draft &draft);
    // The accounts were read again: every window's From follows.
    void accountsChanged();
    // The main window is closing: every compose window is asked to close.
    // False when one of them keeps a question open (it is raised).
    bool closeAll();
    // The end of a run: every window goes, nothing is asked.
    void shutdown();

    QList<ComposeHost *> hosts() const { return m_hosts; }
    int count() const { return int(m_hosts.size()); }

signals:
    void countChanged();
    // A window was made for a session (tests wait for it).
    void windowOpened(ComposeHost *host);

private:
    friend class ComposeHost;
    void remove(ComposeHost *host);

    Wiring m_wiring;
    QPointer<QQmlEngine> m_engine;
    QList<ComposeHost *> m_hosts;
    // The Board's panes, for the accounts.
    QList<QPointer<ComposeHost>> m_inline;
    int m_serial = 0;
    QString m_attachFolder;
};
