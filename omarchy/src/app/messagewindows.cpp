// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/messagewindows.h"

#include "app/assistantbridge.h"
#include "app/keytable.h"
#include "app/translator.h"
#include "app/webgate.h"

#include "core/actionrules.h"
#include "core/attachmentrules.h"
#include "core/htmllinks.h"
#include "core/jiratexts.h"
#include "core/messagewindow.h"
#include "core/readerformat.h"
#include "core/readerrules.h"
#include "core/withdownload.h"

#include <QPointer>
#include <QQuickWindow>

using namespace malachi;

// --- LinkQuestion ---------------------------------------------------------------------

bool LinkQuestion::ask(const QString &address, const QString &heading_, const QString &body_, const QString &cancel_,
                       const QString &confirm_) {
    const QString encoded = htmlview::encodedLink(address);
    if (encoded.isEmpty())
        return false;
    open = true;
    host = htmlview::linkHost(encoded);
    uri = encoded;
    heading = heading_;
    body = body_;
    cancel = Translator::plain(cancel_);
    confirm = Translator::plain(confirm_);
    return true;
}

// --- MessageWindowHost ---------------------------------------------------------------

MessageWindowHost::MessageWindowHost(MessageWindows *windows, const MessageSummary &summary)
    : WindowHost(windows->m_wiring.catalog, windows), m_windows(windows), m_summary(summary),
      m_reader(new ReaderController(windows->m_wiring.client)) {
    const MessageWindows::Wiring &w = windows->m_wiring;
    setEngine(windows->m_engine);
    m_reader->setCatalog(*w.catalog);
    if (w.settings)
        m_reader->setMarkReadDelay(w.settings->markReadDelay());
    if (w.openDirectory)
        m_reader->setOpenDirectory(w.openDirectory());
    if (w.preview)
        m_reader->setPreviewer(w.preview);
    m_openSize = w.settings ? messagewindow::openSize(*w.settings, w.available ? w.available() : QSize())
                            : QSize(1000, 780);

    connect(m_reader.get(), &ReaderController::toast, this, &MessageWindowHost::showToast);
    // A message shown for the delay counts as read, as in the pane.
    connect(m_reader.get(), &ReaderController::markReadRequested, this,
            [this](const QString &, const QStringList &ids) { m_windows->m_wiring.actions->setSeen(ids, true); });
    connect(m_reader.get(), &ReaderController::openFileRequested, this, [this](const QString &path) {
        if (!m_windows->m_wiring.open || !m_windows->m_wiring.open(QUrl::fromLocalFile(path)))
            showToast(m_catalog->t(QStringLiteral("The attachment could not be opened")));
    });
    // Nothing of a message opens a browser by itself: every link is asked
    // about first, on this window (as in the main window).
    connect(m_reader.get(), &ReaderController::openUrlRequested, this, [this](const QString &uri) {
        if (m_linkConfirmed) {
            if (!m_windows->m_wiring.open || !m_windows->m_wiring.open(QUrl(uri)))
                showToast(m_catalog->t(QStringLiteral("The link could not be opened: %s"), {uri}));
            return;
        }
        askLink(uri, m_catalog->t(QStringLiteral("Open This Link?")), QString(), m_catalog->t(QStringLiteral("_Cancel")),
                m_catalog->t(QStringLiteral("_Open Link")));
    });
    connect(m_reader.get(), &ReaderController::linkQuestion, this, &MessageWindowHost::askLink);
    // An attachment's "Ask the Assistant…": the part written, then handed
    // over.
    connect(m_reader.get(), &ReaderController::askFileRequested, this, [this](const QString &path) {
        if (AssistantBridge *a = m_windows->m_wiring.assistant ? m_windows->m_wiring.assistant() : nullptr)
            a->action(QStringLiteral("askFile"), {{QStringLiteral("path"), path}});
    });
    connect(m_reader.get(), &ReaderController::composeRequested, w.actions, &ActionsController::openMailto);
    // The flags of the message follow the list's.
    connect(w.list, &ListController::itemsChanged, this, &MessageWindowHost::actionsChanged);
    connect(w.list, &ListController::stateChanged, this, &MessageWindowHost::actionsChanged);
    connect(m_reader.get(), &ReaderController::changed, this, &MessageWindowHost::actionsChanged);
    connect(w.actions, &ActionsController::questionChanged, this, [this] {
        if (m_actionAsked && !m_windows->m_wiring.actions->questionOpen())
            m_actionAsked = false;
        emit questionChanged();
    });
    if (w.issues) {
        m_issueCard = std::make_unique<IssueCardView>(w.issues, m_reader.get());
        // The Change Status of the actions follows the account and the issue.
        connect(m_issueCard.get(), &IssueCardView::changed, this, &MessageWindowHost::actionsChanged);
    }
    m_reader->show(summary, true);
}

