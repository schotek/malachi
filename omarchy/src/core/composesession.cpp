// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composesession.h"

#include "core/composeopen.h"
#include "core/composequoted.h"
#include "core/jiratexts.h"
#include "core/readerformat.h"

#include <QLoggingCategory>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcCompose, "malachi.compose")

QString T(const char *msgid)
{
    return QString::fromUtf8(msgid);
}

} // namespace

// --- the completion's rows ----------------------------------------------------

ComposeSuggestionsModel::ComposeSuggestionsModel(const Catalog *catalog, QObject *parent)
    : QAbstractListModel(parent), m_catalog(catalog)
{
}

int ComposeSuggestionsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_contacts.size());
}

QVariant ComposeSuggestionsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_contacts.size())
        return QVariant();
    const Contact &c = m_contacts.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return composesuggest::cleanLine(c.name, composesuggest::MaxContactFieldBytes);
    case AddressRole:
        return composesuggest::cleanLine(c.address, composesuggest::MaxContactFieldBytes);
    case TooltipRole: {
        const Catalog fallback;
        return composesuggest::suggestionTooltip(c, m_catalog ? *m_catalog : fallback);
    }
    }
    return QVariant();
}

QHash<int, QByteArray> ComposeSuggestionsModel::roleNames() const
{
    return {{NameRole, "name"}, {AddressRole, "address"}, {TooltipRole, "tooltip"}};
}

void ComposeSuggestionsModel::set(const QList<Contact> &contacts)
{
    beginResetModel();
    m_contacts = contacts;
    endResetModel();
}

// --- the form the draft controller sees ---------------------------------------

class ComposeSession::Form : public ComposeForm
{
public:
    explicit Form(ComposeSession *s) : m_s(s) {}

    Account account() const override { return m_s->formAccount(); }
    FormRecipients recipients() const override { return m_s->formRecipients(); }
    QString subject() const override { return m_s->m_subject; }
    QList<DraftAttachment> attachments() const override { return m_s->m_attachments.list(); }
    QString editorHtml() const override { return m_s->formEditorHtml(); }
    QString editorText() const override { return m_s->formEditorText(); }
    void flushEditor(std::function<void()> done) override { m_s->formFlushEditor(std::move(done)); }
    void setAttachments(const QList<DraftAttachment> &a) override { m_s->formSetAttachments(a); }
    void setStatus(const QString &text) override { m_s->formSetStatus(text); }
    void toast(const QString &text) override { emit m_s->toast(text); }
    void setSendEnabled(bool enabled) override { m_s->formSetSendEnabled(enabled); }
    void closeForm() override { m_s->formClose(); }
    bool isComment() const override { return m_s->isComment(); }
    QString commentVisibility() const override { return m_s->formCommentVisibility(); }

private:
    ComposeSession *m_s;
};

// --- the session ----------------------------------------------------------------

ComposeSession::ComposeSession(RpcClient *client, const Catalog *catalog, QObject *parent, composerules::Owner owner)
    : QObject(parent),
      m_client(client),
      m_catalog(catalog),
      m_to(this),
      m_cc(this),
      m_bcc(this),
      m_attachments(catalog, this),
      m_suggest(client, [this] { return formAccount().id; }, this),
      m_suggestionsModel(catalog, this),
      m_form(std::make_unique<Form>(this)),
      m_dc(owner, client, catalog, this)
{
    m_dc.setForm(m_form.get());
    m_dc.placeholder = [this] { return composerules::isPlaceholder(m_all); };
    m_dc.onSent = [this](const QString &text) { m_sentText = text; };
    m_dc.unregisterCid = [this](const QString &cid) {
        if (m_cids)
            m_cids->unregister(cid);
    };
    m_dc.confirmDiscard = [this](const QString &heading, const QString &body, const QString &label,
                                 std::function<void()> proceed) {
        m_discardProceed = std::move(proceed);
        emit discardQuestion(heading, body, label);
    };
    m_dc.saveDraftQuestion = [this](std::function<void(composerules::CloseAnswer)> done) {
        m_closeAnswer = std::move(done);
        emit closeQuestion(tr().t(T("Save changes to this draft?")), tr().t(T("_Cancel")), tr().t(T("_Discard")),
                           tr().t(T("_Save Draft")));
    };

    const auto rowChanged = [this] {
        if (!m_dc.draft().closed && m_state == Open)
            m_dc.markDirty();
    };
    int n = 0;
    for (RecipientModel *row : {&m_to, &m_cc, &m_bcc}) {
        const int f = n++;
        connect(row, &RecipientModel::changed, this, rowChanged);
        connect(row, &RecipientModel::typed, this, [this, f](const QString &pending) { suggestFor(f, pending); });
    }
    connect(&m_suggest, &composesuggest::Suggestions::changed, this, [this] {
        m_suggestionsModel.set(m_suggest.visible() ? m_suggest.contacts() : QList<Contact>());
        emit suggestionsChanged();
    });
    m_accounts = composerules::fromAccounts(m_all);
    updateTitle();
}

