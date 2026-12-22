// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/composemanager.h"

#include "app/assistantbridge.h"
#include "app/keytable.h"
#include "app/translator.h"
#include "core/apimethods.h"
#include "core/attachmentfiles.h"
#include "webview/editorweb.h"
#include "webview/lockdown.h"

#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QImage>
#include <QMimeData>
#include <QDir>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QStandardPaths>

using namespace malachi;

namespace {

// How long a toast of a compose window stays (Adw.Toast's default).
constexpr int ToastMs = 5000;
// A paste is not worth waiting longer for: it goes in as it is.
constexpr int MarkdownTimeoutMs = 5000;

} // namespace

// --- one window -------------------------------------------------------------------

ComposeHost::ComposeHost(ComposeManager *manager, int serial, bool inlinePane, QObject *parent)
    : QObject(parent ? parent : manager), m_manager(manager), m_serial(serial), m_inline(inlinePane),
      m_session(manager->m_wiring.client, manager->m_wiring.catalog, nullptr,
                inlinePane ? composerules::Owner::Board : composerules::Owner::Window) {
    setObjectName(inlinePane ? QStringLiteral("boardReply%1").arg(serial) : QStringLiteral("compose%1").arg(serial));
    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, &ComposeHost::dismissToast);

    const ComposeManager::Wiring &w = manager->m_wiring;
    if (w.accounts)
        m_session.setAccounts(w.accounts());
    if (w.confirmDelete)
        m_session.setConfirmDelete(w.confirmDelete);
    if (w.suggestScope)
        m_session.setSuggestScope(w.suggestScope());
    m_ownEditor = bool(w.editors);
    if (m_ownEditor) {
        m_session.setEditor(w.editors(this, false));
        m_session.setQuotedView(w.editors(this, true));
    } else if (webview::lockdownInForce()) {
        // A realm of this window's own: its editors' profile and the
        // pictures of its draft. Another window's quoted mail, which may
        // name any id, is not shown them.
        m_realm = inlinePane ? QStringLiteral("board-reply-%1").arg(serial) : QStringLiteral("compose-%1").arg(serial);
        m_session.setCidRegistry(webview::EditorWeb::instance()->realm(m_realm)->pictures());
    }

    // Without a window of its own (the Board's pane) a toast is the main
    // window's (showToast).
    connect(&m_session, &ComposeSession::toast, this, &ComposeHost::showToast);
    // The Board's pane: its questions, its opening and its end are the
    // board's (BoardReplies), never a window's.
    if (inlinePane)
        return;
    connect(&m_session, &ComposeSession::closeQuestion, this,
            [this](const QString &heading, const QString &cancel, const QString &discard, const QString &save) {
                m_question = Question::Close;
                m_heading = heading;
                m_body.clear();
                m_cancel = Translator::plain(cancel);
                m_alt = Translator::plain(discard);
                m_confirm = Translator::plain(save);
                emit questionChanged();
                present();
            });
    connect(&m_session, &ComposeSession::discardQuestion, this,
            [this](const QString &heading, const QString &body, const QString &label) {
                m_question = Question::Discard;
                m_heading = heading;
                m_body = body;
                m_cancel = Translator::plain(m_manager->m_wiring.catalog->t(QStringLiteral("_Cancel")));
                m_alt.clear();
                m_confirm = Translator::plain(label);
                emit questionChanged();
            });
    connect(&m_session, &ComposeSession::opened, this, [this](int requestId) {
        makeWindow();
        if (!m_window) {
            // Nothing can show the draft: nothing of it is kept or sent.
            m_session.requestClose();
            m_manager->m_wiring.actions->composeAbandoned(requestId);
            // Omarchy catalog (omarchy/po)
            m_manager->m_wiring.toast(m_manager->m_wiring.catalog->t(QStringLiteral("The compose window could not be opened")));
            finish();
            return;
        }
        m_manager->m_wiring.actions->composeOpened(requestId);
        wireAssistant();
        emit m_manager->windowOpened(this);
    });
    connect(&m_session, &ComposeSession::abandoned, this, [this](int requestId) {
        m_manager->m_wiring.actions->composeAbandoned(requestId);
        finish();
    });
    connect(&m_session, &ComposeSession::ended, this, [this](ComposeSession::EndKind kind, const QString &text) {
        // What a sent message says is the main window's to show: this
        // one is going (compose.Manager.OnSent).
        if (kind == ComposeSession::EndSent && !text.isEmpty())
            m_manager->m_wiring.toast(text);
        finish();
    });
}