// The card goes before the reader it watches.
MessageWindowHost::~MessageWindowHost() {
    m_issueCard.reset();
}

QObject *MessageWindowHost::issuesObject() const {
    return m_windows->m_wiring.issues;
}

bool MessageWindowHost::openTransitions() {
    IssueCards *issues = m_windows->m_wiring.issues;
    if (!issues || !m_issueCard || m_issueCard->card().value(QStringLiteral("busy")).toBool())
        return false;
    return issues->openMenu(m_issueCard->subject());
}

void MessageWindowHost::openIssue() {
    if (!m_issueCard)
        return;
    const QString url = m_issueCard->openUrl();
    if (url.isEmpty())
        return;
    askLink(url, m_issueCard->card().value(QStringLiteral("openTooltip")).toString(), QString(),
            m_catalog->t(QStringLiteral("_Cancel")), m_catalog->t(QStringLiteral("_Open Link")));
}

bool MessageWindowHost::open() {
    if (!makeWindow("MessageWindow.qml", "host"))
        return false;
    m_window->setObjectName(QStringLiteral("messageWindow"));
    return true;
}

int MessageWindowHost::minimumWidth() const {
    return Settings::MessageWindowMinWidth;
}

int MessageWindowHost::minimumHeight() const {
    return Settings::MessageWindowMinHeight;
}

QString MessageWindowHost::prefix() const {
    return m_summary.accountId + QLatin1Char('/') + m_summary.id + QLatin1Char('/');
}

void MessageWindowHost::retranslate() {
    m_reader->setCatalog(*m_catalog);
    emit actionsChanged();
}

void MessageWindowHost::refresh() {
    emit actionsChanged();
}

namespace {

// The message as the list knows it now (its flags follow), else as it was
// opened.
MessageSummary current(const ListController *list, const MessageSummary &opened) {
    const std::optional<MessageSummary> s = list->summary(opened.id);
    return s && s->accountId == opened.accountId ? *s : opened;
}

} // namespace

bool MessageWindowHost::flagged() const {
    return hasFlag(current(m_windows->m_wiring.list, m_summary).flags, flag::Flagged);
}