ComposeSession::~ComposeSession()
{
    // A window destroyed without a close: late answers are dropped, nothing
    // is deleted that the close would have kept.
    m_dc.cleanup();
}

const Catalog &ComposeSession::tr() const
{
    static const Catalog fallback;
    return m_catalog ? *m_catalog : fallback;
}

void ComposeSession::setState(State state)
{
    if (m_state == state)
        return;
    const bool could = canSend();
    m_state = state;
    emit stateChanged();
    if (could != canSend())
        emit canSendChanged();
}

void ComposeSession::setConfirmDelete(std::function<bool()> confirm)
{
    m_dc.confirmDelete = std::move(confirm);
}

bool ComposeSession::editsDraft(const Draft &draft) const
{
    return m_state == Open && composerules::editsDraft(m_dc.draft().draftId, m_dc.draft().replaces, draft);
}

// --- the accounts ---------------------------------------------------------------

void ComposeSession::setAccounts(const QList<Account> &accounts)
{
    m_all = accounts;
    applyAccounts();
}

// setAccounts of pane.go: the From list, what is selected in it, whether
// it may be changed, and the note of the placeholder.
void ComposeSession::applyAccounts()
{
    m_accounts = composerules::fromAccounts(m_all);
    m_from = composerules::fromList(m_accounts, m_chosenAccount, m_content.accountId,
                                    composerules::fromLocked(m_content));
    emit fromChanged();
    if (m_state != Open)
        return;
    const QString note = tr().t(T("Using placeholder account"));
    if (composerules::isPlaceholder(m_all) && !isComment())
        formSetStatus(note);
    else if (m_status == note)
        formSetStatus(QString()); // the accounts arrived
}

QVariantList ComposeSession::fromItems() const
{
    QVariantList out;
    for (const composerules::FromItem &i : m_from.items) {
        out.append(QVariantMap{{QStringLiteral("accountId"), i.accountId},
                               {QStringLiteral("label"), i.label},
                               {QStringLiteral("full"), i.full}});
    }
    return out;
}

void ComposeSession::setFromIndex(int index)
{
    if (!m_from.enabled || index < 0 || index >= m_accounts.size() || index == m_from.selected)
        return;
    m_chosenAccount = m_accounts.at(index).id;
    m_from.selected = index;
    // wireRows of pane.go: another sender is an edit of the draft, and the
    // completion (which is of the sender's account) goes.
    if (m_state == Open && !m_dc.draft().closed)
        m_dc.markDirty();
    m_suggest.hide();
    emit fromChanged();
}

Account ComposeSession::formAccount() const
{
    if (isComment())
        return composerules::commentAccount(m_all, m_content.accountId);
    if (board() && !m_content.accountId.isEmpty()) {
        // The Board's pane has no From: always the draft's account (pane.go
        // account, LayoutInline), never the placeholder or the first one.
        Account a;
        if (!composerules::knownAccount(m_all, m_content.accountId, &a))
            a.id = m_content.accountId;
        return a;
    }
    if (m_from.selected >= 0 && m_from.selected < m_accounts.size())
        return m_accounts.at(m_from.selected);
    if (!m_accounts.isEmpty())
        return m_accounts.first();
    return composerules::placeholderAccount();
}

Address ComposeSession::selfFor(const QString &accountId) const
{
    Account a;
    if (composerules::knownAccount(m_all, accountId, &a))
        return Address{a.config.displayName, a.config.email};
    return composerules::selfAddress(m_all);
}

// --- opening --------------------------------------------------------------------