ComposeHost::~ComposeHost() {
    closeAssistant();
    if (!m_ownEditor) {
        m_session.setEditor(nullptr);
        m_session.setQuotedView(nullptr);
    }
    if (m_window)
        delete m_window.data();
    // The views are gone with the window: so is their realm. The session
    // (a member, which goes after this) has nothing left to take out of it.
    if (!m_realm.isEmpty()) {
        m_session.setCidRegistry(nullptr);
        if (webview::EditorWeb *web = webview::EditorWeb::existing())
            web->release(m_realm);
    }
}

QString ComposeHost::questionAltKey() const {
    return keytable::hint("closeDiscard");
}

QString ComposeHost::questionConfirmKey() const {
    return questionDestructive() ? keytable::hint("composeQuestionConfirm") : keytable::written(QStringLiteral("Return"));
}

void ComposeHost::makeWindow() {
    if (m_window || !m_manager->m_engine)
        return;
    QQmlComponent component(m_manager->m_engine, QUrl(QStringLiteral("qrc:/qml/ComposeWindow.qml")));
    QObject *made = component.createWithInitialProperties({{QStringLiteral("compose"), QVariant::fromValue<QObject *>(this)}},
                                                          m_manager->m_engine->rootContext());
    auto *window = qobject_cast<QQuickWindow *>(made);
    if (!window) {
        qWarning("malachi.app: the compose window could not be made: %s", qPrintable(component.errorString()));
        delete made;
        return;
    }
    QQmlEngine::setObjectOwnership(window, QQmlEngine::CppOwnership);
    window->setObjectName(objectName());
    m_window = window;
    present();
}

void ComposeHost::present() {
    if (!m_window)
        return;
    m_window->show();
    m_window->raise();
    m_window->requestActivate();
}

void ComposeHost::setEditors(QObject *editor, QObject *quoted) {
    if (m_ownEditor)
        return;
    m_session.setEditor(qobject_cast<ComposeEditor *>(editor));
    m_session.setQuotedView(qobject_cast<ComposeEditor *>(quoted));
}

bool ComposeHost::closing() {
    if (m_done)
        return true;
    if (questionOpen())
        return false; // answered first
    if (!m_session.requestClose())
        return false;
    // The close that asked goes on by itself.
    finish(false);
    return true;
}

void ComposeHost::close() {
    if (closing() && m_window)
        m_window->close();
}

// The window goes and this object after it. Idempotent.
void ComposeHost::finish(bool closeWindow) {
    if (m_done)
        return;
    m_done = true;
    // The assistant's request under way and its question go with it.
    closeAssistant();
    // The editors are the window's and go with it.
    if (!m_ownEditor) {
        m_session.setEditor(nullptr);
        m_session.setQuotedView(nullptr);
    }
    if (m_question != Question::None) {
        m_question = Question::None;
        emit questionChanged();
    }
    m_manager->remove(this);
    if (m_window) {
        if (closeWindow)
            m_window->close();
        m_window->deleteLater();
    }
    deleteLater();
}

void ComposeHost::confirmQuestion() {
    const Question q = m_question;
    if (q == Question::None)
        return;
    m_question = Question::None;
    emit questionChanged();
    if (q == Question::Consent)
        answerConsent(true);
    else if (q == Question::Close)
        m_session.answerClose(ComposeSession::CloseSave);
    else
        m_session.answerDiscard(true);
}

void ComposeHost::cancelQuestion() {
    const Question q = m_question;
    if (q == Question::None)
        return;
    m_question = Question::None;
    emit questionChanged();
    if (q == Question::Consent)
        answerConsent(false);
    else if (q == Question::Close)
        m_session.answerClose(ComposeSession::CloseCancel);
    else
        m_session.answerDiscard(false);
}

void ComposeHost::altQuestion() {
    if (m_question != Question::Close)
        return;
    m_question = Question::None;
    emit questionChanged();
    m_session.answerClose(ComposeSession::CloseDiscard);
}

void ComposeHost::showToast(const QString &text) {
    if (text.isEmpty())
        return;
    if (!m_window || m_done) {
        // No window of this message to say it in.
        m_manager->m_wiring.toast(text);
        return;
    }
    m_toast = text;
    m_toastTimer.start(ToastMs);
    emit toastChanged();
}

