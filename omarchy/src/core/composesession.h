// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// One New Message window without its window: what the pane of
// ui/internal/compose/pane.go holds and decides (the rows, the From choice,
// the attachments, the original under the editor, the status line, the
// questions), how a window opens (ui/internal/window/compose_open.go after
// its downloads: draft.create, the fallback from what the pane knows, a
// draft read with draft.get) and the draft behind it
// (core/composedraftcontroller.h). The editor is a ComposeEditor; no web
// view and no QML here.
//
// The session takes a request (ComposeParams, core/composeparams.h) and
// says how it ended: opened(requestId) once a window holds it,
// abandoned(requestId) when nothing opens. ended() says the window goes
// (sent, discarded, or closed after the question).
//
// Everything a view shows of it is plain text; the HTML of the original
// (quotedHtml) is the daemon's sanitised quote and belongs in the locked
// editor view only.
#pragma once

#include "core/apicompose.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/composeattachments.h"
#include "core/composebody.h"
#include "core/composedraftcontroller.h"
#include "core/composeeditor.h"
#include "core/composeparams.h"
#include "core/composeprefill.h"
#include "core/composerecipients.h"
#include "core/composerules.h"
#include "core/composesuggest.h"
#include "core/editorcid.h"
#include "core/rpcclient.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QUrl>
#include <QVariantList>

namespace malachi {

// The completion of the row being typed in.
class ComposeSuggestionsModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role { NameRole = Qt::UserRole + 1, AddressRole, TooltipRole };

    ComposeSuggestionsModel(const Catalog *catalog, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void set(const QList<Contact> &contacts);

private:
    const Catalog *m_catalog;
    QList<Contact> m_contacts;
};

class ComposeSession : public QObject
{
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(malachi::RecipientModel *to READ to CONSTANT)
    Q_PROPERTY(malachi::RecipientModel *cc READ cc CONSTANT)
    Q_PROPERTY(malachi::RecipientModel *bcc READ bcc CONSTANT)
    Q_PROPERTY(bool ccVisible READ ccVisible NOTIFY rowsChanged)
    Q_PROPERTY(bool bccVisible READ bccVisible NOTIFY rowsChanged)
    Q_PROPERTY(QString subject READ subject WRITE setSubject NOTIFY subjectChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool canSend READ canSend NOTIFY canSendChanged)
    Q_PROPERTY(bool comment READ isComment NOTIFY contentChanged)
    Q_PROPERTY(QString commentSummary READ commentSummary NOTIFY contentChanged)
    Q_PROPERTY(QVariantList visibilities READ visibilities NOTIFY contentChanged)
    Q_PROPERTY(QString visibility READ visibility WRITE setVisibility NOTIFY visibilityChanged)
    Q_PROPERTY(QStringList formats READ formats NOTIFY contentChanged)
    Q_PROPERTY(QVariantList fromItems READ fromItems NOTIFY fromChanged)
    Q_PROPERTY(int fromIndex READ fromIndex WRITE setFromIndex NOTIFY fromChanged)
    Q_PROPERTY(bool fromEnabled READ fromEnabled NOTIFY fromChanged)
    Q_PROPERTY(malachi::ComposeAttachmentsModel *attachments READ attachmentsModel CONSTANT)
    Q_PROPERTY(bool canAttach READ canAttach NOTIFY contentChanged)
    Q_PROPERTY(bool canSaveDraft READ canSaveDraft NOTIFY contentChanged)
    Q_PROPERTY(bool hasQuote READ hasQuote NOTIFY contentChanged)
    Q_PROPERTY(QString quoteHeading READ quoteHeading NOTIFY contentChanged)
    Q_PROPERTY(QString includeLabel READ includeLabel NOTIFY contentChanged)
    Q_PROPERTY(QString quotedHtml READ quotedHtml NOTIFY contentChanged)
    Q_PROPERTY(bool includeQuote READ includeQuote WRITE setIncludeQuote NOTIFY includeQuoteChanged)
    Q_PROPERTY(bool quoteCollapsed READ quoteCollapsed WRITE setQuoteCollapsed NOTIFY quoteCollapsedChanged)
    Q_PROPERTY(malachi::ComposeSuggestionsModel *suggestions READ suggestionsModel CONSTANT)
    Q_PROPERTY(bool suggestionsVisible READ suggestionsVisible NOTIFY suggestionsChanged)
    Q_PROPERTY(int suggestionIndex READ suggestionIndex NOTIFY suggestionsChanged)
    Q_PROPERTY(int suggestionField READ suggestionField NOTIFY suggestionsChanged)
    Q_PROPERTY(bool hasOwnText READ hasOwnText NOTIFY hasOwnTextChanged)

public:
    enum State {
        Idle,    // nothing asked yet
        Opening, // the daemon prepares the draft
        Open,    // a window holds it
        Ended,   // sent, discarded, closed or never opened
    };
    Q_ENUM(State)
    // How the window went (End of pane.go).
    enum EndKind { EndClosed, EndSent, EndDiscarded };
    Q_ENUM(EndKind)
    // The answers of the close question.
    enum CloseChoice { CloseCancel, CloseDiscard, CloseSave };
    Q_ENUM(CloseChoice)
    // The recipient rows, for the completion.
    enum Field { FieldTo, FieldCc, FieldBcc };
    Q_ENUM(Field)