// message_window.blp: the card of actions under the message (Archive,
// Trash, Forward, Reply All, Reply), with the star and Mark as Unread of
// the window's menu; each only as the message's account allows it
// (action_rules.go).
QVariantList MessageWindowHost::actionKeys() const {
    const ListController *list = m_windows->m_wiring.list;
    ListRow row;
    row.message = current(list, m_summary);
    const ActionState s = messageActionState(list->state(), row, true);
    QVariantList out;
    const auto add = [&out](const char *id, const QString &label) {
        out.append(QVariantMap{{QStringLiteral("keys"), keytable::hint(id)},
                               {QStringLiteral("id"), QString::fromLatin1(id)},
                               {QStringLiteral("label"), Translator::plain(label)}});
    };
    if (s.reply)
        add("msgReply", jira::replyLabel(s.comment, *m_catalog));
    if (s.replyAll)
        add("msgReplyAll", m_catalog->t(QStringLiteral("Reply All")));
    if (s.forward)
        add("msgForward", m_catalog->t(QStringLiteral("Forward")));
    if (s.archive)
        add("msgArchive", m_catalog->t(QStringLiteral("Archive")));
    if (s.trash)
        add("msgTrash", m_catalog->t(QStringLiteral("Move to Trash")));
    if (s.toggleFlag) {
        add("msgStar", s.flagged ? m_catalog->t(QStringLiteral("Unstar")) : m_catalog->t(QStringLiteral("Star")));
        // As an icon the star shows the message's: full while it has one.
        if (!s.flagged) {
            QVariantMap last = out.last().toMap();
            last.insert(QStringLiteral("icon"), QStringLiteral("unstarred"));
            out.last() = last;
        }
    }
    if (s.markUnread)
        add("msgUnread", m_catalog->t(QStringLiteral("Mark as _Unread")));
    // message_window.go change-status: on an issue whose status the
    // account changes.
    if (s.changeStatus && m_issueCard && m_issueCard->card().value(QStringLiteral("menu")).toBool())
        add("msgChangeStatus", jira::changeStatusLabel(*m_catalog));
    // Print… (message_window.go msg.print; GTK's More Actions, which this
    // window has none of): always.
    if (m_windows->m_wiring.print)
        add("msgPrint", m_catalog->t(QStringLiteral("Print")));
    return out;
}

void MessageWindowHost::run(const QString &id) {
    ActionsController *actions = m_windows->m_wiring.actions;
    const ListController *list = m_windows->m_wiring.list;
    ListRow row;
    row.message = current(list, m_summary);
    const ActionState s = messageActionState(list->state(), row, true);
    const QString msg = m_summary.id;
    if (id == QLatin1String("msgReply") && s.reply) {
        actions->openCompose(ComposeKind::Reply, msg);
    } else if (id == QLatin1String("msgReplyAll") && s.replyAll) {
        actions->openCompose(ComposeKind::ReplyAll, msg);
    } else if (id == QLatin1String("msgForward") && s.forward) {
        actions->openCompose(ComposeKind::Forward, msg);
    } else if (id == QLatin1String("msgArchive") && s.archive) {
        // The message leaves its folder: its window goes with it
        // (message_window.go archive).
        actions->archiveIds({msg});
        close();
    } else if (id == QLatin1String("msgTrash") && s.trash) {
        actions->trashIds({msg}, row.message.subject);
        if (actions->questionOpen()) {
            // Move to Trash? asks first: on this window, whose yes closes it.
            m_actionAsked = true;
            emit questionChanged();
            return;
        }
        close();
    } else if (id == QLatin1String("msgStar") && s.toggleFlag) {
        actions->setFlagged({msg}, !s.flagged);
    } else if (id == QLatin1String("msgUnread") && s.markUnread) {
        actions->setSeen({msg}, false);
    } else if (id == QLatin1String("msgPrint") && m_windows->m_wiring.print) {
        // The message as the list knows it now; a failure is this
        // window's toast.
        QPointer<MessageWindowHost> self(this);
        m_windows->m_wiring.print(row.message, [self](const QString &text) {
            if (self)
                self->showToast(text);
        });
    }
}

QVariantMap MessageWindowHost::assistantMenu() const {
    AssistantBridge *a = m_windows->m_wiring.assistant ? m_windows->m_wiring.assistant() : nullptr;
    if (!a)
        return {};
    const MessageSummary s = current(m_windows->m_wiring.list, m_summary);
    return a->menu({{QStringLiteral("count"), 1},
                    {QStringLiteral("messages"), !m_windows->m_wiring.list->state().inOutbox(s)}});
}