void ComposeHost::dismissToast() {
    if (m_toast.isEmpty())
        return;
    m_toast.clear();
    m_toastTimer.stop();
    emit toastChanged();
}

QString ComposeHost::keyOf(const QString &id) const {
    return keytable::hint(id.toLatin1().constData());
}

QVariantList ComposeHost::helpSections() {
    using keytable::Label;
    using keytable::Section;
    const Catalog &tr = *m_manager->m_wiring.catalog;
    const auto action = [&](const keytable::Entry &e) {
        switch (e.label) {
        case Label::Msgid: {
            QString label = Translator::plain(tr.t(QString::fromUtf8(e.text)));
            // "Bold (Ctrl+B)": the key has its own column.
            if (const qsizetype paren = label.indexOf(QStringLiteral(" (")); paren > 0 && label.endsWith(QLatin1Char(')')))
                label.truncate(paren);
            return label;
        }
        case Label::Include: {
            const QString label = m_session.includeLabel();
            // Omarchy catalog (omarchy/po)
            return label.isEmpty() ? tr.t(QStringLiteral("Include the quoted message or not")) : Translator::plain(label);
        }
        default:
            break;
        }
        return QString::fromUtf8(e.text);
    };
    QVariantList out;
    for (const Section section : {Section::Compose, Section::Formatting}) {
        QVariantList keys;
        for (const keytable::Entry &e : keytable::entries()) {
            if (e.section == section && e.inSheet && applies(QString::fromLatin1(e.id)))
                keys.append(QVariantMap{{QStringLiteral("keys"), QString::fromUtf8(e.shown)}, {QStringLiteral("action"), action(e)}});
        }
        out.append(QVariantMap{{QStringLiteral("title"), section == Section::Compose ? tr.t(QStringLiteral("New Message"))
                                                                                     : tr.t(QStringLiteral("Formatting"))},
                               {QStringLiteral("keys"), keys}});
    }
    return out;
}

bool ComposeHost::applies(const QString &id) const {
    // The Board's pane has no From (the draft's account), no quoted
    // original, no assistant's row and no question of its own.
    if (m_inline) {
        static const QStringList windowOnly{
            QStringLiteral("from"), QStringLiteral("include"), QStringLiteral("quote"),
            QStringLiteral("closeDiscard"), QStringLiteral("composeQuestionConfirm"),
        };
        if (windowOnly.contains(id))
            return false;
    }
    // The assistant's keys act while its row shows (never for a comment).
    static const QStringList assistantKeys{
        QStringLiteral("composeAssistant"), QStringLiteral("composeInstruction"), QStringLiteral("composeReplace"),
        QStringLiteral("composeInsertBelow"), QStringLiteral("composeRetry"), QStringLiteral("rewritePresets"),
    };
    if (assistantKeys.contains(id))
        return !m_session.isComment() && m_assistant.value(QStringLiteral("shown")).toBool();
    // The comment's visibility is a choice of a service-desk issue only.
    if (id == QLatin1String("visibility"))
        return m_session.isComment() && !m_session.visibilities().isEmpty();
    if (!m_session.isComment())
        return true;
    static const QStringList mailOnly{
        QStringLiteral("save"),         QStringLiteral("attach"),  QStringLiteral("picture"),
        QStringLiteral("removeAttachment"), QStringLiteral("ccBcc"), QStringLiteral("from"),
        QStringLiteral("toRecipients"), QStringLiteral("include"), QStringLiteral("quote"),
    };
    if (mailOnly.contains(id))
        return false;
    // The formatting keys by the format each applies (comment.go
    // toolbarFormats).
    static const QHash<QString, QString> formats{
        {QStringLiteral("bold"), QLatin1String(composerules::format::Bold)},
        {QStringLiteral("italic"), QLatin1String(composerules::format::Italic)},
        {QStringLiteral("underline"), QLatin1String(composerules::format::Underline)},
        {QStringLiteral("bullets"), QLatin1String(composerules::format::BulletList)},
        {QStringLiteral("numbers"), QLatin1String(composerules::format::NumberedList)},
        {QStringLiteral("blockquote"), QLatin1String(composerules::format::Quote)},
        {QStringLiteral("link"), QLatin1String(composerules::format::Link)},
        {QStringLiteral("clear"), QLatin1String(composerules::format::Clear)},
    };
    const auto it = formats.constFind(id);
    return it == formats.constEnd() || composerules::commentAllows(*it);
}