    // owner Board: the pane of the Board's detail (app/boardreplies.h,
    // pane.go's LayoutInline and OwnerBoard): the draft is the case's
    // suggested reply (core/composedraftcontroller.h's board rules), the
    // account is always the draft's own (there is no From to choose), the
    // body has no quote of its own, and the editor may be given again (the
    // Board draws the pane in its List or in its panel): it is then loaded
    // with what the one before last reported.
    ComposeSession(RpcClient *client, const Catalog *catalog, QObject *parent = nullptr,
                   composerules::Owner owner = composerules::Owner::Window);
    ~ComposeSession() override;

    // --- wiring (before open) ---

    // All the accounts the daemon lists; again whenever they change.
    void setAccounts(const QList<Account> &accounts);
    // The editor of the user's text; not owned. Loaded once both it and
    // the content are there.
    void setEditor(ComposeEditor *editor);
    // The read-only view of the original, when the window has one: the
    // plain text the message carries is read from it once it is ready.
    // Without one the text is the draft's own text body.
    void setQuotedView(ComposeEditor *view);
    // Where inline pictures are registered for the editor's cid: scheme.
    void setCidRegistry(editor::CidRegistry *registry) { m_cids = registry; }
    editor::CidRegistry *cidRegistry() const { return m_cids; }
    // The setting that makes Discard ask; true without it.
    void setConfirmDelete(std::function<bool()> confirm);
    // contact.search's scope ("" leaves the daemon its default).
    void setSuggestScope(const QString &scope) { m_suggest.setScope(scope); }

    // Takes the request. Once only.
    void open(const ComposeParams &params);

    ComposeDraftController *draftController() { return &m_dc; }
    const composeprefill::ComposeContent &content() const { return m_content; }
    // Whether this window edits draft (Manager.FindDraft).
    bool editsDraft(const Draft &draft) const;

    // --- what the window shows ---