// askAssistantAbout: a message action on the window's message (never one
// of the Outbox); the other rows as they are.
void MessageWindowHost::runAssistant(const QString &item) {
    AssistantBridge *a = m_windows->m_wiring.assistant ? m_windows->m_wiring.assistant() : nullptr;
    if (!a)
        return;
    QVariantMap args{{QStringLiteral("item"), item}};
    if (item.startsWith(QLatin1String("act:"))) {
        const MessageSummary s = current(m_windows->m_wiring.list, m_summary);
        if (m_windows->m_wiring.list->state().inOutbox(s))
            return;
        args.insert(QStringLiteral("account"), s.accountId);
        args.insert(QStringLiteral("ids"), QStringList{s.id});
        args.insert(QStringLiteral("count"), 1);
        // With In App the main window comes forward and the panel runs it
        // on this message (runAbout).
        args.insert(QStringLiteral("subject"), s.subject);
        args.insert(QStringLiteral("thread"), s.threadId);
    } else if (item == QLatin1String("unread")) {
        return;
    }
    a->action(QStringLiteral("pick"), args);
}

void MessageWindowHost::viewAttachedMessage(const QString &handle) {
    const QPointer<MessageWindowHost> self(this);
    m_windows->viewAttached(m_reader.get(), handle, [self](const QString &text) {
        if (self)
            self->showToast(text);
    });
}

void MessageWindowHost::askAssistantAttachment(const QString &handle) {
    AssistantBridge *a = m_windows->m_wiring.assistant ? m_windows->m_wiring.assistant() : nullptr;
    if (!a)
        return;
    if (!a->action(QStringLiteral("askAttachment"), m_reader->askRef(handle)))
        m_reader->askHandle(handle);
}

bool MessageWindowHost::canAskAssistant(const QString &handle) {
    AssistantBridge *a = m_windows->m_wiring.assistant ? m_windows->m_wiring.assistant() : nullptr;
    return a && a->canAskFile(m_reader->askRef(handle).value(QStringLiteral("contentType")).toString());
}

QVariantList MessageWindowHost::helpSections() const {
    QVariantList keys;
    for (const keytable::Entry &e : keytable::entries()) {
        if (e.section != keytable::Section::Message || !e.inSheet)
            continue;
        QString action;
        switch (e.label) {
        case keytable::Label::Msgid:
            action = Translator::plain(m_catalog->t(QString::fromUtf8(e.text)));
            break;
        case keytable::Label::LoadImages:
            action = Translator::plain(m_reader->loadImagesLabel());
            break;
        case keytable::Label::TrustSender:
            action = Translator::plain(m_reader->trustSenderLabel());
            break;
        case keytable::Label::DownloadPictures:
            action = Translator::plain(m_reader->downloadPicturesLabel());
            break;
        default:
            action = QString::fromUtf8(e.text);
            break;
        }
        keys.append(QVariantMap{{QStringLiteral("keys"), QString::fromUtf8(e.shown)}, {QStringLiteral("action"), action}});
    }
    return {QVariantMap{{QStringLiteral("title"), m_catalog->t(QStringLiteral("Message"))}, {QStringLiteral("keys"), keys}}};
}

// --- the question -----------------------------------------------------------------

void MessageWindowHost::askLink(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
                                const QString &open) {
    if (m_link.ask(uri, heading, body, cancel, open))
        emit questionChanged();
}

bool MessageWindowHost::questionOpen() const {
    return m_link.open || (m_actionAsked && m_windows->m_wiring.actions->questionOpen());
}

QString MessageWindowHost::questionHeading() const {
    return m_link.open ? m_link.heading : questionOpen() ? m_windows->m_wiring.actions->questionHeading() : QString();
}

QString MessageWindowHost::questionBody() const {
    return m_link.open ? m_link.body : questionOpen() ? m_windows->m_wiring.actions->questionBody() : QString();
}

QString MessageWindowHost::questionAddress() const {
    return m_link.open ? m_link.uri : QString();
}

QString MessageWindowHost::questionHost() const {
    return m_link.open ? m_link.host : QString();
}

QString MessageWindowHost::questionConfirm() const {
    return m_link.open ? m_link.confirm : m_windows->m_wiring.actions->questionConfirmText();
}