void ComposeSession::open(const ComposeParams &params)
{
    if (m_state != Idle)
        return;
    m_requestId = params.requestId;
    switch (params.kind) {
    case ComposeKind::Edit:
        if (params.draft) {
            begin(composeprefill::fromDraft(ComposeKind::Edit, *params.draft, params.blocked));
        } else if (!params.draftId.isEmpty()) {
            readDraft(params);
        } else {
            abandon(QString());
        }
        return;
    case ComposeKind::New: {
        composeprefill::ComposeContent content;
        if (!params.mailto.isEmpty() && !composeprefill::parseMailto(params.mailto, &content)) {
            // Never the URI: it is a page's or a message's.
            qCDebug(lcCompose) << "mailto link refused";
            abandon(QString());
            return;
        }
        content.kind = ComposeKind::New;
        content.accountId = params.accountId;
        begin(content);
        return;
    }
    case ComposeKind::Reply:
    case ComposeKind::ReplyAll:
    case ComposeKind::Forward:
        create(params);
        return;
    }
}

void ComposeSession::abandon(const QString &text)
{
    setState(Ended);
    m_ended = true;
    m_dc.abandon();
    if (!text.isEmpty())
        emit toast(text);
    emit abandoned(m_requestId);
}

// draft.create, then the window; only when the daemon cannot answer does
// the window open from what the pane knows (compose.Prefill). A comment
// has no such fallback.
void ComposeSession::create(const ComposeParams &params)
{
    setState(Opening);
    const auto fallback = [this, params](const CallError &error) {
        if (params.comment) {
            abandon(reading::rpcErrorText(composeopen::composeWhat(ComposeKind::Reply, tr()), error, tr()));
            return;
        }
        const QString text =
            composeopen::composeFallbackText(composeopen::composeWhat(params.kind, tr()), error, tr());
        if (!params.source) {
            // Nothing is known of the messages (a forward of several):
            // nothing to write from.
            abandon(text.isEmpty() ? reading::rpcErrorText(composeopen::composeWhat(params.kind, tr()), error, tr())
                                   : text);
            return;
        }
        if (!text.isEmpty())
            emit toast(text);
        composeprefill::ComposeContent content =
            composeprefill::prefill(params.kind, *params.source, selfFor(params.accountId), tr());
        content.accountId = params.accountId;
        content.attribution = params.attribution;
        content.ownHtml = params.ownHtml;
        begin(content);
    };
    if (!m_client) {
        CallError e;
        e.kind = CallError::Kind::NotConnected;
        fallback(e);
        return;
    }
    m_client->call(this, QStringLiteral("draft.create"), params.createParams().toJson(),
                   [this, params, fallback](const CallResult &r) {
                       if (m_state != Opening)
                           return;
                       DraftCreateResult res;
                       if (!r.ok) {
                           qCWarning(lcCompose) << "draft.create failed, kind" << int(r.error.kind);
                           fallback(r.error);
                           return;
                       }
                       if (!DraftCreateResult::fromJson(r.result, &res)) {
                           CallError e;
                           e.kind = CallError::Kind::Protocol;
                           e.method = QStringLiteral("draft.create");
                           fallback(e);
                           return;
                       }
                       composeprefill::ComposeContent content =
                           composeprefill::fromDraft(params.kind, res.draft, res.blocked);
                       content.accountId = params.accountId;
                       content.skipped = int(res.skipped.size());
                       content.attribution = params.attribution;
                       content.ownHtml = params.ownHtml;
                       if (!res.draft.textBody.isEmpty()) {
                           // What the message carries as the original's
                           // plain text, until the original's view says
                           // (setQuotedView).
                           m_quotedPlain = res.draft.textBody;
                       }
                       begin(content);
                   },
                   composeopen::ComposeTimeoutMs);
}

// A saved draft known by its id only (a conversation's draft card).
void ComposeSession::readDraft(const ComposeParams &params)
{
    setState(Opening);
    if (!m_client) {
        abandon(QString());
        return;
    }
    m_client->call(this, QStringLiteral("draft.get"), draftParams(params.accountId, params.draftId),
                   [this](const CallResult &r) {
                       if (m_state != Opening)
                           return;
                       DraftGetResult res;
                       if (!r.ok) {
                           abandon(composeopen::draftOpenErrorText(r.error, tr()));
                           return;
                       }
                       if (!DraftGetResult::fromJson(r.result, &res)) {
                           CallError e;
                           e.kind = CallError::Kind::Protocol;
                           e.method = QStringLiteral("draft.get");
                           abandon(composeopen::draftOpenErrorText(e, tr()));
                           return;
                       }
                       begin(composeprefill::fromDraft(ComposeKind::Edit, res.draft, BlockedContent()));
                   },
                   composeopen::ComposeTimeoutMs);
}