// --- the assistant's row and rewrite ------------------------------------------
// GTK compose/write.go and rewrite.go over the Go archive
// (assistantbridge.h, part 3): the row's state and rules are the Go
// code's; here the editor is asked and fed, and the window's question
// asks the consent.

namespace {

// The kind as the assistant's bar names it (quoted.go writeMode).
QString writeMode(ComposeKind kind) {
    switch (kind) {
    case ComposeKind::Reply:
        return QStringLiteral("reply");
    case ComposeKind::ReplyAll:
        return QStringLiteral("replyAll");
    case ComposeKind::Forward:
        return QStringLiteral("forward");
    case ComposeKind::Edit:
        return QStringLiteral("edit");
    case ComposeKind::New:
        break;
    }
    return QStringLiteral("new");
}

} // namespace

void ComposeHost::wireAssistant() {
    if (m_bridge || m_done || !m_manager->m_wiring.assistant)
        return;
    AssistantBridge *a = m_manager->m_wiring.assistant();
    if (!a)
        return;
    m_bridge = a;
    connect(a, &AssistantBridge::composeChanged, this, [this](const QString &window) {
        if (window != objectName() || !m_bridge)
            return;
        m_assistant = m_bridge->compose(window);
        emit assistantChanged();
    });
    connect(a, &AssistantBridge::composeInstruction, this, [this](const QString &window, const QString &text) {
        if (window == objectName())
            emit assistantInstruction(text);
    });
    connect(a, &AssistantBridge::composeFocus, this, [this](const QString &window, const QString &field) {
        if (window == objectName())
            emit assistantFocus(field);
    });
    connect(a, &AssistantBridge::composeTargetRequested, this, [this](const QString &window) {
        if (window == objectName())
            sendRewriteTarget();
    });
    connect(a, &AssistantBridge::composeApply, this,
            [this](const QString &window, const QString &text, bool below, bool own) {
                if (window == objectName())
                    applyAssistant(text, below, own);
            });
    connect(a, &AssistantBridge::oneShotConsent, this,
            [this](int token, const QString &window, const QString &heading, const QString &body, const QString &allow) {
                if (window == objectName())
                    askConsent(token, heading, body, allow);
            });
    connect(&m_session, &ComposeSession::hasOwnTextChanged, this, &ComposeHost::syncAssistant);
    connect(&m_session, &ComposeSession::fromChanged, this, &ComposeHost::syncAssistant);
    assistantAction(QStringLiteral("composeOpen"), {{QStringLiteral("mode"), writeMode(m_session.kind())},
                                                    {QStringLiteral("comment"), m_session.isComment()},
                                                    {QStringLiteral("account"), m_session.accountId()},
                                                    {QStringLiteral("hasText"), m_session.hasOwnText()}});
}

void ComposeHost::closeAssistant() {
    if (!m_bridge)
        return;
    AssistantBridge *a = m_bridge;
    m_bridge = nullptr;
    disconnect(a, nullptr, this, nullptr);
    a->action(QStringLiteral("composeClose"), {{QStringLiteral("window"), objectName()}});
    if (!m_assistant.isEmpty()) {
        m_assistant.clear();
        emit assistantChanged();
    }
}

// What the row depends on: the user's own text (the pane's OnOwnText) and
// the account the note of the prompt is the profile's of.
void ComposeHost::syncAssistant() {
    assistantAction(QStringLiteral("composeSet"), {{QStringLiteral("account"), m_session.accountId()},
                                                   {QStringLiteral("hasText"), m_session.hasOwnText()}});
}

void ComposeHost::assistantAction(const QString &name, QVariantMap args) {
    if (!m_bridge || m_done)
        return;
    args.insert(QStringLiteral("window"), objectName());
    m_bridge->action(name, args);
}

// request of write.go: the editors are flushed first, so that the request
// has what they show.
void ComposeHost::flushedAction(const QString &name, const QString &instruction) {
    if (!m_bridge || m_done)
        return;
    const QPointer<ComposeHost> self(this);
    m_session.flush([self, name, instruction] {
        if (!self || self->m_done || !self->m_bridge)
            return;
        ComposeSession &s = self->m_session;
        const ComposeEditor *editor = s.editor();
        self->assistantAction(name, {{QStringLiteral("text"), instruction},
                                     {QStringLiteral("subject"), s.subject()},
                                     {QStringLiteral("own"), editor ? editor->text() : QString()},
                                     {QStringLiteral("quote"), s.quotedPlainText()}});
    });
}