QString MessageWindowHost::questionCancel() const {
    return m_link.open ? m_link.cancel : Translator::plain(m_catalog->t(QStringLiteral("_Cancel")));
}

QString MessageWindowHost::questionConfirmKey() const {
    return keytable::hint("msgQuestionConfirm");
}

void MessageWindowHost::confirmQuestion() {
    if (m_link.open) {
        const QString uri = m_link.uri;
        m_link.open = false;
        emit questionChanged();
        m_linkConfirmed = true;
        m_reader->confirmLink(uri);
        m_linkConfirmed = false;
        return;
    }
    if (!questionOpen())
        return;
    m_actionAsked = false;
    m_windows->m_wiring.actions->confirm();
    close();
}

void MessageWindowHost::cancelQuestion() {
    if (m_link.open) {
        m_link.open = false;
        emit questionChanged();
        return;
    }
    if (!questionOpen())
        return;
    m_actionAsked = false;
    m_windows->m_wiring.actions->cancel();
    emit questionChanged();
}

// --- the window -------------------------------------------------------------------

void MessageWindowHost::resized(int width, int height, bool normal) {
    if (m_windows->m_wiring.settings)
        messagewindow::remember(*m_windows->m_wiring.settings, QSize(width, height), normal);
}

void MessageWindowHost::closed(int width, int height, bool normal) {
    resized(width, height, normal);
    if (m_actionAsked && m_windows->m_wiring.actions->questionOpen())
        m_windows->m_wiring.actions->cancel();
    m_actionAsked = false;
    m_windows->remove(this);
}

void MessageWindowHost::close() {
    if (m_window)
        m_window->close(); // the window's onClosing tells closed()
    else
        m_windows->remove(this);
}

void MessageWindowHost::retire() {
    dismissToast();
    QQuickWindow *window = m_window;
    m_window.clear();
    m_windows->retireWindow(window, this);
}

// --- AttachedMessageHost ----------------------------------------------------------

// embedded.go newEmbeddedWindow: like the other windows it only displays
// what it is given (plain text, and the sanitiser's output in the locked
// view).
AttachedMessageHost::AttachedMessageHost(MessageWindows *windows, const MessageSummary &containing,
                                         const Attachment &part, const MessageEmbedded &res)
    : WindowHost(windows->m_wiring.catalog, windows), m_windows(windows), m_containing(containing),
      m_openedPart(part.partId), m_reader(new ReaderController(windows->m_wiring.client)) {
    const MessageWindows::Wiring &w = windows->m_wiring;
    setEngine(windows->m_engine);
    m_reader->setCatalog(*w.catalog);
    connect(m_reader.get(), &ReaderController::toast, this, &AttachedMessageHost::showToast);
    // Every link is asked about first, on this window (as in a message
    // window).
    connect(m_reader.get(), &ReaderController::openUrlRequested, this, [this](const QString &uri) {
        if (m_linkConfirmed) {
            if (!m_windows->m_wiring.open || !m_windows->m_wiring.open(QUrl(uri)))
                showToast(m_catalog->t(QStringLiteral("The link could not be opened: %s"), {uri}));
            return;
        }
        askLink(uri, m_catalog->t(QStringLiteral("Open This Link?")), QString(), m_catalog->t(QStringLiteral("_Cancel")),
                m_catalog->t(QStringLiteral("_Open Link")));
    });
    connect(m_reader.get(), &ReaderController::linkQuestion, this, &AttachedMessageHost::askLink);
    if (w.actions)
        connect(m_reader.get(), &ReaderController::composeRequested, w.actions, &ActionsController::openMailto);
    m_reader->showEmbedded(containing, part, res);
}

AttachedMessageHost::~AttachedMessageHost() = default;

bool AttachedMessageHost::open() {
    if (!makeWindow("AttachedMessageWindow.qml", "host"))
        return false;
    m_window->setObjectName(QStringLiteral("attachedMessageWindow"));
    return true;
}