// NewPane of pane.go from its prefill on, then Manager.Open's two toasts.
void ComposeSession::begin(composeprefill::ComposeContent content)
{
    m_content = std::move(content);
    m_to.setAddresses(m_content.to);
    m_cc.setAddresses(m_content.cc);
    m_bcc.setAddresses(m_content.bcc);
    m_subject = m_content.subject;
    m_ccVisible = !m_content.cc.isEmpty();
    m_bccVisible = !m_content.bcc.isEmpty();
    m_visibilityOptions.clear();
    m_visibility = QLatin1String(commentvisibility::Public);
    if (m_content.comment) {
        m_visibilityOptions = composerules::visibilityOptions(m_content.comment->issue, tr());
        m_visibility = composerules::selectedVisibility(*m_content.comment);
    }
    m_dc.setOriginal(m_content.inReplyTo, m_content.forwarding, m_content.comment);
    m_dc.setOpened(m_content.draftId, m_content.version, m_content.replaces, m_content.kind == ComposeKind::Edit);
    // The Board's pane has the draft as it is: no quote apart, no own text.
    m_body = composeprefill::bodyLayout(m_content, !board());
    // What a save has before an editor reported anything (the Board's
    // pane without an editor keeps the draft's body).
    m_lastHtml = board() ? m_body.editorHtml : QString();
    m_lastText.clear();
    if (!m_body.hasQuote()) {
        m_quotedPlain.clear();
    }
    m_haveQuotedPlain = false;
    m_includeQuote = true;
    m_quoteCollapsed = true; // the user's own text has the window
    setState(Open);
    applyAccounts();
    formSetAttachments(m_content.attachments);
    updateTitle();
    emit subjectChanged();
    emit rowsChanged();
    emit contentChanged();
    emit visibilityChanged();
    emit includeQuoteChanged();
    emit quoteCollapsedChanged();
    m_dc.refreshStatus();
    loadEditor();
    if (m_quotedView && hasQuote())
        m_quotedView->setHtml(m_body.quotedHtml);
    emit opened(m_requestId);
    // The daemon quoted the original without its remote images and
    // scripts, or went on without some of its files; said once.
    const QString blocked = composerules::blockedSummary(m_content.blocked, tr());
    if (!blocked.isEmpty())
        emit toast(blocked);
    const QString skipped = composerules::skippedSummary(m_content.skipped, tr());
    if (!skipped.isEmpty())
        emit toast(skipped);
}

// --- the editor -----------------------------------------------------------------

void ComposeSession::setEditor(ComposeEditor *editor)
{
    if (m_editor == editor)
        return;
    if (m_editor) {
        if (m_editorLoaded) {
            m_lastHtml = m_editor->html();
            m_lastText = m_editor->text();
        }
        disconnect(m_editor, nullptr, this, nullptr);
    }
    m_editor = editor;
    m_editorLoaded = false;
    if (!m_editor)
        return;
    connect(m_editor, &ComposeEditor::ready, this, &ComposeSession::editorReady);
    connect(m_editor, &ComposeEditor::changed, this, &ComposeSession::editorChanged);
    loadEditor();
}

void ComposeSession::setQuotedView(ComposeEditor *view)
{
    if (m_quotedView == view)
        return;
    if (m_quotedView)
        disconnect(m_quotedView, nullptr, this, nullptr);
    m_quotedView = view;
    if (!m_quotedView)
        return;
    // What the message carries is read first; the view may then be trimmed
    // for the eye only.
    // (quoted.go, OnReady.) The plain text is taken once; the line of the
    // attribution, which the heading above the view already says, is taken
    // out of the view after every load. The message keeps it: what is
    // saved and sent is m_body, never what the view shows.
    connect(m_quotedView, &ComposeEditor::ready, this, [this] {
        const QPointer<ComposeEditor> view = m_quotedView;
        view->requestContent([this, view](const QString &, const QString &text) {
            if (!view || m_dc.draft().closed || view != m_quotedView)
                return;
            if (!m_haveQuotedPlain) {
                m_quotedPlain = text;
                m_haveQuotedPlain = true;
            }
            view->trimQuote(m_content.attribution);
        });
    });
    if (m_state == Open && hasQuote())
        m_quotedView->setHtml(m_body.quotedHtml);
}