void ComposeHost::assistantQuick() { assistantAction(QStringLiteral("composeQuick")); }

void ComposeHost::assistantWrite(const QString &instruction) {
    flushedAction(QStringLiteral("writeStart"), instruction);
}

void ComposeHost::assistantRetry() { flushedAction(QStringLiteral("writeRetry"), QString()); }

void ComposeHost::assistantStop() { assistantAction(QStringLiteral("writeStop")); }

void ComposeHost::assistantReplace() { assistantAction(QStringLiteral("writeReplace")); }

void ComposeHost::rewritePreset(const QString &id) {
    assistantAction(QStringLiteral("rewriteStart"), {{QStringLiteral("item"), id}});
}

void ComposeHost::rewriteActivate(const QString &text) {
    assistantAction(QStringLiteral("rewriteActivate"), {{QStringLiteral("text"), text}});
}

void ComposeHost::rewriteApply(bool below) {
    assistantAction(QStringLiteral("rewriteApply"), {{QStringLiteral("below"), below}});
}

void ComposeHost::rewriteClose() { assistantAction(QStringLiteral("rewriteClose")); }

QString ComposeHost::presetKey(int index) const {
    const keytable::Entry *e = keytable::entry("rewritePresets");
    if (!e || index < 0 || index >= e->sequences.size())
        return QString();
    return keytable::written(e->sequences.at(index));
}

// fetchTarget of rewrite.go: the editor notes the passage (the selection,
// or the user's own text above the attribution line) and the Go code opens
// the rewrite on it.
void ComposeHost::sendRewriteTarget() {
    const QPointer<ComposeHost> self(this);
    const auto answer = [self](bool selected, const QString &text) {
        if (self)
            self->assistantAction(QStringLiteral("rewriteTarget"),
                                  {{QStringLiteral("selected"), selected}, {QStringLiteral("text"), text}});
    };
    ComposeEditor *editor = m_session.editor();
    if (!editor) {
        answer(false, QString());
        return;
    }
    editor->rewriteTarget(m_session.attribution(), answer);
}

// apply of write.go and rewrite.go: the editor takes the keyboard (so that
// Ctrl+Z reaches its undo) and the answer as plain text. The row's answer
// (own) takes the place of the user's own text: everything above the
// attribution line when the original is in the editor, the whole editor
// when it is apart (the quoted panel); the rewrite's takes the place of
// the passage noted when it opened, or goes below it.
void ComposeHost::applyAssistant(const QString &text, bool below, bool own) {
    ComposeEditor *editor = m_session.editor();
    if (!editor || m_done)
        return;
    if (!own) {
        editor->focus();
        editor->applyRewrite(text, below);
        return;
    }
    const QString attribution = m_session.hasQuote() ? QString() : m_session.attribution();
    editor->focusStart();
    const QPointer<ComposeHost> self(this);
    const QPointer<ComposeEditor> target(editor);
    editor->rewriteTarget(attribution, [self, target, text](bool, const QString &) {
        if (self && !self->m_done && target)
            target->applyRewrite(text, false);
    });
}

// "Send Mail to Claude?" on this window (AskAssistantConsent): Allow is
// the default answer. A question already open keeps the window: the
// request asks again next time.
void ComposeHost::askConsent(int token, const QString &heading, const QString &body, const QString &allow) {
    if (m_done || m_question != Question::None) {
        if (m_bridge)
            m_bridge->action(QStringLiteral("oneShotConsent"),
                             {{QStringLiteral("token"), token}, {QStringLiteral("allowed"), false}});
        return;
    }
    m_question = Question::Consent;
    m_consentToken = token;
    m_heading = heading;
    m_body = body;
    m_confirm = allow;
    m_cancel = Translator::plain(m_manager->m_wiring.catalog->t(QStringLiteral("_Cancel")));
    m_alt.clear();
    emit questionChanged();
    present();
}

void ComposeHost::answerConsent(bool allowed) {
    const int token = m_consentToken;
    m_consentToken = 0;
    if (m_bridge && token > 0)
        m_bridge->action(QStringLiteral("oneShotConsent"),
                         {{QStringLiteral("token"), token}, {QStringLiteral("allowed"), allowed}});
}