    State state() const { return m_state; }
    RecipientModel *to() { return &m_to; }
    RecipientModel *cc() { return &m_cc; }
    RecipientModel *bcc() { return &m_bcc; }
    bool ccVisible() const { return m_ccVisible; }
    bool bccVisible() const { return m_bccVisible; }
    QString subject() const { return m_subject; }
    void setSubject(const QString &subject);
    QString title() const { return m_title; }
    QString status() const { return m_status; }
    bool canSend() const { return m_state == Open && m_sendEnabled; }
    bool isComment() const { return m_content.comment.has_value(); }
    QString commentSummary() const;
    // [{visibility, label}], empty when there is no choice.
    QVariantList visibilities() const;
    QString visibility() const { return m_visibility; }
    void setVisibility(const QString &visibility);
    // The formats a comment keeps; empty for an e-mail (all of them).
    QStringList formats() const;
    // [{accountId, label, full}]
    QVariantList fromItems() const;
    int fromIndex() const { return m_from.selected; }
    void setFromIndex(int index);
    bool fromEnabled() const { return m_from.enabled; }
    ComposeAttachmentsModel *attachmentsModel() { return &m_attachments; }
    bool canAttach() const { return !isComment(); }
    bool canSaveDraft() const { return !isComment(); }
    bool hasQuote() const { return m_body.hasQuote(); }
    QString quoteHeading() const;
    QString includeLabel() const;
    QString quotedHtml() const { return m_body.quotedHtml; }
    bool includeQuote() const { return hasQuote() && m_includeQuote; }
    void setIncludeQuote(bool include);
    bool quoteCollapsed() const { return m_quoteCollapsed; }
    void setQuoteCollapsed(bool collapsed);
    ComposeSuggestionsModel *suggestionsModel() { return &m_suggestionsModel; }
    bool suggestionsVisible() const { return m_suggest.visible(); }
    int suggestionIndex() const { return m_suggest.selected(); }
    int suggestionField() const { return m_suggestField; }
    bool hasOwnText() const { return m_hasOwnText; }

    // --- what the assistant's row needs (ui/internal/compose write.go and
    // rewrite.go: the pane's editor, kind, attribution and original) ---

    // The editor of the user's text; null before the window gave one.
    ComposeEditor *editor() const { return m_editor; }
    ComposeKind kind() const { return m_content.kind; }
    // The line above the quoted original ("" when not known).
    QString attribution() const { return m_content.attribution; }
    // The plain text of the original ("" without one), as it was loaded.
    QString quotedPlainText() const { return quotedText(); }
    // The account the message is written from.
    QString accountId() const { return formAccount().id; }
    // Asks the editors for their content, then calls done (the pane's
    // flushEditor); done is not called once the session is gone.
    void flush(std::function<void()> done) { formFlushEditor(std::move(done)); }

    // --- what the user does ---

    Q_INVOKABLE void send();
    // Save Draft; nothing for a comment.
    Q_INVOKABLE void saveNow();
    Q_INVOKABLE void discard();
    // The window is asked to close. True: it may go now. False: it stays;
    // closeQuestion is asked, and ended() follows if the answer lets it go.
    Q_INVOKABLE bool requestClose();
    // The answer to closeQuestion.
    Q_INVOKABLE void answerClose(malachi::ComposeSession::CloseChoice choice);
    // The answer to discardQuestion.
    Q_INVOKABLE void answerDiscard(bool confirmed);
    Q_INVOKABLE void showCcBcc();
    Q_INVOKABLE void addAttachmentFiles(const QList<QUrl> &urls);
    Q_INVOKABLE void removeAttachment(int index);
    // A picture for the body: imported inline and registered for cid:;
    // imageInserted then names it.
    Q_INVOKABLE void insertImage(const QUrl &url);
    // The row field is being typed in: its completion follows.
    Q_INVOKABLE void suggestFor(int field, const QString &pending);
    Q_INVOKABLE void moveSuggestion(int delta);
    Q_INVOKABLE bool acceptSuggestion(int index);
    Q_INVOKABLE void hideSuggestions();
    // The editor's web process went: the last reported text is loaded
    // again.
    Q_INVOKABLE void editorCrashed();

signals:
    void stateChanged();
    void rowsChanged();
    void subjectChanged();
    void titleChanged();
    void statusChanged();
    void canSendChanged();
    void contentChanged();
    void visibilityChanged();
    void fromChanged();
    void includeQuoteChanged();
    void quoteCollapsedChanged();
    void suggestionsChanged();
    void hasOwnTextChanged();
    // The draft controller set the status line or Send's state: what the
    // draft holds (unsaved, saving, sending) may have changed. Also when
    // the line stays the same (the Board's paneState follows it).
    void draftTouched();