// loadEditor of pane.go: own text from the quick-reply bar makes a close
// ask until the editor reported ready and the draft is marked dirty.
void ComposeSession::loadEditor()
{
    if (!m_editor || m_state != Open || m_editorLoaded)
        return;
    m_editorLoaded = true;
    if (m_editorEverLoaded) {
        // Another editor of the same pane (the Board's List and its panel
        // draw it in turn): what the last one held, nothing marked anew.
        m_editor->setHtml(m_lastHtml);
        return;
    }
    m_editorEverLoaded = true;
    m_ownPending = !m_content.ownHtml.isEmpty();
    m_dc.setOwnTextPending(m_ownPending);
    m_editor->setHtml(m_body.editorHtml);
}

// The editor's OnReady of NewPane, with editorLoaded.
void ComposeSession::editorReady()
{
    if (m_state != Open || !m_editor || m_dc.draft().closed)
        return;
    if (m_content.kind != ComposeKind::New && m_content.kind != ComposeKind::Edit)
        m_editor->focusStart();
    const bool own = m_ownPending;
    m_ownPending = false;
    m_content.ownHtml.clear();
    if (own) {
        // One flush first, so that the editor's own text is known and the
        // flush's echo is not taken for another edit.
        formFlushEditor([this] {
            m_dc.markDirty();
            m_dc.setOwnTextPending(false);
        });
    }
    formFlushEditor([this] { noteOwnText(); });
    // The board's draft learns the editor's own rendering of it, so that
    // settling can tell an edit the editor reported late.
    if (board())
        m_dc.editorReady();
}

// The editor's "changed": the one a flush produces reports what is being
// saved; only other content is an edit.
void ComposeSession::editorChanged()
{
    if (m_state != Open || !m_editor)
        return;
    m_lastHtml = m_editor->html();
    m_lastText = m_editor->text();
    noteOwnText();
    if (m_flushed.echo(m_editor->html()))
        return;
    m_dc.markDirty();
}

void ComposeSession::noteOwnText()
{
    const bool has = m_editor && !m_editor->text().trimmed().isEmpty();
    if (has == m_hasOwnText)
        return;
    m_hasOwnText = has;
    emit hasOwnTextChanged();
}

void ComposeSession::editorCrashed()
{
    if (m_dc.draft().closed || !m_editor || m_state != Open)
        return;
    emit toast(tr().t(T("The editor crashed; your last text was restored")));
    m_editor->setHtml(m_editor->html());
}

QString ComposeSession::ownHtml() const
{
    return m_editor ? m_editor->html() : m_lastHtml;
}

QString ComposeSession::ownText() const
{
    return m_editor ? m_editor->text() : m_lastText;
}

QString ComposeSession::formEditorHtml() const
{
    return m_body.html(ownHtml(), includeQuote());
}

QString ComposeSession::formEditorText() const
{
    return m_body.text(ownText(), quotedText(), includeQuote());
}

void ComposeSession::formFlushEditor(std::function<void()> done)
{
    if (!m_editor) {
        if (done)
            done();
        return;
    }
    const QPointer<ComposeSession> self(this);
    m_editor->requestContent([this, self, done](const QString &html, const QString &text) {
        if (!self)
            return;
        m_lastHtml = html;
        m_lastText = text;
        m_flushed.record(html);
        flushQuoted(done);
    });
}

// --- the original under the editor ---------------------------------------------

QString ComposeSession::quoteHeading() const
{
    return hasQuote() ? composequoted::heading(m_content.attribution, tr()) : QString();
}

QString ComposeSession::includeLabel() const
{
    return hasQuote() ? composequoted::includeLabel(composeModeOf(m_content.kind), tr()) : QString();
}