// embedded.go show: "Attached to “%s”" with the containing message's
// subject.
QString AttachedMessageHost::subtitle() const {
    return reading::attachedToText(reading::subjectText(m_containing.subject, *m_catalog), *m_catalog);
}

int AttachedMessageHost::openWidth() const {
    return messagewindow::AttachedWidth;
}

int AttachedMessageHost::openHeight() const {
    return messagewindow::AttachedHeight;
}

int AttachedMessageHost::minimumWidth() const {
    return messagewindow::AttachedMinWidth;
}

int AttachedMessageHost::minimumHeight() const {
    return messagewindow::AttachedMinHeight;
}

void AttachedMessageHost::retranslate() {
    m_reader->setCatalog(*m_catalog);
    emit subtitleChanged();
}

void AttachedMessageHost::askLink(const QString &uri, const QString &heading, const QString &body,
                                  const QString &cancel, const QString &open) {
    if (m_link.ask(uri, heading, body, cancel, open))
        emit questionChanged();
}

QString AttachedMessageHost::questionCancel() const {
    return m_link.open ? m_link.cancel : Translator::plain(m_catalog->t(QStringLiteral("_Cancel")));
}

QString AttachedMessageHost::questionConfirmKey() const {
    return keytable::hint("msgQuestionConfirm");
}

void AttachedMessageHost::confirmQuestion() {
    if (!m_link.open)
        return;
    const QString uri = m_link.uri;
    m_link.open = false;
    emit questionChanged();
    m_linkConfirmed = true;
    m_reader->confirmLink(uri);
    m_linkConfirmed = false;
}

void AttachedMessageHost::cancelQuestion() {
    if (!m_link.open)
        return;
    m_link.open = false;
    emit questionChanged();
}

void AttachedMessageHost::closed() {
    m_link.open = false;
    m_windows->remove(this);
}

void AttachedMessageHost::close() {
    if (m_window)
        m_window->close(); // the window's onClosing tells closed()
    else
        m_windows->remove(this);
}

void AttachedMessageHost::retire() {
    dismissToast();
    QQuickWindow *window = m_window;
    m_window.clear();
    m_windows->retireWindow(window, this);
}

// --- MessageWindows -------------------------------------------------------------------

MessageWindows::MessageWindows(const Wiring &wiring, QObject *parent) : QObject(parent), m_wiring(wiring) {
    connect(m_wiring.actions, &ActionsController::messageWindowRequested, this, &MessageWindows::open);
    connect(m_wiring.actions, &ActionsController::messagesLeaving, this, &MessageWindows::closeMessages);
}

MessageWindows::~MessageWindows() {
    shutdown();
}

MessageWindowHost *MessageWindows::hostOf(const QString &accountId, const QString &messageId) const {
    for (MessageWindowHost *h : m_hosts) {
        if (h->summary().accountId == accountId && h->summary().id == messageId)
            return h;
    }
    return nullptr;
}

void MessageWindows::open(const QString &messageId) {
    const std::optional<MessageSummary> s = m_wiring.list->summary(messageId);
    if (!s)
        return;
    if (MessageWindowHost *h = hostOf(s->accountId, s->id)) {
        h->raise();
        return;
    }
    auto *host = new MessageWindowHost(this, *s);
    m_hosts.append(host);
    if (!host->open()) {
        m_hosts.removeOne(host);
        delete host;
        if (m_wiring.toast)
            // Omarchy catalog (omarchy/po)
            m_wiring.toast(m_wiring.catalog->t(QStringLiteral("The message window could not be opened")));
        return;
    }
    emit countChanged();
}

void MessageWindows::remove(MessageWindowHost *host) {
    if (!m_hosts.removeOne(host))
        return;
    host->retire();
    emit countChanged();
}

void MessageWindows::remove(AttachedMessageHost *host) {
    if (!m_attached.removeOne(host))
        return;
    host->retire();
    emit attachedCountChanged();
}