    // A window holds the request now / nothing opens.
    void opened(int requestId);
    void abandoned(int requestId);
    // A short message for the window's toast (or the main window's, when
    // nothing opened).
    void toast(const QString &text);
    // "Save changes to this draft?" with its three labels; answerClose.
    void closeQuestion(const QString &heading, const QString &cancelLabel, const QString &discardLabel,
                       const QString &saveLabel);
    // "Discard this message?"; answerDiscard.
    void discardQuestion(const QString &heading, const QString &body, const QString &label);
    // The window goes. text: the confirmation of a send, for the main
    // window's toast.
    void ended(malachi::ComposeSession::EndKind kind, const QString &text);
    // A picture was imported and registered: the editor inserts
    // cid:<contentId>.
    void imageInserted(const QString &contentId);

private:
    // What the draft controller reads from and writes to the window
    // (composeForm): forwards to the form* members below.
    class Form;
    friend class Form;
    Account formAccount() const;
    FormRecipients formRecipients() const;
    QString formEditorHtml() const;
    QString formEditorText() const;
    void formFlushEditor(std::function<void()> done);
    void formSetAttachments(const QList<DraftAttachment> &attachments);
    void formSetStatus(const QString &text);
    void formSetSendEnabled(bool enabled);
    void formClose();
    QString formCommentVisibility() const;
    // The editor's content, or without one what the last one reported.
    QString ownHtml() const;
    QString ownText() const;
    bool board() const { return m_dc.owner() == composerules::Owner::Board; }

    const Catalog &tr() const;
    void setState(State state);
    void abandon(const QString &text);
    void create(const ComposeParams &params);
    void readDraft(const ComposeParams &params);
    void begin(composeprefill::ComposeContent content);
    void loadEditor();
    void editorReady();
    void editorChanged();
    void noteOwnText();
    void updateTitle();
    void applyAccounts();
    QString quotedText() const;
    void flushQuoted(std::function<void()> done);
    void importFile(const QString &path, const QString &name, bool isInline,
                    std::function<void(const DraftAttachment &)> then);
    void registerInline(const DraftAttachment &attachment);
    RecipientModel *field(int field);
    Address selfFor(const QString &accountId) const;

    RpcClient *m_client;
    const Catalog *m_catalog;
    State m_state = Idle;
    int m_requestId = 0;
    QList<Account> m_all;
    QList<Account> m_accounts; // the From list
    composerules::FromList m_from;
    QString m_chosenAccount;
    composeprefill::ComposeContent m_content;
    composebody::Layout m_body;
    RecipientModel m_to;
    RecipientModel m_cc;
    RecipientModel m_bcc;
    bool m_ccVisible = false;
    bool m_bccVisible = false;
    QString m_subject;
    QString m_title;
    QString m_status;
    bool m_sendEnabled = true;
    QList<composerules::VisibilityOption> m_visibilityOptions;
    QString m_visibility;
    ComposeAttachmentsModel m_attachments;
    bool m_includeQuote = true;
    bool m_quoteCollapsed = true;
    QString m_quotedPlain;
    bool m_haveQuotedPlain = false;
    QPointer<ComposeEditor> m_editor;
    QPointer<ComposeEditor> m_quotedView;
    bool m_editorLoaded = false;
    // An editor was loaded once: another one given later is loaded with
    // what the last one reported (m_lastHtml), not with the draft again.
    bool m_editorEverLoaded = false;
    QString m_lastHtml;
    QString m_lastText;
    bool m_ownPending = false;
    bool m_hasOwnText = false;
    composerules::FlushEcho m_flushed;
    editor::CidRegistry *m_cids = nullptr;
    composesuggest::Suggestions m_suggest;
    ComposeSuggestionsModel m_suggestionsModel;
    int m_suggestField = FieldTo;
    std::unique_ptr<Form> m_form;
    ComposeDraftController m_dc;
    std::function<void(composerules::CloseAnswer)> m_closeAnswer;
    std::function<void()> m_discardProceed;
    QString m_sentText;
    bool m_ended = false;
};

} // namespace malachi