void ComposeSession::setIncludeQuote(bool include)
{
    if (!hasQuote() || include == m_includeQuote)
        return;
    m_includeQuote = include;
    emit includeQuoteChanged();
    if (!m_dc.draft().closed)
        m_dc.markDirty();
}

void ComposeSession::setQuoteCollapsed(bool collapsed)
{
    if (collapsed == m_quoteCollapsed)
        return;
    m_quoteCollapsed = collapsed;
    emit quoteCollapsedChanged();
}

// The plain text of the original ("" without one): as it was loaded, not
// as the view shows it trimmed.
QString ComposeSession::quotedText() const
{
    if (!hasQuote())
        return QString();
    if (m_haveQuotedPlain || !m_quotedView)
        return m_quotedPlain;
    const QString shown = m_quotedView->text();
    return shown.isEmpty() ? m_quotedPlain : shown;
}

void ComposeSession::flushQuoted(std::function<void()> done)
{
    if (!hasQuote() || !m_quotedView) {
        if (done)
            done();
        return;
    }
    const QPointer<ComposeSession> self(this);
    m_quotedView->requestContent([self, done](const QString &, const QString &) {
        if (self && done)
            done();
    });
}

// --- the rows -------------------------------------------------------------------

void ComposeSession::setSubject(const QString &subject)
{
    if (subject == m_subject)
        return;
    m_subject = subject;
    emit subjectChanged();
    updateTitle();
    if (m_state == Open && !m_dc.draft().closed)
        m_dc.markDirty();
}

void ComposeSession::updateTitle()
{
    const QString title = composerules::windowTitle(m_content.comment, m_subject, tr());
    if (title == m_title)
        return;
    m_title = title;
    emit titleChanged();
}

void ComposeSession::showCcBcc()
{
    if (m_ccVisible && m_bccVisible)
        return;
    m_ccVisible = true;
    m_bccVisible = true;
    emit rowsChanged();
}

FormRecipients ComposeSession::formRecipients() const
{
    FormRecipients out;
    const recipients::Resolved to = m_to.resolved();
    const recipients::Resolved cc = m_cc.resolved();
    const recipients::Resolved bcc = m_bcc.resolved();
    out.to = to.addresses;
    out.cc = cc.addresses;
    out.bcc = bcc.addresses;
    out.ok = to.invalid.isEmpty() && cc.invalid.isEmpty() && bcc.invalid.isEmpty();
    return out;
}

RecipientModel *ComposeSession::field(int field)
{
    switch (field) {
    case FieldTo:
        return &m_to;
    case FieldCc:
        return &m_cc;
    case FieldBcc:
        return &m_bcc;
    }
    return nullptr;
}

void ComposeSession::suggestFor(int f, const QString &pending)
{
    if (!field(f) || m_state != Open)
        return;
    if (f != m_suggestField) {
        m_suggest.hide();
        m_suggestField = f;
    }
    m_suggest.textChanged(pending, pending.size());
}

void ComposeSession::moveSuggestion(int delta)
{
    m_suggest.move(delta);
}

bool ComposeSession::acceptSuggestion(int index)
{
    RecipientModel *row = field(m_suggestField);
    Address address;
    if (!row || !m_suggest.accept(index, &address))
        return false;
    row->add(address);
    return true;
}

void ComposeSession::hideSuggestions()
{
    m_suggest.hide();
}

// --- the comment mode -------------------------------------------------------------

QString ComposeSession::commentSummary() const
{
    return m_content.comment ? jira::clean(m_content.comment->issue.summary) : QString();
}

QVariantList ComposeSession::visibilities() const
{
    QVariantList out;
    for (const composerules::VisibilityOption &o : m_visibilityOptions) {
        out.append(QVariantMap{{QStringLiteral("visibility"), o.visibility}, {QStringLiteral("label"), o.label}});
    }
    return out;
}

void ComposeSession::setVisibility(const QString &visibility)
{
    const QString chosen = composerules::chosenVisibility(m_visibilityOptions, visibility);
    if (m_visibilityOptions.isEmpty() || chosen == m_visibility)
        return;
    m_visibility = chosen;
    emit visibilityChanged();
    // Only the user's choice counts as an edit.
    if (m_state == Open && !m_dc.draft().closed)
        m_dc.markDirty();
}