QVariantList ComposeHost::formatKeys() const {
    const Catalog &tr = *m_manager->m_wiring.catalog;
    QVariantList out;
    for (const keytable::Entry &e : keytable::entries()) {
        if (e.section != keytable::Section::Formatting || qstrcmp(e.id, "formatting") == 0
            || !applies(QString::fromLatin1(e.id)))
            continue;
        QString label = Translator::plain(tr.t(QString::fromUtf8(e.text)));
        // "Bold (Ctrl+B)": the key stands before the name here.
        if (const qsizetype paren = label.indexOf(QStringLiteral(" (")); paren > 0 && label.endsWith(QLatin1Char(')')))
            label.truncate(paren);
        out.append(QVariantMap{{QStringLiteral("id"), QString::fromLatin1(e.id)},
                               {QStringLiteral("keys"), QString::fromUtf8(e.hint)},
                               {QStringLiteral("label"), label}});
    }
    return out;
}

QVariantList ComposeHost::fromItems() {
    QVariantList out;
    const QVariantList items = m_session.fromItems();
    for (int i = 0; i < items.size(); ++i) {
        const QVariantMap item = items.at(i).toMap();
        out.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                               {QStringLiteral("label"), item.value(QStringLiteral("full"))},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

QVariantList ComposeHost::attachmentItems() {
    QVariantList out;
    const QAbstractItemModel *model = m_session.attachmentsModel();
    for (int i = 0; i < model->rowCount(); ++i) {
        const QModelIndex x = model->index(i, 0);
        QString label = model->data(x, ComposeAttachmentsModel::NameRole).toString();
        const QString size = model->data(x, ComposeAttachmentsModel::SizeTextRole).toString();
        if (!size.isEmpty())
            label += QStringLiteral("  ·  ") + size;
        out.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

bool ComposeHost::windowActive() const {
    // The Board's pane is in the main window: the application's window
    // has the keyboard.
    if (m_inline)
        return QGuiApplication::focusWindow() != nullptr;
    return m_window && m_window->isActive();
}

QString ComposeHost::clipboardText() const {
    const QClipboard *clipboard = QGuiApplication::clipboard();
    return clipboard ? clipboard->text() : QString();
}

QUrl ComposeHost::attachFolder() const {
    QString folder = m_manager->m_attachFolder;
    if (folder.isEmpty() || !QDir(folder).exists())
        folder = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return QUrl::fromLocalFile(folder);
}

void ComposeHost::attached(const QUrl &folder) {
    if (folder.isLocalFile())
        m_manager->m_attachFolder = folder.toLocalFile();
}

void ComposeHost::pasted(QObject *editor, int id, const QString &text) {
    const QPointer<QObject> view = editor;
    // Answered once, whatever comes: an empty answer pastes the text as
    // it was typed.
    const auto answer = [view, id](const QString &html) {
        if (view)
            QMetaObject::invokeMethod(view, "answerPaste", Q_ARG(int, id), Q_ARG(QString, html));
    };
    RpcClient *client = m_manager->m_wiring.client;
    if (!client || m_done) {
        answer(QString());
        return;
    }
    client->call(
        this, QString::fromLatin1(method::DraftMarkdown), draftMarkdownParams(text),
        [answer](const CallResult &r) {
            DraftMarkdownResult res;
            if (r.ok && DraftMarkdownResult::fromJson(r.result, &res) && res.markdown)
                answer(res.html);
            else
                answer(QString());
        },
        MarkdownTimeoutMs);
}

namespace {

// The picture the clipboard holds, as a file: its own bytes when it is in
// a type the editor shows, else encoded as PNG. Empty data when it holds
// none.
struct ClipboardPicture {
    QByteArray data;
    QString extension;
};

ClipboardPicture clipboardPicture() {
    const QClipboard *clipboard = QGuiApplication::clipboard();
    const QMimeData *mime = clipboard ? clipboard->mimeData() : nullptr;
    if (!mime)
        return {};
    static const std::pair<const char *, const char *> types[] = {
        {"image/png", "png"}, {"image/jpeg", "jpg"}, {"image/gif", "gif"}, {"image/webp", "webp"}};
    for (const auto &[type, extension] : types) {
        const QString t = QString::fromLatin1(type);
        if (mime->hasFormat(t)) {
            const QByteArray data = mime->data(t);
            if (!data.isEmpty())
                return {data, QString::fromLatin1(extension)};
        }
    }
    if (!mime->hasImage())
        return {};
    const QImage image = qvariant_cast<QImage>(mime->imageData());
    QByteArray data;
    QBuffer buffer(&data);
    if (image.isNull() || !buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return {};
    return {data, QStringLiteral("png")};
}

} // namespace

void ComposeHost::pastedImage() {
    if (m_done || !m_manager->m_wiring.pasteDirectory)
        return;
    const ClipboardPicture picture = clipboardPicture();
    if (picture.data.isEmpty())
        return;
    const QString name = QStringLiteral("picture-%1.%2")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")), picture.extension);
    QString error;
    const QString path = reading::writeOpenFile(m_manager->m_wiring.pasteDirectory(), name, picture.data, &error);
    if (path.isEmpty()) {
        qWarning("malachi.compose: a pasted picture was not written: %s", qPrintable(error));
        return;
    }
    m_session.insertImage(QUrl::fromLocalFile(path));
}

// --- the windows ------------------------------------------------------------------

ComposeManager::ComposeManager(const Wiring &wiring, QObject *parent) : QObject(parent), m_wiring(wiring) {}

ComposeManager::~ComposeManager() {
    shutdown();
}

void ComposeManager::open(const ComposeParams &params) {
    // The draft is being edited: its window comes forward (FindDraft).
    if (params.kind == ComposeKind::Edit && (params.draft || !params.draftId.isEmpty())) {
        Draft named;
        if (params.draft) {
            named = *params.draft;
        } else {
            // A draft named only by its id (a draft card of a conversation).
            named.id = params.draftId;
            named.accountId = params.accountId;
        }
        for (ComposeHost *host : std::as_const(m_hosts)) {
            if (host->m_session.editsDraft(named)) {
                host->present();
                m_wiring.actions->composeOpened(params.requestId);
                return;
            }
        }
    }
    if (!m_engine || (!m_wiring.editors && !webview::lockdownInForce())) {
        // No window, or no editor that is locked: nothing is written.
        m_wiring.actions->composeAbandoned(params.requestId);
        // Omarchy catalog (omarchy/po)
        m_wiring.toast(m_wiring.catalog->t(QStringLiteral("The compose window could not be opened")));
        return;
    }
    auto *host = new ComposeHost(this, ++m_serial);
    host->m_requestId = params.requestId;
    host->m_wholeDraft = params.kind == ComposeKind::Edit;
    m_hosts.append(host);
    emit countChanged();
    // Answers through the session's signals, at once or once the daemon
    // answered (a reply is the daemon's to prepare).
    host->m_session.open(params);
}

ComposeHost *ComposeManager::makeInline(QObject *parent) {
    auto *host = new ComposeHost(this, ++m_serial, true, parent);
    m_inline.removeIf([](const QPointer<ComposeHost> &h) { return h.isNull(); });
    m_inline.append(host);
    return host;
}

bool ComposeManager::raiseDraft(const Draft &draft) {
    for (ComposeHost *host : std::as_const(m_hosts)) {
        if (host->m_session.editsDraft(draft)) {
            host->present();
            return true;
        }
    }
    return false;
}

void ComposeManager::accountsChanged() {
    if (!m_wiring.accounts)
        return;
    const QList<Account> accounts = m_wiring.accounts();
    for (ComposeHost *host : std::as_const(m_hosts))
        host->m_session.setAccounts(accounts);
    m_inline.removeIf([](const QPointer<ComposeHost> &h) { return h.isNull(); });
    for (const QPointer<ComposeHost> &host : std::as_const(m_inline))
        host->m_session.setAccounts(accounts);
}

bool ComposeManager::closeAll() {
    bool all = true;
    const QList<ComposeHost *> hosts = m_hosts; // closing removes
    for (ComposeHost *host : hosts) {
        if (host->closing())
            continue;
        all = false;
        host->present();
    }
    return all;
}

void ComposeManager::shutdown() {
    const QList<ComposeHost *> hosts = m_hosts;
    m_hosts.clear();
    for (ComposeHost *host : hosts) {
        host->m_done = true;
        delete host;
    }
    if (!hosts.isEmpty())
        emit countChanged();
}

void ComposeManager::remove(ComposeHost *host) {
    if (m_hosts.removeOne(host))
        emit countChanged();
}