void MessageWindows::retireWindow(QQuickWindow *window, QObject *host) {
    WebGate *gate = m_wiring.gate;
    if (window) {
        window->hide();
        // The window's views ask the gate to let them go (HtmlBody.release).
        QMetaObject::invokeMethod(window, "releaseViews");
    }
    if (!gate) {
        if (window)
            window->deleteLater();
        host->deleteLater();
        return;
    }
    // The window after its views, the host (its reader, which the
    // window's bindings read) after the window.
    gate->retire(window);
    gate->retire(host);
}

AttachedMessageHost *MessageWindows::attachedOf(const QString &accountId, const QString &messageId,
                                                const QString &part) const {
    for (AttachedMessageHost *h : m_attached) {
        if (h->containing().accountId == accountId && h->containing().id == messageId
            && (h->partId() == part || h->openedPart() == part))
            return h;
    }
    return nullptr;
}

void MessageWindows::viewAttached(ReaderController *reader, const QString &handle,
                                  const std::function<void(const QString &)> &toast) {
    ReaderController::PartRef ref;
    if (!reader || !reader->partRef(handle, &ref) || !reading::attachedMessage(ref.attachment))
        return;
    if (AttachedMessageHost *h = attachedOf(ref.account, ref.message, ref.attachment.partId)) {
        h->raise();
        return;
    }
    MessageSummary containing;
    containing.accountId = ref.account;
    containing.id = ref.message;
    containing.subject = ref.subject;
    containing.threadId = ref.thread;
    const QPointer<MessageWindows> self(this);
    reader->fetchEmbedded(ref, QString(), [self, containing, ref, toast](const MessageEmbedded &res,
                                                                       const CallError &error) {
        if (!self)
            return;
        const Catalog &catalog = *self->m_wiring.catalog;
        if (reading::failed(error)) {
            if (toast)
                toast(reading::rpcErrorText(catalog.t(QStringLiteral("Opening the attached message")), error, catalog));
            return;
        }
        // The part the daemon rendered: after a download its number may
        // have changed (partAfterDownload).
        const QString part = res.partId.isEmpty() ? ref.attachment.partId : res.partId;
        for (const QString &p : {ref.attachment.partId, part}) {
            if (AttachedMessageHost *h = self->attachedOf(containing.accountId, containing.id, p)) {
                h->raise(); // a second click overtook the first
                return;
            }
        }
        auto *host = new AttachedMessageHost(self.data(), containing, ref.attachment, res);
        self->m_attached.append(host);
        if (!host->open()) {
            self->m_attached.removeOne(host);
            delete host;
            if (toast)
                // Omarchy catalog (omarchy/po)
                toast(catalog.t(QStringLiteral("The message window could not be opened")));
            return;
        }
        emit self->attachedCountChanged();
    });
}

// message_view.go closeMessageWindow and embedded.go closeEmbeddedWindows.
void MessageWindows::closeMessages(const QString &accountId, const QStringList &messageIds) {
    for (const QString &id : messageIds) {
        if (MessageWindowHost *h = hostOf(accountId, id))
            h->close();
        const QList<AttachedMessageHost *> attached = m_attached;
        for (AttachedMessageHost *h : attached) {
            if (h->containing().accountId == accountId && h->containing().id == id)
                h->close();
        }
    }
}

void MessageWindows::retranslate() {
    for (MessageWindowHost *h : std::as_const(m_hosts))
        h->retranslate();
    for (AttachedMessageHost *h : std::as_const(m_attached))
        h->retranslate();
}

void MessageWindows::shutdown() {
    const QList<MessageWindowHost *> hosts = m_hosts;
    m_hosts.clear();
    for (MessageWindowHost *h : hosts)
        h->retire();
    if (!hosts.isEmpty())
        emit countChanged();
    const QList<AttachedMessageHost *> attached = m_attached;
    m_attached.clear();
    for (AttachedMessageHost *h : attached)
        h->retire();
    if (!attached.isEmpty())
        emit attachedCountChanged();
}