QString ComposeSession::formCommentVisibility() const
{
    if (m_visibilityOptions.isEmpty())
        return QLatin1String(commentvisibility::Public);
    return composerules::chosenVisibility(m_visibilityOptions, m_visibility);
}

QStringList ComposeSession::formats() const
{
    return isComment() ? composerules::commentFormats() : QStringList();
}

// --- the attachments --------------------------------------------------------------

void ComposeSession::addAttachmentFiles(const QList<QUrl> &urls)
{
    // Nothing attaches to a comment: a dropped file is refused.
    if (m_state != Open || m_dc.draft().closed || isComment())
        return;
    for (const QUrl &url : urls) {
        const QString path = composeattachments::localPath(url);
        if (path.isEmpty()) {
            emit toast(composeattachments::notLocalText(false, tr()));
            continue;
        }
        importFile(path, composeattachments::baseName(path), false, nullptr);
    }
}

void ComposeSession::insertImage(const QUrl &url)
{
    if (m_state != Open || m_dc.draft().closed)
        return;
    if (isComment() && !composerules::commentAllows(QLatin1String(composerules::format::Image)))
        return;
    const QString path = composeattachments::localPath(url);
    if (path.isEmpty()) {
        emit toast(composeattachments::notLocalText(true, tr()));
        return;
    }
    importFile(path, composeattachments::baseName(path), true, [this](const DraftAttachment &a) {
        // What the daemon read is what is shown and sent: the type it found
        // decides, and the editor is served the daemon's copy, never the
        // user's file again (which may have changed since, or be another
        // file by now). Go registers the path and checks no type here.
        if (!editor::isInlinePictureType(a.contentType)) {
            DraftAttachment removed;
            if (m_attachments.remove(a.id, &removed) && m_client) {
                m_client->call(QStringLiteral("attachment.remove"), attachmentParams(formAccount().id, a.id),
                               [](const CallResult &r) {
                                   if (!r.ok)
                                       qCDebug(lcCompose) << "attachment.remove failed, kind" << int(r.error.kind);
                               });
            }
            // Omarchy catalog (omarchy/po)
            emit toast(tr().t(QStringLiteral("Only pictures can be inserted (PNG, JPEG, GIF, WebP)")));
            m_dc.refreshStatus();
            return;
        }
        if (m_cids)
            registerInline(a);
        emit imageInserted(a.contentId);
    });
}

// importFile of pane.go: the path goes to the daemon, which reads the
// file; the attachment is listed once it answered.
void ComposeSession::importFile(const QString &path, const QString &name, bool isInline,
                                std::function<void(const DraftAttachment &)> then)
{
    if (!m_client)
        return;
    formSetStatus(composeattachments::attachingStatus(name, tr()));
    m_client->call(this, QStringLiteral("attachment.import"),
                   attachmentImportPathParams(formAccount().id, path, isInline, name),
                   [this, name, then](const CallResult &r) {
                       if (m_dc.draft().closed)
                           return;
                       AttachmentImportResult res;
                       CallError error = r.error;
                       bool ok = r.ok;
                       if (ok && !AttachmentImportResult::fromJson(r.result, &res)) {
                           ok = false;
                           error = CallError();
                           error.kind = CallError::Kind::Protocol;
                           error.method = QStringLiteral("attachment.import");
                       }
                       if (!ok) {
                           emit toast(reading::rpcErrorText(composeattachments::attachingWhat(name, tr()), error, tr()));
                           m_dc.refreshStatus();
                           return;
                       }
                       m_attachments.append(res.attachment);
                       m_dc.markDirty();
                       if (then)
                           then(res.attachment);
                   });
}

void ComposeSession::removeAttachment(int index)
{
    if (m_state != Open || index < 0 || index >= m_attachments.count())
        return;
    const QString id = m_attachments.list().at(index).id;
    DraftAttachment removed;
    if (!m_attachments.remove(id, &removed))
        return;
    if (removed.isInline && m_cids)
        m_cids->unregister(removed.contentId);
    m_dc.markDirty();
    if (!m_client)
        return;
    // No context but the client's life: the daemon's copy goes even when
    // the window goes first. A failure is only logged.
    m_client->call(QStringLiteral("attachment.remove"), attachmentParams(formAccount().id, id),
                   [](const CallResult &r) {
                       if (!r.ok)
                           qCDebug(lcCompose) << "attachment.remove failed, kind" << int(r.error.kind);
                   });
}

// setAttachments of pane.go: the list is what the daemon kept. An inline
// picture the window did not insert itself (the daemon copied it out of a
// quoted original) is served to the editor from the daemon; one that is
// gone from the list is forgotten.
void ComposeSession::formSetAttachments(const QList<DraftAttachment> &attachments)
{
    if (m_cids) {
        const QStringList gone = composeattachments::droppedInline(m_attachments.list(), attachments);
        for (const QString &cid : gone)
            m_cids->unregister(cid);
    }
    m_attachments.set(attachments);
    if (!m_cids)
        return;
    for (const DraftAttachment &a : attachments) {
        if (a.isInline && !m_cids->registered(a.contentId))
            registerInline(a);
    }
}

void ComposeSession::registerInline(const DraftAttachment &attachment)
{
    const QPointer<RpcClient> client = m_client;
    const QString accountId = formAccount().id;
    const QString id = attachment.id;
    m_cids->registerFetcher(attachment.contentId,
                            [client, accountId, id](editor::CidRegistry::Reply reply, editor::CidRegistry::Fail fail) {
                                if (!client) {
                                    fail();
                                    return;
                                }
                                client->call(QStringLiteral("attachment.get"), attachmentParams(accountId, id),
                                             [reply, fail](const CallResult &r) {
                                                 AttachmentGetResult res;
                                                 if (!r.ok || !AttachmentGetResult::fromJson(r.result, &res)) {
                                                     fail();
                                                     return;
                                                 }
                                                 reply(res.data, res.contentType);
                                             },
                                             editor::FetchTimeoutMs);
                            });
}

// --- the status, Send and the end -------------------------------------------------

void ComposeSession::formSetStatus(const QString &text)
{
    if (text != m_status) {
        m_status = text;
        emit statusChanged();
    }
    emit draftTouched();
}

void ComposeSession::formSetSendEnabled(bool enabled)
{
    if (enabled != m_sendEnabled) {
        const bool could = canSend();
        m_sendEnabled = enabled;
        if (could != canSend())
            emit canSendChanged();
    }
    emit draftTouched();
}

// closeForm of pane.go: the draft controller decided the window goes.
void ComposeSession::formClose()
{
    if (m_ended)
        return;
    m_ended = true;
    m_suggest.hide();
    EndKind kind = EndClosed;
    if (!m_sentText.isEmpty())
        kind = EndSent;
    else if (m_dc.draft().discard)
        kind = EndDiscarded;
    setState(Ended);
    emit ended(kind, m_sentText);
}

void ComposeSession::send()
{
    if (m_state != Open)
        return;
    // What is still being typed in a row counts (Enter was not pressed).
    m_dc.send();
}

void ComposeSession::saveNow()
{
    // No Drafts folder keeps a comment: there is no Save Draft.
    if (m_state != Open || isComment())
        return;
    m_dc.save(composerules::SaveReason::Explicit);
}

void ComposeSession::discard()
{
    if (m_state != Open)
        return;
    m_dc.discard();
}

bool ComposeSession::requestClose()
{
    if (m_state == Idle || m_state == Opening) {
        // Nothing to lose yet; a late answer of the daemon opens nothing.
        abandon(QString());
        return true;
    }
    if (m_dc.draft().closed)
        return true;
    const bool blocked = m_dc.closeRequest();
    if (!blocked) {
        m_suggest.hide();
        if (!m_ended) {
            m_ended = true;
            setState(Ended);
        }
    }
    return !blocked;
}

void ComposeSession::answerClose(CloseChoice choice)
{
    const std::function<void(composerules::CloseAnswer)> answer = std::move(m_closeAnswer);
    m_closeAnswer = nullptr;
    if (!answer)
        return;
    switch (choice) {
    case CloseDiscard:
        answer(composerules::CloseAnswer::Discard);
        return;
    case CloseSave:
        answer(composerules::CloseAnswer::Save);
        return;
    case CloseCancel:
        break;
    }
    answer(composerules::CloseAnswer::Cancel);
}

void ComposeSession::answerDiscard(bool confirmed)
{
    const std::function<void()> proceed = std::move(m_discardProceed);
    m_discardProceed = nullptr;
    if (confirmed && proceed)
        proceed();
}

} // namespace malachi
