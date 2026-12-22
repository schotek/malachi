// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/mailapp.h"

#include "app/accountwindows.h"
#include "app/assistantbridge.h"
#include "app/boardbridge.h"
#include "app/boardreplies.h"
#include "app/bulkbridge.h"
#include "app/calendarbridge.h"
#include "app/composemanager.h"
#include "app/contactsbridge.h"
#include "app/conversationpane.h"
#include "app/messagewindows.h"
#include "app/rulesbridge.h"
#include "app/storagebridge.h"
#include "app/syncbridge.h"
#include "app/signaturebridge.h"
#include "app/keytable.h"

#include "app/translator.h"
#include "core/connection.h"
#include "core/apimethods.h"
#include "core/htmllinks.h"
#include "core/jiratexts.h"
#include "core/messagewindow.h"
#include "core/listrows.h"
#include "core/outbox.h"
#include "core/pendingdraft.h"
#include "core/attachmentfiles.h"
#include "core/syncstatus.h"
#include "core/unified.h"
#include "webview/lockedweb.h"
#include "webview/partresolver.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QStandardPaths>

#include <algorithm>

using namespace malachi;

namespace {

// How long a plain toast stays (Adw.Toast's default).
constexpr int ToastSeconds = 5;

// The menu items this build acts on. Printing, the assistant and
// eWay-CRM are not there yet, and a menu lists only what works. "open"
// (Open in New Window, Edit for a draft) opens a message window; the mail
// rules' items come from the Go archive (rulesbridge.h).
bool worksHere(const QString &id) {
    static const QStringList ids{
        QStringLiteral("markRead"), QStringLiteral("markUnread"), QStringLiteral("toggleFlag"),
        QStringLiteral("archive"),  QStringLiteral("moveTo"),     QStringLiteral("junk"),
        QStringLiteral("trash"),    QStringLiteral("checkMail"),  QStringLiteral("markAllRead"),
        QStringLiteral("empty"),    QStringLiteral("favourite"),  QStringLiteral("fold"),
        QStringLiteral("reply"),    QStringLiteral("replyAll"),   QStringLiteral("forward"),
        QStringLiteral("open"),     QStringLiteral("changeStatus"), QStringLiteral("createRule"),
        QStringLiteral("applyRules"), QStringLiteral("print"), QStringLiteral("createTask"),
    };
    return ids.contains(id);
}

// The groups of a menu of the core as one list for the picker: {id, label,
// enabled, section}; `section` is true on the first item of a group after
// the first, where a menu draws a line.
QVariantList flat(const QVariantList &groups) {
    QVariantList out;
    for (const QVariant &group : groups) {
        bool first = true;
        const QVariantList items = group.toList();
        for (const QVariant &v : items) {
            QVariantMap item = v.toMap();
            if (!worksHere(item.value(QStringLiteral("id")).toString()))
                continue;
            item.insert(QStringLiteral("label"), Translator::plain(item.value(QStringLiteral("label")).toString()));
            item.insert(QStringLiteral("section"), first && !out.isEmpty());
            first = false;
            out.append(item);
        }
    }
    return out;
}

// Where the processes of this client write attachments for opening:
// beside the GTK client's directory (<runtime>/malachi/open), under a
// parent of their own, so that neither client clears the other's files.
// Every process has a run directory of its own in it (core OpenRun).
QString openParent() {
    QString base = reading::openDir();
    const QString tail = QStringLiteral("/malachi/open");
    if (base.endsWith(tail))
        base.chop(tail.size());
    return QDir::cleanPath(base + QStringLiteral("/malachi-omarchy"));
}

} // namespace

// The pictures of a message's HTML (malachi-cid:), asked of the daemon
// through whoever shows the message: the reading pane's reader, a message
// window's, or the conversation (its cards and bubbles). Each answers only
// for a message it shows.
class MailApp::Pictures : public webview::PartResolver {
public:
    explicit Pictures(MailApp *app) : m_app(app) {}

    void resolve(const QUrl &url, Reply reply, Fail fail) override {
        if (!m_app) {
            fail();
            return;
        }
        const QString address = url.toString(QUrl::FullyEncoded);
        htmlview::PartReference ref;
        if (!htmlview::resolveCidUrl(address, &ref)) {
            fail();
            return;
        }
        const auto readerDone = [reply, fail](bool ok, const QString &contentType, const QByteArray &data, const QString &) {
            if (ok)
                reply(data, contentType.toUtf8());
            else
                fail();
        };
        ReaderController *main = m_app->m_reader.get();
        if (main->accountId() == ref.accountId && main->messageId() == ref.messageId) {
            main->fetchPicture(address, readerDone);
            return;
        }
        if (m_app->m_windows) {
            if (MessageWindowHost *h = m_app->m_windows->hostOf(ref.accountId, ref.messageId)) {
                h->reader()->fetchPicture(address, readerDone);
                return;
            }
        }
        if (m_app->m_conv && m_app->m_conv->showsMessage(ref.accountId, ref.messageId)) {
            m_app->m_conv->fetchPicture(address, [reply, fail](bool ok, const QString &type, const QByteArray &data) {
                if (ok)
                    reply(data, type.toUtf8());
                else
                    fail();
            });
            return;
        }
        fail();
    }

private:
    QPointer<MailApp> m_app;
};

MailApp::MailApp(Connection *connection, Translator *translator, const Options &options, QObject *parent)
    : QObject(parent), m_connection(connection), m_translator(translator), m_options(options),
      m_settings(options.configDirectory.isEmpty() ? Settings::configDir() : options.configDirectory),
      m_mailbox(&m_sidebar), m_list(&m_settings), m_messages(&m_list), m_actions(&m_list),
      m_reader(new ReaderController(connection->client())), m_quick(&m_list, &m_actions) {
    m_catalog = translator->catalog();
    m_list.setCatalog(&m_catalog);
    m_waiting.setCatalog(&m_catalog);
    m_reader->setCatalog(m_catalog);
    if (m_options.clock)
        m_list.setClock(m_options.clock);
    m_messages.setLocale(Translator::formatLocale(translator->language()));
    connect(translator, &Translator::changed, this, &MailApp::retranslate);

    // --- the sidebar and the folders
    m_mailbox.setSettings(&m_settings);
    m_mailbox.attach(connection);
    // The sidebar hears of new mail before the list does (it is attached
    // first), so a message the list holds was told of before.
    m_mailbox.setKnownMessage([this](const FolderKey &folder, const QString &id) {
        return m_list.state().listCovers(folder) && m_list.state().message(id).has_value();
    });
    connect(&m_mailbox, &Mailbox::rebuilt, this, &MailApp::syncList);
    connect(&m_mailbox, &Mailbox::changed, this, &MailApp::updateStatus);
    connect(&m_mailbox, &Mailbox::syncStatesChanged, this, &MailApp::updateStatus);
    connect(&m_mailbox, &Mailbox::syncStatesChanged, this, &MailApp::outboxWatch);
    connect(&m_sidebar, &SidebarModel::currentChanged, this, &MailApp::sidebarMoved);

    // --- the list
    m_list.attach(connection);
    connect(&m_list, &ListController::countsAdjusted, &m_mailbox, &Mailbox::adjustCounts);
    connect(&m_list, &ListController::foldersStale, &m_mailbox, &Mailbox::reloadFolders);
    connect(&m_list, &ListController::toast, this, &MailApp::showToast);
    connect(&m_list, &ListController::selectionChanged, this, &MailApp::selectionMoved);
    connect(&m_list, &ListController::itemsChanged, this, [this] {
        setCursor(cursorIndex());
        emit actionKeysChanged();
        updateBanners();
    });
    connect(&m_list, &ListController::selectionChanged, this, &MailApp::actionKeysChanged);
    connect(&m_list, &ListController::stateChanged, this, &MailApp::actionKeysChanged);

    // --- the actions
    connect(&m_actions, &ActionsController::undoToast, this,
            [this](const QString &text, const QString &button, int entry, int seconds) { setToast(text, button, entry, seconds); });
    connect(&m_actions, &ActionsController::undoToastDismissed, this, [this] {
        if (m_toastEntry >= 0)
            dismissToast();
    });
    connect(&m_actions, &ActionsController::questionChanged, this, [this] {
        // One question at a time: an action's takes the place of a link's.
        if (m_actions.questionOpen())
            m_linkOpen = false;
        emit questionChanged();
    });
    connect(&m_actions, &ActionsController::availabilityChanged, this, &MailApp::actionKeysChanged);
    // A cancelled send: the sidebar follows at once, also with a daemon
    // that sends no notify.syncState for it (folders.go onOutboxChanged).
    connect(&m_actions, &ActionsController::outboxChanged, &m_mailbox, &Mailbox::reloadFolders);

    // --- the reading pane
    m_reader->setMarkReadDelay(m_settings.markReadDelay());
    connect(&m_settings, &Settings::markReadDelayChanged, this,
            [this] { m_reader->setMarkReadDelay(m_settings.markReadDelay()); });
    if (m_options.openDirectory.isEmpty()) {
        // A directory of this process's own: what a run that is gone left
        // behind (a crash, a kill) is cleared, what another instance that
        // lives wrote is not.
        QString claimError;
        m_openRun = reading::OpenRun::claim(openParent(), &claimError);
        if (m_openRun) {
            m_reader->setOpenDirectory(m_openRun->directory());
        } else {
            qWarning("malachi.app: no directory for opened attachments: %s", qPrintable(claimError));
            // Nothing can be written there: opening an attachment says so.
            m_reader->setOpenDirectory(QStringLiteral("/dev/null/malachi/open"));
        }
    } else {
        m_reader->setOpenDirectory(m_options.openDirectory);
        // What an earlier run left behind goes first.
        QString sweepError;
        if (!m_reader->sweepOpenedAttachments(&sweepError))
            qWarning("malachi.app: the directory of opened attachments was not cleared: %s", qPrintable(sweepError));
    }
    connect(m_reader.get(), &ReaderController::toast, this, &MailApp::showToast);
    connect(m_reader.get(), &ReaderController::changed, this, [this] {
        emit partPrefixChanged();
        emit actionKeysChanged();
        updateBanners();
    });
    // A message counts as read once it was on show for the delay
    // (message_view.go scheduleMarkRead): the same call as Mark as Read.
    connect(m_reader.get(), &ReaderController::markReadRequested, this,
            [this](const QString &, const QStringList &ids) { m_actions.setSeen(ids, true); });
    // A click on an attachment, and o: the quick look; Open is the menu's.
    m_reader->setPreviewer([this](const QString &path) { return preview(path); });
    connect(m_reader.get(), &ReaderController::openFileRequested, this, [this](const QString &path) {
        if (!open(QUrl::fromLocalFile(path)))
            showToast(m_catalog.t(QStringLiteral("The attachment could not be opened")));
    });
    // Nothing of a message opens a browser by itself: a link the core
    // would open at once (it shows where it leads) is asked about as well,
    // and opens only from the question's answer.
    connect(m_reader.get(), &ReaderController::openUrlRequested, this, [this](const QString &uri) {
        if (m_linkConfirmed) {
            if (!open(QUrl(uri)))
                showToast(m_catalog.t(QStringLiteral("The link could not be opened: %s"), {uri}));
            return;
        }
        // The address stands under the question by itself (questionAddress).
        askLink(uri, m_catalog.t(QStringLiteral("Open This Link?")), QString(), m_catalog.t(QStringLiteral("_Cancel")),
                m_catalog.t(QStringLiteral("_Open Link")));
    });
    connect(m_reader.get(), &ReaderController::linkQuestion, this, &MailApp::askLink);
    // A mailto: link of a message: a new message the daemon fills in.
    connect(m_reader.get(), &ReaderController::composeRequested, &m_actions, &ActionsController::openMailto);

    // --- writing
    // What the pane read of a message serves the line above a quote, and
    // its download is the one a reply waits for.
    ActionsController::Reading reading;
    reading.loaded = [this](const QString &id) { return m_reader->cache().find(id); };
    reading.download = [this](const QString &acc, const QString &id, std::function<void(const CallError &)> done) {
        m_reader->downloadMessage(acc, id, std::move(done));
    };
    m_actions.setReading(std::move(reading));

    ComposeManager::Wiring wiring;
    wiring.client = connection->client();
    wiring.catalog = &m_catalog;
    wiring.actions = &m_actions;
    wiring.accounts = [this] { return m_mailbox.accounts(); };
    wiring.confirmDelete = [this] { return m_settings.confirmDelete(); };
    wiring.suggestScope = [this] { return m_settings.contactsSuggestScope(); };
    wiring.toast = [this](const QString &text) { showToast(text); };
    wiring.editors = m_options.composeEditors;
    // The windows' writing row and rewrite (assistantbridge.h, part 3);
    // the Assistant is made below, before any window opens.
    wiring.assistant = [this] { return m_assistant.get(); };
    wiring.pasteDirectory = [this] { return m_reader->openDirectory(); };
    m_compose = std::make_unique<ComposeManager>(wiring);
    connect(m_compose.get(), &ComposeManager::countChanged, this, &MailApp::composeCountChanged);
    // A comment on an issue opens the compose window in its comment mode
    // (the session's, core/composesession.h), as any reply does.
    connect(&m_actions, &ActionsController::composeRequested, this,
            [this](const ComposeParams &params) { m_compose->open(params); });
    // The status bar's hint of drafts an assistant left: one opens as a
    // draft card's Edit does (draft.get; a window editing it comes
    // forward), several show the Drafts folder.
    m_waiting.attach(connection);
    connect(&m_waiting, &WaitingDrafts::composeRequested, this,
            [this](const ComposeParams &params) { m_compose->open(params); });
    connect(&m_waiting, &WaitingDrafts::draftsFolderRequested, this, &MailApp::showDraftsFolder);
    connect(&m_quick, &QuickReplyBar::toast, this, &MailApp::showToast);
    connect(&m_quick, &QuickReplyBar::changed, this, [this] {
        if (m_closeWaiting && m_quick.sendsInFlight() == 0)
            endCloseWait();
    });
    // Retry shows Queued at once; a refused retry reads the message again
    // for its true state (outbox.go retryOutbox).
    connect(&m_actions, &ActionsController::outboxStateChanged, this, [this](const QString &) { updateBanners(); });
    connect(&m_actions, &ActionsController::outboxRefetchRequested, this, &MailApp::refetchMessage);

    // --- the issue cards and their Change Status menu (issue_card.go,
    // issue_actions.go): one controller for every window's cards.
    IssueCards::Wiring iw;
    iw.client = connection->client();
    iw.catalog = &m_catalog;
    iw.accounts = [this] { return m_mailbox.accounts(); };
    iw.toast = [this](const QString &text) { showToast(text); };
    m_issues = std::make_unique<IssueCards>(iw);
    m_issueCard = std::make_unique<IssueCardView>(m_issues.get(), m_reader.get());
    // The accounts tell whose statuses change and which site a key opens.
    connect(&m_mailbox, &Mailbox::changed, m_issues.get(), &IssueCards::cardsChanged);

    // --- the conversation in the reading pane, and the message windows
    ConversationPane::Wiring cw;
    cw.issues = m_issues.get();
    cw.list = &m_list;
    cw.client = connection->client();
    cw.cache = &m_reader->cache();
    cw.settings = &m_settings;
    cw.actions = &m_actions;
    cw.catalog = &m_catalog;
    cw.locale = [this] { return Translator::formatLocale(m_translator->language()); };
    cw.clock = m_options.clock;
    // A card's chips act through the reader, as the message view's tiles.
    cw.attachmentHandle = [this](const MessageSummary &m, const Attachment &a, bool remote) {
        return m_reader->partHandle(m, a, remote);
    };
    // A card's Download Pictures downloads through the reader, joining a
    // download of a chip.
    cw.download = [this](const QString &acc, const QString &id, std::function<void(const CallError &)> done) {
        m_reader->downloadMessage(acc, id, std::move(done));
    };
    cw.toast = [this](const QString &text) { showToast(text); };
    m_conv = std::make_unique<ConversationPane>(cw);
    // A member counts as read once the conversation was open for the delay
    // (conversation_host.go takeMarkRead): the same call as Mark as Read.
    connect(m_conv.get(), &ConversationPane::markReadRequested, this,
            [this](const QStringList &ids) { m_actions.setSeen(ids, true); });
    connect(m_conv.get(), &ConversationPane::quickReplyChanged, this, &MailApp::feedConversationReply);
    connect(m_conv.get(), &ConversationPane::shownChanged, this, &MailApp::actionKeysChanged);
    connect(m_conv.get(), &ConversationPane::composeRequested, &m_actions, &ActionsController::openMailto);
    connect(m_conv.get(), &ConversationPane::openUrlRequested, this, [this](const QString &uri) {
        askLink(uri, m_catalog.t(QStringLiteral("Open This Link?")), QString(), m_catalog.t(QStringLiteral("_Cancel")),
                m_catalog.t(QStringLiteral("_Open Link")));
    });
    connect(m_conv.get(), &ConversationPane::linkQuestion, this, &MailApp::askLink);
    // A draft a compose window edits: that window comes forward.
    m_conv->setRaiseDraft([this](const Draft &d) { return m_compose->raiseDraft(d); });
    m_actions.setRaiseDraft([this](const Draft &d) { return m_compose->raiseDraft(d); });

    MessageWindows::Wiring mw;
    mw.client = connection->client();
    mw.catalog = &m_catalog;
    mw.settings = &m_settings;
    mw.list = &m_list;
    mw.actions = &m_actions;
    mw.openDirectory = [this] {
        return m_openRun ? m_openRun->directory()
                         : (m_options.openDirectory.isEmpty() ? QStringLiteral("/dev/null/malachi/open") : m_options.openDirectory);
    };
    mw.open = [this](const QUrl &url) { return open(url); };
    mw.preview = [this](const QString &path) { return preview(path); };
    mw.toast = [this](const QString &text) { showToast(text); };
    // The screen of the main window (message_window_size.go: the display
    // the window opens on), the primary one before there is a window.
    mw.available = [this] {
        const QScreen *screen = nullptr;
        if (const auto *engine = qobject_cast<QQmlApplicationEngine *>(m_engine.data())) {
            const QList<QObject *> roots = engine->rootObjects();
            if (const auto *window = roots.isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(roots.constFirst()))
                screen = window->screen();
        }
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        return screen ? screen->availableSize() : QSize();
    };
    mw.gate = &m_webGate;
    mw.issues = m_issues.get();
    // Made after the windows' wiring (the Board's section below).
    mw.assistant = [this] { return m_assistant.get(); };
    // msg.print of a message window (message_window.go): its one message.
    mw.print = [this](const MessageSummary &s, const std::function<void(const QString &)> &toast) {
        return m_print && m_print->printMessages({s}, printRoles({s}), 1, toast);
    };
    m_windows = std::make_unique<MessageWindows>(mw);

    m_pictures = std::make_unique<Pictures>(this);
    webview::LockedWeb::instance()->setPartResolver(m_pictures.get());

    // --- the connection
    connect(connection, &Connection::changed, this, &MailApp::updateStatus);

    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, &MailApp::dismissToast);

    wireAccounts();

    // --- the Board
    // The GTK client's board through the Go archive (boardbridge.h);
    // nothing of it runs before the Board shows first.
    BoardBridge::Options boardOptions;
    boardOptions.samples = m_options.boardSamples;
    m_board = std::make_unique<BoardBridge>(connection, translator, &m_settings, boardOptions);
    connect(m_board.get(), &BoardBridge::toast, this, &MailApp::showToast);
    // Archive and Delete on the board (undo.go recordBoardUndo): the
    // window's undo stack takes the moves, and its toast offers Undo (or
    // only says it when nothing can be taken back). Undo, the toast's or
    // Ctrl+Z, goes back to the board's code.
    connect(m_board.get(), &BoardBridge::archived, this, [this](const QVariantMap &o) {
        QList<undo::Moved> moved;
        const QVariantList list = o.value(QStringLiteral("moved")).toList();
        for (const QVariant &v : list) {
            const QVariantMap m = v.toMap();
            moved.append(undo::Moved{m.value(QStringLiteral("messageId")).toString(),
                                     m.value(QStringLiteral("fromFolderId")).toString(), QString()});
        }
        const QString text = o.value(QStringLiteral("text")).toString();
        const std::optional<undo::Entry> e =
            undo::fromBoard(o.value(QStringLiteral("trash")).toBool(), o.value(QStringLiteral("account")).toString(),
                            o.value(QStringLiteral("case")).toString(), moved);
        if (!e || o.value(QStringLiteral("undoLabel")).toString().isEmpty()) {
            showToast(text);
            return;
        }
        m_actions.recordBoardUndo(*e, text);
    });
    m_actions.setBoardUndo([this](const undo::Entry &e) {
        QVariantList moved;
        for (const undo::Moved &m : e.moves) {
            moved.append(QVariantMap{{QStringLiteral("messageId"), m.messageId},
                                     {QStringLiteral("fromFolderId"), m.fromFolderId}});
        }
        m_board->action(QStringLiteral("undoArchive"),
                        {{QStringLiteral("id"), e.caseId},
                         {QStringLiteral("account"), e.account},
                         {QStringLiteral("trash"), e.kind == undo::Kind::BoardTrash},
                         {QStringLiteral("moved"), moved}});
    });
    // Delete's question (board.TrashQuestion): the window's question
    // sheet; its yes deletes.
    connect(m_board.get(), &BoardBridge::question, this,
            [this](const QString &id, const QString &heading, const QString &body, const QString &confirm) {
                m_actions.askFirst(heading, body, confirm, [this, id] {
                    m_board->action(QStringLiteral("trash"),
                                    {{QStringLiteral("id"), id}, {QStringLiteral("confirmed"), true}});
                });
            });
    // Reply or Comment on a case (board_actions.go boardReply): the draft
    // it links, or a reply to its message, in the compose window.
    connect(m_board.get(), &BoardBridge::reply, this,
            [this](const QString &accountId, const QString &messageId, const QString &draftId, bool comment,
                   const QString &person) {
                if (!draftId.isEmpty())
                    m_actions.openBoardDraft(accountId, draftId);
                else
                    m_actions.openBoardReply(accountId, messageId, comment, person);
            });
    // Part 4 (boardbridge.h). The question before mail goes to the
    // assistant: the window's question sheet, Allow or Cancel; Get Claude
    // Code… in the browser.
    connect(m_board.get(), &BoardBridge::consent, this,
            [this](const QString &heading, const QString &body, const QString &allow) {
                m_actions.askFirst(
                    heading, body, allow,
                    [this] { m_board->action(QStringLiteral("consent"), {{QStringLiteral("allowed"), true}}); },
                    [this] {
                        if (m_board)
                            m_board->action(QStringLiteral("consent"), {{QStringLiteral("allowed"), false}});
                    });
            });
    // A failure that needs more than a toast (board.alert): the window's
    // question sheet with Close.
    connect(m_board.get(), &BoardBridge::alert, this,
            [this](const QString &heading, const QString &body) { showNotice(heading, body); });
    connect(m_board.get(), &BoardBridge::openUrl, this, [this](const QString &url) {
        if (!open(QUrl(url)))
            showToast(m_catalog.t(QStringLiteral("The link could not be opened: %s"), {url}));
    });
    // Set Up in Integrations… of the triage over an AI provider account
    // (board_triage_button.go: editAIAccount): the account's dialog, on its
    // key when the provider refused it (a reason of 0 opens Replace Key…).
    connect(m_board.get(), &BoardBridge::editAccount, this,
            [this](const QString &accountId, bool replaceKey) { editAccount(accountId, replaceKey ? 0 : -1); });
    // The suggested reply's inline editor: the compose window's pane
    // without its window, its draft owned by the board, its questions the
    // window's.
    BoardReplies::Hooks replyHooks;
    replyHooks.ask = [this](const QString &heading, const QString &body, const QString &confirm,
                            std::function<void()> proceed) {
        m_actions.askFirst(heading, body, confirm, std::move(proceed));
    };
    m_boardReplies = std::make_unique<BoardReplies>(m_board.get(), m_compose.get(), replyHooks);
    // The assistant only in a real run: nothing of a test looks for it.
    if (m_options.boardAssistant && connection) {
        const QString bridge = m_options.mcpBridge ? *m_options.mcpBridge
                                                   : mcpsetup::locate(QCoreApplication::applicationDirPath());
        m_board->attachAssistant(bridge, connection->socket());
    }
    // Show in Mail (board_show_in_mail.go): the folder the daemon has the
    // message in now is listed and its row selected; the window turns to
    // Mail (Main.qml).
    connect(m_board.get(), &BoardBridge::showInMail, this,
            [this](const QString &accountId, const QString &messageId, const QString &folderId,
                   const QString &threadId) {
                if (folderId.isEmpty()) {
                    revealMessage(accountId, messageId, false);
                    return;
                }
                const FolderKey key{accountId, folderId};
                m_list.revealMessage(key, messageId, threadId);
                m_sidebar.select(key);
            });

    // --- the Assistant menu
    // The GTK client's ✦ menu through the Go archive (assistantbridge.h):
    // its links leave through open() alone, its failures are toasts, and
    // "Set Up the Assistant…" is Preferences → AI. Attached only in a real
    // run: nothing of a test looks for the bridge or the handler.
    AssistantBridge::Options assistantOptions;
    assistantOptions.samples = m_options.boardSamples;
    assistantOptions.sampleAssistant = m_options.assistantSamples;
    m_assistant = std::make_unique<AssistantBridge>(connection, translator, &m_settings, assistantOptions);
    connect(m_assistant.get(), &AssistantBridge::toast, this, &MailApp::showToast);
    connect(m_assistant.get(), &AssistantBridge::openLink, this, [this](const QString &url) {
        if (!open(QUrl(url)))
            showToast(m_catalog.t(QStringLiteral("The link could not be opened: %s"), {QUrl(url).scheme() + QStringLiteral("://")}));
    });
    connect(m_assistant.get(), &AssistantBridge::setUpRequested, this,
            [this] { openPreferences(QStringLiteral("ai")); });
    // The ChatGPT dialog (Integrations → ChatGPT, GTK
    // chatgpt_integration.go): the Assistant asks for the window, its
    // toasts go on it, and its going is the Assistant's chatgptClose.
    m_chatgpt = std::make_unique<ChatGptHost>(&m_catalog);
    connect(m_assistant.get(), &AssistantBridge::chatgptRequested, m_chatgpt.get(), [this] { m_chatgpt->open(); });
    connect(m_assistant.get(), &AssistantBridge::chatgptToast, m_chatgpt.get(), [this](const QString &text) {
        if (m_chatgpt->isOpen())
            m_chatgpt->showToast(text);
    });
    connect(m_chatgpt.get(), &ChatGptHost::closed, m_assistant.get(),
            [this] { m_assistant->action(QStringLiteral("chatgptClose"), {}); });
    // ChatGPT's Disconnect from its row in Integrations: its toast on
    // Preferences (integrations_page.go removeLocal).
    connect(m_assistant.get(), &AssistantBridge::prefsToast, this, [this](const QString &text) {
        if (m_prefs && m_prefs->isOpen())
            m_prefs->showToast(text);
    });
    // Quit waited for the daemon's assistant (requestClose): the main
    // window closes again.
    connect(m_assistant.get(), &AssistantBridge::quitReady, this, &MailApp::closeWanted);
    // An attachment's "Ask the Assistant…": the part written, then handed
    // over.
    connect(m_reader.get(), &ReaderController::askFileRequested, m_assistant.get(),
            [this](const QString &path) { m_assistant->action(QStringLiteral("askFile"), {{QStringLiteral("path"), path}}); });
    // The panel of In App (assistantbridge.h, part 2): "Send Mail to
    // Claude?" in the window's question sheet; a link of an answer only
    // after "Open This Link?" with its destination; a draft the assistant
    // saved in the compose window; the list's selection as its context.
    connect(m_assistant.get(), &AssistantBridge::consent, this,
            [this](const QString &heading, const QString &body, const QString &allow) {
                m_actions.askFirst(
                    heading, body, allow,
                    [this] {
                        if (m_assistant)
                            m_assistant->action(QStringLiteral("consent"), {{QStringLiteral("allowed"), true}});
                    },
                    [this] {
                        if (m_assistant)
                            m_assistant->action(QStringLiteral("consent"), {{QStringLiteral("allowed"), false}});
                    });
            });
    // The one-shot requests' "Send Mail to Claude?" on the main window (the
    // search in the user's own words); a compose window asks its own
    // (ComposeHost).
    connect(m_assistant.get(), &AssistantBridge::oneShotConsent, this,
            [this](int token, const QString &window, const QString &heading, const QString &body, const QString &allow) {
                if (!window.isEmpty())
                    return;
                const auto answer = [this, token](bool allowed) {
                    if (m_assistant)
                        m_assistant->action(QStringLiteral("oneShotConsent"),
                                            {{QStringLiteral("token"), token}, {QStringLiteral("allowed"), allowed}});
                };
                m_actions.askFirst(heading, body, allow, [answer] { answer(true); }, [answer] { answer(false); });
            });
    connect(m_assistant.get(), &AssistantBridge::answerLink, this, [this](const QString &url) {
        askLink(url, m_catalog.t(QStringLiteral("Open This Link?")), QString(), m_catalog.t(QStringLiteral("_Cancel")),
                m_catalog.t(QStringLiteral("_Open Link")));
    });
    connect(m_assistant.get(), &AssistantBridge::openDraft, this,
            [this](const QString &account, const QString &draft) { m_actions.openBoardDraft(account, draft); });
    connect(m_assistant.get(), &AssistantBridge::panelResolveRequested, this, &MailApp::resolveAssistantContext);
    connect(&m_list, &ListController::selectionChanged, this, &MailApp::followAssistantSelection);
    connect(&m_list, &ListController::itemsChanged, this, &MailApp::followAssistantSelection);
    connect(&m_list, &ListController::stateChanged, this, &MailApp::followAssistantSelection);
    if (m_options.assistant) {
        const QString bridge = m_options.mcpBridge ? *m_options.mcpBridge
                                                   : mcpsetup::locate(QCoreApplication::applicationDirPath());
        // A real run alone makes ChatGPT's connection (the keyring, the
        // browser, Codex).
        m_assistant->attach(bridge, connection ? connection->socket() : QString(), true);
        followAssistantSelection();
    } else if (m_options.assistantSamples && m_assistant->attachSamples()) {
        followAssistantSelection();
    }

    // --- the Calendar
    // The GTK client's calendar through the Go archive (calendarbridge.h);
    // nothing of it runs before the Calendar shows first.
    CalendarBridge::Options calendarOptions;
    calendarOptions.samples = m_options.calendarSamples;
    m_calendar = std::make_unique<CalendarBridge>(connection, translator, &m_settings, calendarOptions);
    connect(m_calendar.get(), &CalendarBridge::toast, this, &MailApp::showToast);
    // Create Task… of the message menu goes to the bridge's task editor.
    m_actions.setTasksOffered(true);
    // Sign In… of a calendar state row or of Preferences → Calendar: the
    // browser sign-in with the calendar scopes.
    connect(m_calendar.get(), &CalendarBridge::signInRequested, &m_banners, &AccountBanners::startCalendarSignIn);
    // Join Video Call and a link of an event's notes: a mailto: is a new
    // message, anything else opens only after "Open This Link?" (the
    // event's text is the organiser's), as a link of a message.
    connect(m_calendar.get(), &CalendarBridge::openLink, this, [this](const QString &url) {
        if (url.startsWith(QLatin1String("mailto:"), Qt::CaseInsensitive)) {
            m_actions.openMailto(url);
            return;
        }
        askLink(url, m_catalog.t(QStringLiteral("Open This Link?")), QString(), m_catalog.t(QStringLiteral("_Cancel")),
                m_catalog.t(QStringLiteral("_Open Link")));
    });
    // Show Invitation in Mail: the window turns to Mail (Main.qml) and the
    // message is revealed in its folder, as a notification's click does
    // (without marking it read: the reading pane does that).
    connect(m_calendar.get(), &CalendarBridge::showInvitation, this,
            [this](const QString &accountId, const QString &messageId) { revealMessage(accountId, messageId, false); });
    // A task's Show in Mail: the message it was made from, the same way.
    connect(m_calendar.get(), &CalendarBridge::showTaskMessage, this,
            [this](const QString &accountId, const QString &messageId) { revealMessage(accountId, messageId, false); });
    // The calendar's desktop notifications (calendar_alerts.go) go through
    // the mail's sink: the events' alerts are the bridge's own, a new
    // message with an invitation is the Notifier's, retitled by the
    // calendar, whose Accept and Remove from Calendar the calendar runs.
    m_calendar->setNotifications(m_options.notifications);
    connect(m_calendar.get(), &CalendarBridge::presentRequested, this, &MailApp::presentWanted);
    if (m_notifier) {
        m_notifier->setInvitationNotes(
            [this](const InvitationSummary &summary) -> std::optional<InvitationNotification> {
                if (!m_calendar)
                    return std::nullopt;
                return m_calendar->invitationNote(summary);
            });
        m_notifier->setInvitationActions([this](const QString &action, const QString &accountId, const QString &messageId) {
            if (m_calendar)
                m_calendar->action(action,
                                   {{QStringLiteral("accountId"), accountId}, {QStringLiteral("messageId"), messageId}});
        });
    }

    // Preferences → Calendar (preferences_calendar.go) is the bridge's
    // `prefs`: the rows go to each Preferences window's model as it is
    // made and whenever they change, and what the rows ask (prefsEnter as
    // the page shows first, prefsSet, prefsActivate, prefsLeave as the
    // window closes, Add… of CalDAV on Integrations) goes to the bridge.
    // A failed write is a toast on the Preferences window.
    connect(m_prefs.get(), &PreferencesHost::prefsChanged, this, [this] {
        PreferencesModel *model = m_prefs->prefs();
        if (!model)
            return;
        model->setCalendarPage(m_calendar->prefs());
        connect(model, &PreferencesModel::calendarAction, m_calendar.get(),
                [this](const QString &name, const QVariantMap &args) { m_calendar->action(name, args); });
        // General → Board's rows of the daemon: the board bridge's.
        model->setBoardPrefs(m_board->prefs());
        connect(model, &PreferencesModel::boardAction, m_board.get(),
                [this](const QString &name, const QVariantMap &args) { m_board->action(name, args); });
        // AI → Assistant: the Assistant menu's (and Integrations → MCP's
        // reports, which it takes as GTK's Assistant.Apply).
        model->setAssistantPrefs(m_assistant->prefs());
        connect(model, &PreferencesModel::assistantAction, m_assistant.get(),
                [this](const QString &name, const QVariantMap &args) { m_assistant->action(name, args); });
    });
    connect(m_assistant.get(), &AssistantBridge::prefsChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setAssistantPrefs(m_assistant->prefs());
    });
    connect(m_board.get(), &BoardBridge::prefsChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setBoardPrefs(m_board->prefs());
    });
    connect(m_calendar.get(), &CalendarBridge::prefsChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setCalendarPage(m_calendar->prefs());
    });
    connect(m_calendar.get(), &CalendarBridge::prefsToast, this, [this](const QString &text) {
        if (m_prefs->isOpen())
            m_prefs->showToast(text);
    });

    // --- signed mail
    // The badges' verdicts, the Signature Details dialog and Preferences →
    // Security's OpenPGP keys through the Go archive (signaturebridge.h,
    // GTK signature.go, signature_details.go, preferences_security.go).
    // The dialog's window comes when the bridge asks for it and goes with
    // its state; its toasts go on it while it is open (GTK puts them on the
    // main window, which the dialog covers), else on the main window.
    m_signatures = std::make_unique<SignatureBridge>(connection, translator, &m_settings);
    m_signatureWindow = std::make_unique<SignatureDetailsHost>(&m_catalog);
    connect(m_signatures.get(), &SignatureBridge::detailsRequested, m_signatureWindow.get(),
            [this] { m_signatureWindow->open(); });
    connect(m_signatures.get(), &SignatureBridge::detailsChanged, m_signatureWindow.get(), [this] {
        if (!m_signatures->detailsOpen())
            m_signatureWindow->drop();
    });
    connect(m_signatureWindow.get(), &SignatureDetailsHost::closed, m_signatures.get(),
            [this] { m_signatures->action(QStringLiteral("close")); });
    connect(m_signatures.get(), &SignatureBridge::toast, this, [this](const QString &text) {
        if (m_signatureWindow->isOpen())
            m_signatureWindow->showToast(text);
        else
            showToast(text);
    });
    connect(m_signatures.get(), &SignatureBridge::prefsToast, this, [this](const QString &text) {
        if (m_prefs->isOpen())
            m_prefs->showToast(text);
    });
    // Preferences → Security's keys: the bridge's, to each Preferences
    // window's model; what the rows ask goes back.
    const auto securityPage = [this] {
        PreferencesModel *model = m_prefs->prefs();
        if (!model)
            return;
        model->setSecurityKeys(m_signatures->keys());
        connect(model, &PreferencesModel::securityAction, m_signatures.get(),
                [this](const QString &name, const QVariantMap &args) { m_signatures->action(name, args); });
    };
    connect(m_prefs.get(), &PreferencesHost::prefsChanged, this, securityPage);
    securityPage();
    connect(m_signatures.get(), &SignatureBridge::keysChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setSecurityKeys(m_signatures->keys());
    });
    // --- bulk mail
    // The strip above a newsletter, a mailing list's or an automated
    // message and its Unsubscribe through the Go archive (bulkbridge.h, GTK
    // bulk.go): the strip is decided from the folder's role (bulk mail in
    // Junk only warns); the questions and toasts go to the window the
    // button or the key was in (a message window's, or the main one when
    // that window is gone), the sender's page to the desktop.
    const auto bulkHost = [this](const QString &owner) -> MessageWindowHost * {
        if (!owner.startsWith(QLatin1String("window:")))
            return nullptr;
        for (MessageWindowHost *h : m_windows->hosts()) {
            if (QStringLiteral("window:") + h->prefix() == owner)
                return h;
        }
        return nullptr;
    };
    m_bulk = std::make_unique<BulkBridge>(
        connection, translator, &m_settings, &m_catalog,
        [this](const QString &account, const QString &folder) {
            const std::optional<Folder> f = m_list.state().folder(FolderKey{account, folder});
            return f ? f->roleName : QString();
        },
        [bulkHost](const QString &owner) { return bulkHost(owner) != nullptr; });
    connect(m_bulk.get(), &BulkBridge::toast, this, [this, bulkHost](const QString &owner, const QString &text) {
        if (MessageWindowHost *h = bulkHost(owner))
            h->showToast(text);
        else
            showToast(text);
    });
    connect(m_bulk.get(), &BulkBridge::openUrlRequested, this, [this](const QString &url) { open(QUrl(url)); });
    // --- mail rules
    // Create Rule from Message… and Apply Rules… of the menus, Preferences →
    // Rules and the rule editor through the Go archive (rulesbridge.h, GTK
    // rules_menus.go, rules_notify.go, preferences_rules.go,
    // rules_editor.go). The editor's window comes when the bridge asks for
    // it and goes with its state. Apply Rules…'s progress line and result
    // are the main window's toasts (GTK's sticky toast and its result);
    // the page's go on Preferences.
    m_rules = std::make_unique<RulesBridge>(connection, translator, &m_settings);
    m_ruleWindow = std::make_unique<RuleEditorHost>(&m_catalog);
    m_actions.setRulesOffer(
        [this](const QVariantMap &args) { return m_rules ? m_rules->offer(args) : QVariantMap(); });
    connect(m_rules.get(), &RulesBridge::editorRequested, m_ruleWindow.get(), [this] { m_ruleWindow->open(); });
    connect(m_rules.get(), &RulesBridge::editorChanged, m_ruleWindow.get(), [this] {
        if (!m_rules->editorOpen())
            m_ruleWindow->drop();
    });
    connect(m_ruleWindow.get(), &RuleEditorHost::closed, m_rules.get(),
            [this] { m_rules->action(QStringLiteral("editorClose")); });
    connect(m_rules.get(), &RulesBridge::toast, this, &MailApp::showToast);
    connect(m_rules.get(), &RulesBridge::busy, this, &MailApp::showToast);
    connect(m_rules.get(), &RulesBridge::prefsToast, this, [this](const QString &text) {
        if (m_prefs->isOpen())
            m_prefs->showToast(text);
    });
    // Preferences → Rules: the bridge's page, to each Preferences window's
    // model; what the rows ask goes back.
    const auto rulesPage = [this] {
        PreferencesModel *model = m_prefs->prefs();
        if (!model)
            return;
        model->setRulesPage(m_rules->page());
        connect(model, &PreferencesModel::rulesAction, m_rules.get(),
                [this](const QString &name, const QVariantMap &args) { m_rules->action(name, args); });
    };
    connect(m_prefs.get(), &PreferencesHost::prefsChanged, this, rulesPage);
    rulesPage();
    connect(m_rules.get(), &RulesBridge::pageChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setRulesPage(m_rules->page());
    });
    // --- web storage
    // Add… of Web Storage on Preferences → Integrations and a storage
    // row's Edit (editAccount): the assistant through the Go archive
    // (storagebridge.h, ui/internal/storagectl); its window comes with
    // its state (Main.qml). The browser sign-in's address goes to the
    // desktop's browser, http or https only.
    m_storage = std::make_unique<StorageBridge>(connection, translator, &m_settings);
    connect(m_storage.get(), &StorageBridge::openUrl, this, [this](const QString &url) {
        const QUrl u(url, QUrl::StrictMode);
        const QString scheme = u.scheme().toLower();
        if (!u.isValid() || u.host().isEmpty() || (scheme != QLatin1String("https") && scheme != QLatin1String("http")) ||
            !open(u))
            showToast(m_catalog.t(QStringLiteral("The link could not be opened: %s"), {u.host()}));
    });
    const auto storagePrefs = [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            connect(model, &PreferencesModel::storageAction, m_storage.get(),
                    [this](const QString &name, const QVariantMap &args) { m_storage->action(name, args); });
    };
    connect(m_prefs.get(), &PreferencesHost::prefsChanged, this, storagePrefs);
    storagePrefs();
    // --- the sync group
    // Preferences → Sync and its sheets (SyncSheet.qml), and the main
    // window's bar, through the Go archive (syncbridge.h,
    // ui/internal/syncctl); it asks the group's status from the start.
    m_sync = std::make_unique<SyncBridge>(connection, translator, &m_settings);
    const auto syncPage = [this] {
        PreferencesModel *model = m_prefs->prefs();
        if (!model)
            return;
        model->setSyncPage(m_sync->state());
        connect(model, &PreferencesModel::syncAction, m_sync.get(),
                [this](const QString &name, const QVariantMap &args) { m_sync->action(name, args); });
    };
    connect(m_prefs.get(), &PreferencesHost::prefsChanged, this, syncPage);
    syncPage();
    connect(m_sync.get(), &SyncBridge::stateChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setSyncPage(m_sync->state());
    });
    // Back to the app: what changed elsewhere in the meantime comes at once
    // (syncctl.Controller.Activated holds the rules).
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, m_sync.get(), [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive)
            m_sync->action(QStringLiteral("activated"));
    });
    wireContacts(connection, translator);
    // --- printing (print.go): the document through the Go archive, the
    // dialog the desktop's Print portal, the PDF a hidden locked view's
    // (printbridge.h). Print… of the message's menu while the archive
    // says the rows can be printed.
    m_print = std::make_unique<PrintBridge>(connection, translator, &m_settings, m_options.printPortal,
                                            m_options.printPdf, [this] { return m_engine.data(); });
    m_actions.setPrintOffer([this](int count) { return m_print && m_print->enabled(QStringLiteral("mail"), count); });
    // A verdict asked again after notify.signaturesChanged: the
    // conversation's card of the shared entry shows it too.
    connect(m_reader.get(), &ReaderController::messageRefreshed, m_conv.get(),
            [this](const QString &id) { m_conv->messageRefreshed(id); });

    syncList();
    updateStatus();
}

// --- accounts, preferences, notifications (stage Q3) -----------------------------
//
// The banners and the status popover (sync.go, status.go), the new-mail
// notifications (notify.go), the account assistant and Preferences, wired
// as the GTK window wires them (window.go New, preferences.go).
void MailApp::wireAccounts() {
    RpcClient *client = m_connection->client();
    const auto folderName = [this](const QString &account, const QString &folder) {
        const Folder *f = m_mailbox.folder(FolderKey{account, folder});
        return f ? malachi::folderTitle(m_catalog, *f) : QString();
    };
    // gnome-control-center is what opens Online Accounts; without it the
    // way is not offered at all.
    std::function<bool()> onlineAccounts = m_options.onlineAccounts;
    bool onlineAvailable = bool(onlineAccounts);
    if (!onlineAccounts) {
        onlineAvailable = !QStandardPaths::findExecutable(QStringLiteral("gnome-control-center")).isEmpty();
        onlineAccounts = [] {
            if (QStandardPaths::findExecutable(QStringLiteral("gnome-control-center")).isEmpty())
                return false;
            return QProcess::startDetached(QStringLiteral("gnome-control-center"), {QStringLiteral("online-accounts")});
        };
    }

    // --- the banners
    m_banners.setCatalog(&m_catalog);
    m_banners.setLocale(Translator::formatLocale(m_translator->language()));
    if (m_options.clock)
        m_banners.setClock(m_options.clock);
    m_banners.setFolderName(folderName);
    m_banners.setMailbox(&m_mailbox);
    m_banners.attach(m_connection);
    connect(&m_banners, &AccountBanners::editAccountRequested, this,
            [this](const QString &id) { editAccount(id, -1); });
    connect(&m_banners, &AccountBanners::passwordRequested, this,
            [this](const QString &id, int reason) { editAccount(id, reason); });
    connect(&m_banners, &AccountBanners::openUrlRequested, this, [this](const QString &url) {
        // The daemon's sign-in page: https only, as the assistant's.
        const QUrl u(url, QUrl::StrictMode);
        if (u.scheme() != QLatin1String("https") || !open(u))
            showToast(m_catalog.t(QStringLiteral("The link could not be opened: %s"), {u.host()}));
    });
    connect(&m_banners, &AccountBanners::onlineAccountsRequested, this, [this, onlineAccounts] {
        if (!onlineAccounts())
            showToast(m_catalog.t(QStringLiteral("Could not open Online Accounts; open GNOME Settings yourself")));
    });
    connect(&m_banners, &AccountBanners::preferencesRequested, this, [this] { openPreferences(QStringLiteral("accounts")); });
    connect(&m_banners, &AccountBanners::checkRequested, &m_actions, &ActionsController::checkAccount);
    connect(&m_banners, &AccountBanners::toast, this, &MailApp::showToast);

    // --- the notifications of new mail
    if (m_options.notifications) {
        m_notifier = std::make_unique<NewMailNotifier>(m_options.notifications);
        m_notifier->setCatalog(&m_catalog);
        m_notifier->setSettings(&m_settings);
        m_notifier->setSoundPlayer(m_options.sound);
        m_notifier->setMailbox(&m_mailbox);
        m_notifier->setKnownSummary([this](const QString &id) { return m_list.summary(id); });
        m_notifier->attach(m_connection);
        connect(m_notifier.get(), &NewMailNotifier::openMessageRequested, this, &MailApp::showNotifiedMessage);
        connect(m_notifier.get(), &NewMailNotifier::presentRequested, this, &MailApp::presentWanted);
        // What the window read, moved or deleted is no news any more.
        connect(&m_actions, &ActionsController::messagesHandled, m_notifier.get(), &NewMailNotifier::withdrawMessages);
    }

    // --- the account assistant and Preferences
    WizardHost::Wiring wiring;
    wiring.client = client;
    wiring.catalog = &m_catalog;
    wiring.open = [this](const QUrl &url) { return open(url); };
    wiring.onlineAccounts = onlineAccounts;
    wiring.onlineAccountsAvailable = onlineAvailable;
    wiring.locale = [this] { return Translator::formatLocale(m_translator->language()); };
    wiring.clock = m_options.clock;
    wiring.timeouts = m_options.wizardTimeouts;
    m_wizard = std::make_unique<WizardHost>(wiring);
    connect(m_wizard.get(), &WizardHost::finished, this, [this](const QString &) {
        // A new account's folders come with notify.accountsChanged; the
        // list of accounts is read again for a daemon that is slow to say.
        m_mailbox.reload();
    });
    McpSetup::Options mcp;
    mcp.bridge = m_options.mcpBridge ? *m_options.mcpBridge
                                     : mcpsetup::locate(QCoreApplication::applicationDirPath());
    mcp.runner = m_options.mcpRunner;
    m_prefs = std::make_unique<PreferencesHost>(client, &m_settings, &m_catalog, mcp);
    connect(m_prefs.get(), &PreferencesHost::addRequested, this, &MailApp::addAccount);
    connect(m_prefs.get(), &PreferencesHost::addJiraRequested, this, &MailApp::addJiraAccount);
    connect(m_prefs.get(), &PreferencesHost::addAiRequested, this,
            [this](const QString &provider) { m_aiAccount->openNew(provider); });
    connect(m_prefs.get(), &PreferencesHost::editRequested, this, [this](const QString &id) { editAccount(id, -1); });
    connect(m_prefs.get(), &PreferencesHost::signInRequested, this, [this](const QString &id) {
        const Account *a = accountById(id);
        if (a && accountwizard::accountEditor(*a) == accountwizard::Editor::MailWizard)
            m_wizard->startSignIn(*a);
        else
            editAccount(id, -1);
    });

    wireJira(client);
}

const Account *MailApp::accountById(const QString &id) const {
    for (const Account &a : m_mailbox.accounts())
        if (a.id == id)
            return &a;
    return nullptr;
}

void MailApp::setWindowActive(bool active) {
    if (active == m_windowActive)
        return;
    m_windowActive = active;
    if (m_notifier)
        m_notifier->setWindowActive(active);
    emit windowActiveChanged();
}

void MailApp::addAccount() {
    m_wizard->startNew();
}

void MailApp::addJiraAccount() {
    m_jiraWizard->startNew();
}

// The windows of a Jira account (GTK window/jira_editors.go): the
// assistant adds one and replaces a token, the settings edit the rest.
void MailApp::wireJira(malachi::RpcClient *client) {
    JiraWizardHost::Wiring wiring;
    wiring.client = client;
    wiring.catalog = &m_catalog;
    wiring.open = [this](const QUrl &url) { return open(url); };
    m_jiraWizard = std::make_unique<JiraWizardHost>(wiring);
    m_jiraAccount = std::make_unique<JiraAccountHost>(client, &m_catalog, m_jiraWizard.get());
    // Preferences reloads by itself (notify.accountsChanged); it says what
    // was stored when it is open, as GTK's preferences do.
    const auto told = [this](const char *msgid, const QString &email) {
        m_mailbox.reload();
        if (m_prefs->isOpen() && !email.isEmpty())
            m_prefs->showToast(m_catalog.t(QString::fromLatin1(msgid), {email}));
    };
    connect(m_jiraWizard.get(), &JiraWizardHost::finished, this,
            [told](const QString &, const QString &email, bool editing) { told(editing ? "Saved %s" : "Added %s", email); });
    connect(m_jiraAccount.get(), &JiraAccountHost::saved, this,
            [told](const QString &, const QString &email) { told("Saved %s", email); });

    // The dialog of an AI provider account (GTK aiaccount): the account
    // has no address, the toast names it (Integrations' addAIAccount).
    m_aiAccount = std::make_unique<AiAccountHost>(client, &m_catalog);
    connect(m_aiAccount.get(), &AiAccountHost::saved, this,
            [told](const QString &, const QString &name, bool editing) { told(editing ? "Saved %s" : "Added %s", name); });
}

// --- the Contacts window ------------------------------------------------------------

// The Contacts window through the Go archive (contactsbridge.h, GTK
// contacts_window.go and the rest of ui/internal/window/contacts_*.go):
// nothing of it runs before it opens. Its window comes when the bridge
// asks for it and goes with it; what leaves it is the application's.
void MailApp::wireContacts(Connection *connection, Translator *translator) {
    ContactsBridge::Options contactsOptions;
    contactsOptions.samples = m_options.contactsSamples;
    m_contacts = std::make_unique<ContactsBridge>(connection, translator, &m_settings, contactsOptions);
    m_contactsWindow = std::make_unique<ContactsWindowHost>(&m_catalog);
    connect(m_contacts.get(), &ContactsBridge::windowRequested, m_contactsWindow.get(),
            [this] { m_contactsWindow->open(); });
    connect(m_contacts.get(), &ContactsBridge::windowClosed, m_contactsWindow.get(),
            [this] { m_contactsWindow->drop(); });
    // The window's toasts over it (ContactsWindow.toast); without it, the
    // main window's.
    connect(m_contacts.get(), &ContactsBridge::toast, this, [this](const QString &text) {
        if (m_contactsWindow->isOpen())
            m_contactsWindow->showToast(text);
        else
            showToast(text);
    });
    // Allow… of a consent banner: the browser sign-in with the contacts'
    // permission (contacts_consent.go).
    connect(m_contacts.get(), &ContactsBridge::signInRequested, &m_banners, &AccountBanners::startContactsSignIn);
    // Write Email: New Message to the address, from the card's account
    // when it writes mail (contacts_detail.go writeEmail). The daemon
    // takes the address as a mailto:.
    connect(m_contacts.get(), &ContactsBridge::composeRequested, this,
            [this](const QString &, const QString &address, const QString &accountId) {
                const QString mailto = QStringLiteral("mailto:") + QString::fromLatin1(QUrl::toPercentEncoding(address, "@"));
                if (accountId.isEmpty()) {
                    m_actions.openMailto(mailto);
                    return;
                }
                ComposeParams p;
                p.kind = ComposeKind::New;
                p.accountId = accountId;
                p.mailto = mailto;
                m_compose->open(p);
            });
    connect(m_contacts.get(), &ContactsBridge::showMailRequested, this, &MailApp::showMailSearch);
    // Copy and a phone number: the clipboard (the bridge says Copied).
    connect(m_contacts.get(), &ContactsBridge::copyRequested, this,
            [](const QString &text) { QGuiApplication::clipboard()->setText(text); });
    // A website after Open This Link? (contacts_detail.go openURL).
    connect(m_contacts.get(), &ContactsBridge::openLinkRequested, this, [this](const QString &url) {
        const QUrl u(url, QUrl::StrictMode);
        if (!open(u)) {
            const QString text = m_catalog.t(QStringLiteral("The link could not be opened: %s"), {u.host()});
            if (m_contactsWindow->isOpen())
                m_contactsWindow->showToast(text);
            else
                showToast(text);
        }
    });
    // Open Preferences… of No Address Books: Preferences → Contacts (the
    // page it keeps while this build has none).
    connect(m_contacts.get(), &ContactsBridge::preferencesRequested, this,
            [this] { openPreferences(QStringLiteral("contacts")); });
    // Preferences → Contacts: the bridge's page, to each Preferences
    // window's model; what the rows ask goes back, the page's refusals
    // are Preferences' toasts (preferences_contacts.go).
    const auto contactsPage = [this] {
        PreferencesModel *model = m_prefs->prefs();
        if (!model)
            return;
        model->setContactsPage(m_contacts->prefsPage());
        connect(model, &PreferencesModel::contactsAction, m_contacts.get(),
                [this](const QString &name, const QVariantMap &args) { m_contacts->action(name, args); });
    };
    connect(m_prefs.get(), &PreferencesHost::prefsChanged, this, contactsPage);
    contactsPage();
    connect(m_contacts.get(), &ContactsBridge::prefsPageChanged, this, [this] {
        if (PreferencesModel *model = m_prefs->prefs())
            model->setContactsPage(m_contacts->prefsPage());
    });
    connect(m_contacts.get(), &ContactsBridge::prefsToast, this, [this](const QString &text) {
        if (m_prefs->isOpen())
            m_prefs->showToast(text);
    });
    // Quit's Discard Changes? answered: Discard lets the main window close
    // again; Cancel keeps the application.
    connect(m_contacts.get(), &ContactsBridge::quitAnswered, this, [this](bool ok) {
        if (ok)
            emit closeWanted();
    });
}

void MailApp::closeContacts() {
    if (m_contacts && m_contacts->windowOpen())
        m_contacts->action(QStringLiteral("close"));
    if (m_contactsWindow)
        m_contactsWindow->drop();
}

void MailApp::openContacts() {
    if (m_contacts)
        m_contacts->open();
}

// addresses.go addressMenu: the address's actions, then the contacts
// section (contacts_chips.go refill), its item decided by the lookup.
QVariantList MailApp::addressMenu(const QString &key, const QString &address) const {
    const bool has = !address.trimmed().isEmpty();
    const auto row = [](const QString &id, const QString &label, bool enabled, bool section) {
        return QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("label"), label},
                           {QStringLiteral("depth"), 0},
                           {QStringLiteral("enabled"), enabled},
                           {QStringLiteral("section"), section}};
    };
    QVariantList out{row(QStringLiteral("copy"), Translator::plain(m_catalog.t(QStringLiteral("_Copy Address"))), has, false),
                     row(QStringLiteral("write"), Translator::plain(m_catalog.t(QStringLiteral("_New Message"))), has, false)};
    if (has && m_contacts) {
        const QString text = m_contacts->chipItem(key, address).value(QStringLiteral("text")).toString();
        if (!text.isEmpty())
            out.append(row(QStringLiteral("contact"), text, true, true));
    }
    return out;
}

QString MailApp::runAddressItem(const QString &id, const QString &accountId, const QString &key, const QString &name,
                                const QString &address, const QString &owner) {
    const QString addr = address.trimmed();
    if (addr.isEmpty())
        return QString();
    if (id == QLatin1String("copy")) {
        QGuiApplication::clipboard()->setText(addr);
        return m_catalog.t(QStringLiteral("Address copied"));
    }
    if (id == QLatin1String("write")) {
        // New Message to the address, from the message's account
        // (addresses.go writeAction).
        const QString mailto = QStringLiteral("mailto:") + QString::fromLatin1(QUrl::toPercentEncoding(addr, "@"));
        if (accountId.isEmpty()) {
            m_actions.openMailto(mailto);
            return QString();
        }
        ComposeParams p;
        p.kind = ComposeKind::New;
        p.accountId = accountId;
        p.mailto = mailto;
        m_compose->open(p);
        return QString();
    }
    if (id != QLatin1String("contact") || !m_contacts)
        return QString();
    // What the item does is decided when it is picked (contactsAction).
    const QString item = m_contacts->chipItem(key, addr).value(QStringLiteral("item")).toString();
    if (item == QLatin1String("show"))
        m_contacts->action(QStringLiteral("chipShow"), {{QStringLiteral("id"), key}, {QStringLiteral("address"), addr}});
    else if (item == QLatin1String("add"))
        m_contacts->action(QStringLiteral("chipAdd"), {{QStringLiteral("id"), key},
                                                       {QStringLiteral("address"), addr},
                                                       {QStringLiteral("name"), name},
                                                       {QStringLiteral("accountId"), accountId},
                                                       {QStringLiteral("text"), owner}});
    return QString();
}

void MailApp::showMailSearch(const QString &query) {
    if (query.isEmpty())
        return;
    m_list.setSearchActive(true);
    // The scope for this search only: the stored choice stays the user's.
    m_list.setSearchScope(QStringLiteral("all"), false);
    m_list.setSearchText(query);
    emit presentWanted();
    emit mailSearchWanted(query);
}

void MailApp::openPreferences(const QString &page) {
    m_prefs->open(page);
}

// The settings of an account (reason < 0) or what repairs its sign-in
// (authRequired, authFailed): the mail assistant edits a mail account, a
// Jira account its settings or, for the sign-in, the Jira assistant asking
// for a new token (accountwizard::jiraEditor); the editors of the other
// kinds are not in this build.
void MailApp::editAccount(const QString &accountId, int reason) {
    const Account *a = accountById(accountId);
    if (!a) {
        // Not listed (yet): Preferences has every account.
        openPreferences(QStringLiteral("accounts"));
        return;
    }
    switch (accountwizard::accountEditor(*a)) {
    case accountwizard::Editor::MailWizard:
        break;
    case accountwizard::Editor::Jira:
        if (accountwizard::jiraEditor(ErrorCode(qMax(reason, 0))) == accountwizard::JiraEditor::Token)
            m_jiraWizard->startEdit(*a, ErrorCode(reason));
        else
            m_jiraAccount->open(*a);
        return;
    case accountwizard::Editor::AI:
        // A sign-in problem of an AI provider account is its key: the
        // dialog opens on Replace Key… (GTK's signInAgain).
        m_aiAccount->openEdit(*a, reason >= 0);
        return;
    case accountwizard::Editor::Storage:
        // The web storage assistant in its edit mode: the folder, Sign In
        // Again (also for a refused password).
        m_storage->action(QStringLiteral("open"),
                          {{QStringLiteral("accountId"), a->id}, {QStringLiteral("config"), a->config.raw.toVariantMap()}});
        return;
    default:
        // Omarchy catalog (omarchy/po)
        showToast(m_catalog.t(QStringLiteral("This kind of account is edited in another client for now")));
        return;
    }
    if (reason < 0)
        m_wizard->startEdit(*a);
    else
        m_wizard->startPassword(*a, ErrorCode(reason));
}

QVariantList MailApp::accountStateItems() const {
    QVariantList out;
    const QVariantList rows = m_banners.statusRows();
    for (const QVariant &v : rows) {
        const QVariantMap r = v.toMap();
        QString label = r.value(QStringLiteral("title")).toString();
        const QString detail = r.value(QStringLiteral("detail")).toString();
        if (!detail.isEmpty())
            label += QStringLiteral("  ·  ") + detail;
        const QString failed = r.value(QStringLiteral("failedText")).toString();
        if (!failed.isEmpty())
            label += QStringLiteral("  ·  ") + failed;
        const QString action = r.value(QStringLiteral("actionLabel")).toString();
        if (!action.isEmpty())
            label += QStringLiteral("  →  ") + action;
        const QString kind = r.value(QStringLiteral("action")).toString();
        out.append(QVariantMap{{QStringLiteral("id"), r.value(QStringLiteral("accountId"))},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("enabled"), kind != QLatin1String("none")},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

void MailApp::runAccountState(const QString &accountId) {
    m_banners.runStatusAction(accountId);
}

void MailApp::bannerAction() {
    const QVariantMap b = m_banners.banner();
    if (!b.isEmpty())
        m_banners.activate(b.value(QStringLiteral("kind")).toString());
}

void MailApp::showNotifiedMessage(const QString &accountId, const QString &messageId) {
    emit presentWanted();
    revealMessage(accountId, messageId, true);
}

void MailApp::revealMessage(const QString &accountId, const QString &messageId, bool markSeen) {
    const auto reveal = [this, messageId, markSeen](const MessageSummary &s) {
        const FolderKey key{s.accountId, s.folderId};
        // The list first: the sidebar's move then finds the folder listed.
        m_list.revealMessage(key, messageId, s.threadId);
        m_sidebar.select(key);
        if (!markSeen || s.isSeen())
            return;
        if (m_list.summary(messageId)) {
            m_actions.setSeen({messageId}, true);
            return;
        }
        // Not listed yet: the daemon marks it, and the list reads it so.
        const QStringList seen{QString::fromLatin1(flag::Seen)};
        m_connection->client()->call(this, QString::fromLatin1(method::MessageFlag),
                                     messageFlagParams(s.accountId, {messageId}, seen, {}),
                                     [](const CallResult &) {}, ListController::CallTimeoutMs);
    };
    if (const std::optional<MessageSummary> known = m_list.summary(messageId)) {
        reveal(*known);
        return;
    }
    RpcClient *client = m_connection->client();
    client->call(this, QString::fromLatin1(method::MessageGet), messageParams(accountId, messageId),
                 [this, reveal](const CallResult &r) {
                     MessageResult res;
                     if (r.ok && MessageResult::fromJson(r.result, &res))
                         reveal(res.message);
                 },
                 ListController::CallTimeoutMs);
}

MailApp::~MailApp() {
    shutdown();
    if (webview::LockedWeb *web = webview::LockedWeb::existing())
        web->setPartResolver(nullptr);
}

void MailApp::expose(QQmlContext *context) {
    // The reader's enums by name (Reader.Html, Reader.To) for the window.
    static const int registered = qmlRegisterUncreatableType<ReaderController>(
        "Malachi", 1, 0, "Reader", QStringLiteral("the reader is the application's"));
    Q_UNUSED(registered);
    context->setContextProperty(QStringLiteral("mail"), this);
    context->setContextProperty(QStringLiteral("settings"), &m_settings);
    context->setContextProperty(QStringLiteral("actionStyle"), &m_actionStyle);
    context->setContextProperty(QStringLiteral("sidebar"), &m_sidebar);
    context->setContextProperty(QStringLiteral("mailbox"), &m_mailbox);
    context->setContextProperty(QStringLiteral("list"), &m_list);
    context->setContextProperty(QStringLiteral("messages"), &m_messages);
    context->setContextProperty(QStringLiteral("actions"), &m_actions);
    context->setContextProperty(QStringLiteral("waitingDrafts"), &m_waiting);
    context->setContextProperty(QStringLiteral("reader"), m_reader.get());
    context->setContextProperty(QStringLiteral("quickReply"), &m_quick);
    context->setContextProperty(QStringLiteral("conversation"), m_conv.get());
    context->setContextProperty(QStringLiteral("issues"), m_issues.get());
    context->setContextProperty(QStringLiteral("issueCard"), m_issueCard.get());
    context->setContextProperty(QStringLiteral("webGate"), &m_webGate);
    context->setContextProperty(QStringLiteral("calendar"), m_calendar.get());
    context->setContextProperty(QStringLiteral("board"), m_board.get());
    context->setContextProperty(QStringLiteral("boardReplies"), m_boardReplies.get());
    context->setContextProperty(QStringLiteral("assistant"), m_assistant.get());
    context->setContextProperty(QStringLiteral("signatures"), m_signatures.get());
    context->setContextProperty(QStringLiteral("bulkmail"), m_bulk.get());
    context->setContextProperty(QStringLiteral("rules"), m_rules.get());
    context->setContextProperty(QStringLiteral("webStorage"), m_storage.get());
    context->setContextProperty(QStringLiteral("syncGroup"), m_sync.get());
    context->setContextProperty(QStringLiteral("contacts"), m_contacts.get());
    m_engine = context->engine();
    m_compose->setEngine(context->engine());
    m_windows->setEngine(context->engine());
    // The assistant's pages by name (AccountWizard.Servers).
    static const int wizardType = qmlRegisterUncreatableType<AccountWizard>(
        "Malachi", 1, 0, "AccountWizard", QStringLiteral("the assistant is the application's"));
    Q_UNUSED(wizardType);
    context->setContextProperty(QStringLiteral("banners"), &m_banners);
    m_wizard->setEngine(context->engine());
    m_prefs->setEngine(context->engine());
    m_jiraWizard->setEngine(context->engine());
    m_jiraAccount->setEngine(context->engine());
    m_aiAccount->setEngine(context->engine());
    m_chatgpt->setEngine(context->engine());
    m_signatureWindow->setEngine(context->engine());
    m_ruleWindow->setEngine(context->engine());
    m_contactsWindow->setEngine(context->engine());
}

QQuickWindow *MailApp::composeWindow() const {
    const QList<ComposeHost *> hosts = m_compose->hosts();
    for (auto it = hosts.crbegin(); it != hosts.crend(); ++it) {
        if ((*it)->window())
            return (*it)->window();
    }
    return nullptr;
}

QQuickWindow *MailApp::messageWindow() const {
    const QList<MessageWindowHost *> hosts = m_windows->hosts();
    for (auto it = hosts.crbegin(); it != hosts.crend(); ++it) {
        if ((*it)->window())
            return (*it)->window();
    }
    return nullptr;
}

bool MailApp::lookConversation(bool chat) {
    if (m_settings.conversationChatLayout() != chat)
        m_settings.setConversationChatLayout(chat);
    if (!m_settings.groupByConversation()) {
        m_settings.setGroupByConversation(true);
        return false;
    }
    for (int i = 0; i < int(m_list.items().size()); ++i) {
        const std::optional<ListRow> row = m_list.rowOf(i);
        if (row && rowShowsConversation(*row) && row->summary.messageCount >= 2) {
            m_list.select(i);
            return true;
        }
    }
    return false;
}

bool MailApp::lookMessageWindow() {
    const std::optional<ListRow> row = m_list.selectedRow();
    if (!row || pendingdraft::is(row->message.id))
        return false;
    m_windows->open(row->message.id);
    return true;
}

void MailApp::shutdown() {
    if (m_closed)
        return;
    m_closed = true;
    // The compose windows go with the run; what was typed since the last
    // autosave is asked about when the main window closes (requestClose),
    // not here.
    m_compose->shutdown();
    m_windows->shutdown();
    closeContacts();
    // The message windows' views go one a frame, then the windows; the
    // event loop has ended by now, so the gate runs on its own.
    m_webGate.drain(3000);
    m_conv->clear();
    // The files written for opening do not outlive the run
    // (ui/internal/attachment: the directory is cleared at start and end).
    m_reader->clear();
    m_reader->sweepOpenedAttachments();
    m_openRun.reset(); // the run directory and its lock
}

void MailApp::retranslate() {
    // The calendar's catalog first: the rows' invitation pills and preview
    // lines are its texts, and its own slot of Translator::changed runs
    // after this one.
    if (m_calendar)
        m_calendar->updateCatalog();
    m_catalog = m_translator->catalog();
    m_reader->setCatalog(m_catalog);
    m_waiting.setCatalog(&m_catalog);
    m_issues->retranslate();
    m_conv->retranslate();
    m_windows->retranslate();
    m_messages.setLocale(Translator::formatLocale(m_translator->language()));
    m_list.refreshRows();
    updateStatus();
    emit questionChanged();
    emit actionKeysChanged();
    updateBanners();
    m_banners.setLocale(Translator::formatLocale(m_translator->language()));
}

// --- status ---------------------------------------------------------------------

void MailApp::updateStatus() {
    const QDateTime now = m_options.clock ? m_options.clock() : QDateTime::currentDateTime();
    const auto folderName = [this](const QString &account, const QString &folder) {
        const Folder *f = m_mailbox.folder(FolderKey{account, folder});
        return f ? malachi::folderTitle(m_catalog, *f) : QString();
    };
    const syncstatus::Line sync = syncstatus::text(m_catalog, Translator::formatLocale(m_translator->language()),
                                                   m_mailbox.syncStates(), m_mailbox.accounts(), folderName, now);
    syncstatus::Line line = syncstatus::windowLine(m_catalog, m_connection->view(), m_mailbox.isSyncFailed(), sync);
    if (m_connection->reason() == QLatin1String(Connection::ReasonSocketPath)) {
        // Omarchy catalog (omarchy/po)
        line.text = m_catalog.t(QStringLiteral(
            "Backend unavailable: the socket path is too long (set MALACHI_SOCKET to a shorter path)"));
    } else if (m_connection->view().state == ConnectionView::State::Connected && !m_mailbox.isSyncFailed()
               && !m_mailbox.isSyncKnown()) {
        line = {m_catalog.t(QStringLiteral("Loading…")), false};
    }
    if (line.text == m_statusText && line.spinning == m_statusBusy)
        return;
    m_statusText = line.text;
    m_statusBusy = line.spinning;
    emit statusChanged();
}

// --- the sidebar -----------------------------------------------------------------

void MailApp::syncList() {
    m_list.setMailbox(m_mailbox.accounts(), m_mailbox.folders());
    sidebarMoved();
    updateStatus();
    // The folders were read: what left an outbox was sent (trackOutbox),
    // and whatever depends on the accounts follows.
    m_actions.trackOutboxes();
    m_quick.refresh();
    m_compose->accountsChanged();
    updateBanners();
    // The drafts an assistant left are asked for once the accounts are
    // known, and again when they change.
    QStringList ids;
    for (const Account &a : m_mailbox.accounts())
        ids.append(a.id);
    m_waiting.setAccounts(ids);
}

// Several drafts an assistant left: Mail shows the Drafts folder of the
// newest one's account (waiting_drafts.go openWaitingDrafts).
void MailApp::showDraftsFolder(const QString &accountId) {
    const std::optional<Folder> drafts = m_list.state().folderByRole(accountId, FolderRole::Drafts);
    if (!drafts)
        return;
    const FolderKey key{accountId, drafts->id};
    // The sidebar's move lists it; a row the sidebar does not show (a
    // folded account) is listed all the same.
    if (!m_sidebar.select(key) && m_list.selectedFolder() != key)
        m_list.selectFolder(key.account, key.folder);
    emit draftsFolderShown();
}

// The list follows the sidebar's selection. It is told only when that is
// another folder than the one it has: the rows are rebuilt for every
// change of a count (a message read, new mail), which moves nothing, and
// selecting a folder ends a search and drops the selection.
void MailApp::sidebarMoved() {
    if (m_sidebar.currentRow() < 0)
        return;
    const FolderKey key = m_sidebar.currentUnified()
                              ? unified::key()
                              : FolderKey{m_sidebar.currentAccountId(), m_sidebar.currentFolderId()};
    if (m_notifier)
        m_notifier->setSelectedFolder(key);
    m_banners.setSelectedAccount(m_sidebar.currentUnified() ? QString() : key.account);
    if (key == m_list.selectedFolder())
        return;
    m_list.selectFolder(key.account, key.folder);
}

void MailApp::activateSidebarRow(int row) {
    const FolderEntry *e = m_sidebar.entryAt(row);
    if (!e)
        return;
    if (e->header) {
        if (e->favourite)
            m_mailbox.setFavouritesCollapsed(!e->collapsed);
        else
            m_mailbox.setAccountCollapsed(e->account.id, !e->collapsed);
        return;
    }
    m_sidebar.select(row);
}

void MailApp::foldCurrentFolder(bool collapsed) {
    const FolderEntry *e = m_sidebar.entryAt(m_sidebar.currentRow());
    if (!e || e->header || e->favourite || !e->hasChildren || e->collapsed == collapsed)
        return;
    m_mailbox.setFolderCollapsed(e->key(), collapsed);
}

QVariantList MailApp::sidebarMenu(int row) const {
    const FolderEntry *e = m_sidebar.entryAt(row);
    if (!e)
        return {};
    if (e->header) {
        return flat(e->favourite ? m_actions.favouritesMenu(e->collapsed) : m_actions.accountMenu(true, e->collapsed));
    }
    if (e->unified)
        return flat(m_actions.accountMenu(false, false));
    const bool foldable = !e->favourite && e->hasChildren;
    return flat(m_actions.folderMenu(e->account.id, e->folder.id, foldable, e->collapsed,
                                     m_mailbox.isFavourite(e->key())));
}

QString MailApp::sidebarTitle(const FolderEntry &entry) const {
    if (entry.header)
        return entry.favourite ? m_catalog.t(QStringLiteral("Favourites")) : foldertree::accountLabel(entry.account);
    return malachi::folderTitle(m_catalog, entry.folder);
}

QString MailApp::sidebarMenuTitle(int row) const {
    const FolderEntry *e = m_sidebar.entryAt(row);
    return e ? sidebarTitle(*e) : QString();
}

QString MailApp::folderTitle(const QString &accountId, const QString &folderId) const {
    const Folder *f = m_mailbox.folder(FolderKey{accountId, folderId});
    return f ? malachi::folderTitle(m_catalog, *f) : QString();
}

void MailApp::runSidebarItem(int row, const QString &id) {
    const FolderEntry *found = m_sidebar.entryAt(row);
    if (!found)
        return;
    const FolderEntry e = *found; // the rows may be rebuilt under the action
    if (id == QLatin1String("checkMail")) {
        if (e.unified || (e.header && e.favourite))
            m_actions.checkMail();
        else if (e.header)
            m_actions.checkAccount(e.account.id);
        else
            m_actions.checkFolder(e.account.id, e.folder.id);
    } else if (id == QLatin1String("markAllRead")) {
        m_actions.markFolderRead(e.account.id, e.folder.id);
    } else if (id == QLatin1String("empty")) {
        m_actions.emptyFolder(e.account.id, e.folder.id);
    } else if (id == QLatin1String("applyRules")) {
        // Apply Rules… (rules_menus.go): the question names the folder as
        // the sidebar does.
        if (!e.header && !e.unified)
            m_rules->action(QStringLiteral("apply"), {{QStringLiteral("accountId"), e.account.id},
                                                     {QStringLiteral("folderId"), e.folder.id},
                                                     {QStringLiteral("folderName"), sidebarTitle(e)}});
    } else if (id == QLatin1String("favourite")) {
        m_mailbox.setFavourite(e.key(), !m_mailbox.isFavourite(e.key()));
    } else if (id == QLatin1String("fold")) {
        if (!e.header)
            m_mailbox.setFolderCollapsed(e.key(), !e.collapsed);
        else if (e.favourite)
            m_mailbox.setFavouritesCollapsed(!e.collapsed);
        else
            m_mailbox.setAccountCollapsed(e.account.id, !e.collapsed);
    }
}

// --- the message list -------------------------------------------------------------

int MailApp::cursorIndex() const {
    if (m_cursorKey.isNull())
        return -1;
    return m_list.indexOfKey(m_cursorKey);
}

void MailApp::setCursor(int index) {
    const QList<ListController::Item> &items = m_list.items();
    if (index < 0 || index >= items.size() || !items.at(index).isRow()) {
        index = -1;
    } else {
        m_cursorKey = items.at(index).key;
    }
    if (index == m_cursor)
        return;
    m_cursor = index;
    emit cursorChanged();
}

// The row `delta` rows from `from`, headings and the load-more row passed
// over; `from` itself when there is none that way. From nowhere, the first
// row going down and the last going up.
int MailApp::stepFrom(int from, int delta) const {
    const QList<ListController::Item> &items = m_list.items();
    const int step = delta < 0 ? -1 : 1;
    int at = from;
    if (at < 0 || at >= items.size())
        at = step > 0 ? -1 : int(items.size());
    int found = from >= 0 && from < items.size() ? from : -1;
    for (int left = qAbs(delta); left > 0; --left) {
        int next = at + step;
        while (next >= 0 && next < items.size() && !items.at(next).isRow())
            next += step;
        if (next < 0 || next >= items.size())
            break;
        at = found = next;
    }
    return found;
}

void MailApp::selectionMoved() {
    const int count = m_list.selectedCount();
    if (count == 1) {
        if (const std::optional<ListRow> row = m_list.selectedRow())
            setCursor(m_list.indexOfKey(row->key));
    } else if (count == 0) {
        setCursor(cursorIndex());
    }

    const QString page = count == 0 ? QStringLiteral("none") : count == 1 ? QStringLiteral("message") : QStringLiteral("several");
    if (page != m_readerPage) {
        m_readerPage = page;
        emit readerPageChanged();
    }
    updateBanners();
    if (count != 1 || !m_readerVisible) {
        if (count != 1)
            m_reader->clear();
        m_conv->clear();
        m_quick.showNothing();
        return;
    }
    const std::optional<ListRow> row = m_list.selectedRow();
    if (!row) {
        m_conv->clear();
        m_quick.showNothing();
        return;
    }
    // A conversation's row shows the conversation (conversation_host.go):
    // the quick reply then answers its target, under the chat only.
    if (m_conv->showSelection()) {
        m_reader->clear();
        feedConversationReply();
        return;
    }
    // The bar stands under the message the pane shows.
    m_quick.showMessage(row->message);
    // A pending draft's row (core/pendingdraft.h): its headers and plain
    // text, nothing fetched and nothing marked read.
    if (const std::optional<Draft> d = m_list.pendingDraft(row->message.id)) {
        const pendingdraft::Reading r = pendingdraft::message(*d, row->message);
        m_reader->showLocal(r.message, r.body);
        return;
    }
    if (m_reader->state() != ReaderController::State::Empty && m_reader->messageId() == row->message.id
        && m_reader->accountId() == row->message.accountId)
        return;
    m_reader->show(row->message, true);
}

// quick_reply.go updateQuickReply for a conversation: its input (the
// target and its actions), or an empty model while the members are on
// their way; shown only under the chat.
void MailApp::feedConversationReply() {
    if (!m_conv->shown())
        return;
    const std::optional<convview::ConversationController::QuickReplyInput> in = m_conv->controller()->quickReplyInput();
    m_quick.showConversation(m_conv->account(), m_conv->rawThread(), in ? in->model : conversation::Model(),
                             in ? in->actions : capabilities::Actions(), in ? in->account : Account(), m_conv->chat());
}

void MailApp::setReaderVisible(bool visible) {
    if (visible == m_readerVisible)
        return;
    m_readerVisible = visible;
    emit readerVisibleChanged();
    if (visible) {
        selectionMoved();
    } else {
        m_reader->clear();
        m_conv->clear();
        m_quick.showNothing();
    }
}

QString MailApp::partPrefix() const {
    if (m_reader->messageId().isEmpty())
        return QString();
    return m_reader->accountId() + QLatin1Char('/') + m_reader->messageId() + QLatin1Char('/');
}

void MailApp::activateRow(int index) {
    const QList<ListController::Item> &items = m_list.items();
    if (index < 0 || index >= items.size())
        return;
    switch (items.at(index).kind) {
    case ListController::ItemKind::DateHeader:
        m_list.toggleDateGroup(index);
        return;
    case ListController::ItemKind::LoadMore:
        m_list.loadMore();
        return;
    default:
        break;
    }
    m_list.select(index);
    setCursor(index);
}

void MailApp::toggleRow(int index) {
    if (!m_list.rowOf(index))
        return;
    m_list.toggleSelected(index);
    setCursor(index);
}

void MailApp::extendTo(int index) {
    if (!m_list.rowOf(index))
        return;
    m_list.extendSelection(index);
    setCursor(index);
}

void MailApp::unstarRow(int index) {
    const std::optional<ListRow> row = m_list.rowOf(index);
    if (!row)
        return;
    // A folded conversation's members may not all be known yet: they are
    // fetched first, as an action on the selection does (selectedIds).
    bool known = false;
    const QStringList ids = m_list.state().rowIds(*row, &known);
    if (known) {
        m_actions.setFlagged(ids, false);
        return;
    }
    const ListRow r = *row;
    m_list.ensureMembers(r.key.thread, [this, r] {
        bool all = false;
        const QStringList members = m_list.state().rowIds(r, &all);
        if (all)
            m_actions.setFlagged(members, false);
    });
}

void MailApp::moveCursor(int delta) {
    const int target = stepFrom(m_cursor, delta);
    if (target < 0)
        return;
    if (target == m_cursor && delta > 0 && m_list.canLoadMore() && !m_list.isLoadingMore()) {
        // The end of what is loaded: the next page, as the row under the
        // last message offers.
        m_list.loadMore();
        return;
    }
    m_list.select(target);
    setCursor(target);
}

void MailApp::extendCursor(int delta) {
    const int target = stepFrom(m_cursor, delta);
    if (target < 0)
        return;
    if (m_list.selectedCount() == 0)
        m_list.select(target);
    else
        m_list.extendSelection(target);
    setCursor(target);
}

void MailApp::toggleCursor() {
    if (m_cursor < 0)
        return;
    m_list.toggleSelected(m_cursor);
}

// Unfold and fold: the conversation under the cursor when the row is one,
// otherwise the folder on show when it has folders of its own.
void MailApp::expandCursor() {
    const std::optional<ListRow> row = m_list.rowOf(m_cursor);
    if (row && (row->thread || row->member)) {
        if (row->thread && !row->expanded)
            m_list.toggleThread(row->key.thread);
        return;
    }
    foldCurrentFolder(false);
}

void MailApp::collapseCursor() {
    const std::optional<ListRow> row = m_list.rowOf(m_cursor);
    if (row && row->thread) {
        if (row->expanded)
            m_list.toggleThread(row->key.thread);
        return;
    }
    if (row && row->member) {
        const int parent = m_list.indexOfKey(ListKey{row->key.thread, QString()});
        if (parent >= 0) {
            m_list.select(parent);
            setCursor(parent);
        }
        return;
    }
    foldCurrentFolder(true);
}

void MailApp::cycleFilter() {
    const QString f = m_list.filter();
    m_list.setFilter(f == QLatin1String(messagefilter::All)      ? QString::fromLatin1(messagefilter::Unread)
                     : f == QLatin1String(messagefilter::Unread) ? QString::fromLatin1(messagefilter::Flagged)
                                                                 : QString::fromLatin1(messagefilter::All));
}

void MailApp::cycleSearchScope() {
    const QString s = m_list.searchScope();
    m_list.setSearchScope(s == QLatin1String("folder") ? QStringLiteral("account")
                          : s == QLatin1String("account") ? QStringLiteral("all") : QStringLiteral("folder"));
}

void MailApp::toggleGrouping() {
    m_settings.setGroupByConversation(!m_settings.groupByConversation());
}

void MailApp::closeSearch() {
    m_list.setSearchActive(false);
}

// --- menus ----------------------------------------------------------------------

QVariantList MailApp::messageMenu() const {
    // Open in New Window (Edit for a draft): every selected message in a
    // window of its own.
    const QVariantList out = flat(m_actions.messageMenu());
    return out;
}

void MailApp::runMessageItem(const QString &id) {
    if (id == QLatin1String("markRead"))
        m_actions.markRead();
    else if (id == QLatin1String("markUnread"))
        m_actions.markUnread();
    else if (id == QLatin1String("toggleFlag"))
        m_actions.toggleFlag();
    else if (id == QLatin1String("archive"))
        m_actions.archive();
    else if (id == QLatin1String("junk"))
        m_actions.junk();
    else if (id == QLatin1String("trash"))
        m_actions.trash();
    else if (id == QLatin1String("reply"))
        m_actions.reply();
    else if (id == QLatin1String("replyAll"))
        m_actions.replyAll();
    else if (id == QLatin1String("forward"))
        m_actions.forward();
    else if (id == QLatin1String("open"))
        m_actions.openSelection();
    else if (id == QLatin1String("createRule"))
        createRuleFromMessage();
    else if (id == QLatin1String("createTask"))
        createTaskFromMessage();
    else if (id == QLatin1String("print"))
        print(QStringLiteral("mail"));
}

bool MailApp::createRuleFromMessage() {
    const QVariantMap message = m_actions.ruleMessage();
    if (message.isEmpty())
        return false;
    return m_rules->action(QStringLiteral("createFromMessage"), {{QStringLiteral("message"), message}});
}

// Create Task… (docs/plans/tasks.md U15): New Task prefilled from the one
// selected message (tasks.FromMessage in the Go bridge); its title is the
// subject, selected, and the message a removable link.
bool MailApp::createTaskFromMessage() {
    const QVariantMap message = m_actions.taskMessage();
    if (message.isEmpty() || !m_calendar)
        return false;
    return m_calendar->action(QStringLiteral("taskCreateFromMessage"),
                              {{QStringLiteral("account"), message.value(QStringLiteral("accountId"))},
                               {QStringLiteral("messageId"), message.value(QStringLiteral("messageId"))},
                               {QStringLiteral("text"), message.value(QStringLiteral("subject"))}});
}

// --- Print (print.go) ----------------------------------------------------------------

// printRows of the GTK window: the selection's count while it allows
// actions (setMessageActionsSensitive).
int MailApp::printRows() const {
    const ActionState s = m_actions.state();
    if (m_list.pendingSelected())
        return 0; // a pending draft's row is no message
    return s.on ? s.count : 0;
}

bool MailApp::printEnabled(const QString &mode, int rows) const {
    return m_print && m_print->enabled(mode, rows);
}

// win.print (printCurrent): in Mail the selection (printSelection: a
// conversation row's folder members, else the row's message), in the
// Calendar its event or day (printCalendar).
bool MailApp::print(const QString &mode) {
    if (!m_print || !printEnabled(mode, printRows()))
        return false;
    QPointer<MailApp> self(this);
    const auto toast = [self](const QString &text) {
        if (self)
            self->showToast(text);
    };
    if (mode == QLatin1String("calendar"))
        return m_print->printCalendar(toast);
    if (mode != QLatin1String("mail"))
        return false;
    m_list.selectedIds([self, toast](const QList<ListRow> &rows, const QStringList &ids) {
        if (!self || !self->m_print || rows.isEmpty())
            return;
        QList<MessageSummary> list;
        for (const QString &id : ids) {
            std::optional<MessageSummary> s = self->m_list.summary(id);
            if (!s) {
                for (const ListRow &r : rows) {
                    if (r.message.id == id) {
                        s = r.message;
                        break;
                    }
                }
            }
            if (s)
                list.append(*s);
        }
        self->m_print->printMessages(list, self->printRoles(list), int(rows.size()), toast);
    });
    return true;
}

// ownRole's input: the role of each message's folder.
QStringList MailApp::printRoles(const QList<MessageSummary> &messages) const {
    QStringList roles;
    for (const MessageSummary &s : messages) {
        const std::optional<Folder> f = m_list.state().folder(FolderKey{s.accountId, s.folderId});
        roles.append(f ? f->roleName : QString());
    }
    return roles;
}

QVariantList MailApp::moveTargets() const {
    QVariantList out;
    const QVariantList targets = m_actions.moveTargets();
    for (const QVariant &v : targets) {
        const QVariantMap t = v.toMap();
        out.append(QVariantMap{{QStringLiteral("id"), t.value(QStringLiteral("folderId"))},
                               {QStringLiteral("label"), t.value(QStringLiteral("label"))},
                               {QStringLiteral("depth"), t.value(QStringLiteral("depth"))},
                               {QStringLiteral("enabled"), t.value(QStringLiteral("enabled"))},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

QVariantList MailApp::attachmentItems() const {
    QVariantList out;
    const QVariantList attachments = m_reader->attachments();
    for (const QVariant &v : attachments) {
        const QVariantMap a = v.toMap();
        QString label = a.value(QStringLiteral("name")).toString();
        const QString size = a.value(QStringLiteral("sizeText")).toString();
        if (!size.isEmpty())
            label += QStringLiteral("  ·  ") + size;
        // A handle, not a position: the rows may outlive the message they
        // were made for, and then name nothing.
        out.append(QVariantMap{{QStringLiteral("id"), m_reader->attachmentHandle(a.value(QStringLiteral("index")).toInt())},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("enabled"), a.value(QStringLiteral("enabled"))},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

// The main window's Assistant menu (assistant.go Menu, the GTK window's
// assistantMenuCounting with unread): the message actions while rows are
// selected and none of them is in the Outbox (syncAssistantActions),
// Summarize Unread while the folder in the sidebar can be summarised
// (canSummarizeUnread: a folder of an account, not the Outbox, no search
// in its place).
QVariantMap MailApp::assistantMenu() const {
    if (!m_assistant)
        return {};
    const QList<ListRow> rows = m_list.selectedRows();
    bool messages = !rows.isEmpty();
    // A pending draft's row is no message (core/pendingdraft.h).
    for (const ListRow &r : rows)
        messages = messages && !m_list.state().inOutbox(r.message) && !pendingdraft::is(r.message.id);
    const FolderKey k = m_list.selectedFolder();
    const bool unread = !k.account.isEmpty() && !k.folder.isEmpty() && !m_list.isSearchActive()
                        && m_list.state().folderRole(k) != FolderRole::Outbox;
    return m_assistant->menu({{QStringLiteral("count"), int(rows.size())},
                              {QStringLiteral("messages"), messages},
                              {QStringLiteral("unread"), true},
                              {QStringLiteral("unreadEnabled"), unread}});
}

// A row of it (askAssistant, summarizeUnread): a message action on the
// messages the selected rows stand for (a conversation's members fetched
// first when not known), newest first; Summarize Unread on the folder in
// the sidebar; the rest as it is.
void MailApp::runAssistant(const QString &item) {
    if (!m_assistant)
        return;
    const QString pick = QStringLiteral("pick");
    if (item == QLatin1String("unread")) {
        const FolderKey k = m_list.selectedFolder();
        if (k.account.isEmpty() || k.folder.isEmpty() || m_list.isSearchActive()
            || m_list.state().folderRole(k) == FolderRole::Outbox)
            return;
        m_assistant->action(pick, {{QStringLiteral("item"), item},
                                   {QStringLiteral("account"), k.account},
                                   {QStringLiteral("folder"), k.folder}});
        return;
    }
    if (!item.startsWith(QLatin1String("act:"))) {
        m_assistant->action(pick, {{QStringLiteral("item"), item}});
        return;
    }
    QPointer<MailApp> self(this);
    m_list.selectedIds([self, item, pick](const QList<ListRow> &rows, const QStringList &ids) {
        if (!self || !self->m_assistant || rows.isEmpty())
            return;
        for (const ListRow &r : rows) {
            if (self->m_list.state().inOutbox(r.message) || pendingdraft::is(r.message.id))
                return;
        }
        // The subject and thread the panel's context names (In App): the
        // conversation's or the message's; for several rows "N selected".
        const ListRow &first = rows.first();
        QString subject = self->m_list.selectedText();
        QString thread;
        if (rows.size() == 1) {
            subject = first.thread && !first.summary.subject.isEmpty() ? first.summary.subject : first.message.subject;
            thread = first.message.threadId;
        }
        self->m_assistant->action(pick, {{QStringLiteral("item"), item},
                                         {QStringLiteral("account"), first.message.accountId},
                                         {QStringLiteral("ids"), self->newestFirst(rows, ids)},
                                         {QStringLiteral("count"), int(rows.size())},
                                         {QStringLiteral("subject"), subject},
                                         {QStringLiteral("thread"), thread}});
    });
}

// Newest first (newestFirstIDs, a conversation's newestFirst): by the
// dates of the messages the rows stand for.
QStringList MailApp::newestFirst(const QList<ListRow> &rows, const QStringList &ids) const {
    QHash<QString, QDateTime> dates;
    for (const ListRow &r : rows) {
        for (const MessageSummary &m : m_list.state().rowMessages(r))
            dates.insert(m.id, m.date);
        dates.insert(r.message.id, r.message.date);
    }
    QStringList ordered = ids;
    std::stable_sort(ordered.begin(), ordered.end(),
                     [&dates](const QString &a, const QString &b) { return dates.value(a) > dates.value(b); });
    return ordered;
}

// The list's selection as the panel's context (assistant_panel.go
// selectionContext, selection.go severalContext): one message; a
// conversation's members newest first, or its newest message standing for
// it while they are not known (partial); several rows' messages with "N
// selected". Nothing for no selection or one of the Outbox. With it the
// folder Summarize Unread in This Folder acts on (canSummarizeUnread).
QVariantMap MailApp::assistantContext() const {
    const FolderKey k = m_list.selectedFolder();
    const bool folderOk = !k.account.isEmpty() && !k.folder.isEmpty() && !m_list.isSearchActive()
                          && m_list.state().folderRole(k) != FolderRole::Outbox;
    QVariantMap out{{QStringLiteral("folderAccount"), k.account},
                    {QStringLiteral("folder"), k.folder},
                    {QStringLiteral("folderOk"), folderOk}};
    const QList<ListRow> rows = m_list.selectedRows();
    if (rows.isEmpty())
        return out;
    for (const ListRow &r : rows) {
        if (m_list.state().inOutbox(r.message) || pendingdraft::is(r.message.id))
            return out;
    }
    QStringList ids;
    int count = 0;
    bool partial = false;
    for (const ListRow &r : rows) {
        bool known = false;
        const QStringList got = m_list.state().rowIds(r, &known);
        if (known && !got.isEmpty()) {
            ids += got;
            count += int(got.size());
        } else {
            ids.append(r.message.id);
            count += std::max(r.summary.messageCount, r.thread && rows.size() == 1 ? 2 : 1);
            partial = true;
        }
    }
    const ListRow &first = rows.first();
    QString subject = m_list.selectedText();
    QString thread;
    if (rows.size() == 1) {
        subject = first.thread && !first.summary.subject.isEmpty() ? first.summary.subject : first.message.subject;
        thread = first.message.threadId;
    }
    out.insert(QStringLiteral("account"), first.message.accountId);
    out.insert(QStringLiteral("ids"), newestFirst(rows, ids));
    out.insert(QStringLiteral("count"), count);
    out.insert(QStringLiteral("partial"), partial);
    out.insert(QStringLiteral("subject"), subject);
    out.insert(QStringLiteral("thread"), thread);
    return out;
}

// The panel follows the list's selection (followSelection); nothing is
// sent when the context did not change.
void MailApp::followAssistantSelection() {
    if (!m_assistant)
        return;
    const QVariantMap context = assistantContext();
    if (context == m_assistantContext)
        return;
    // Kept only once a panel took it (none before attach, nor without a
    // daemon).
    if (m_assistant->action(QStringLiteral("panelContext"), context))
        m_assistantContext = context;
}

// The members of a folded conversation, or of several rows, the panel's
// question is about (assistant_panel.go resolve): asked for while the
// selection is still what the context stands for; otherwise (no ids) the
// context's own selection.
void MailApp::resolveAssistantContext(int token, const QString &account, const QStringList &ids) {
    QPointer<MailApp> self(this);
    auto answer = [self, token, account](const QStringList &members) {
        if (self && self->m_assistant)
            self->m_assistant->action(QStringLiteral("panelResolved"), {{QStringLiteral("token"), token},
                                                                         {QStringLiteral("account"), account},
                                                                         {QStringLiteral("ids"), members}});
    };
    const QList<ListRow> rows = m_list.selectedRows();
    const bool several = rows.size() > 1;
    const bool folded = rows.size() == 1 && rows.first().thread && rows.first().message.accountId == account
                        && !ids.isEmpty() && ids.first() == rows.first().message.id;
    if ((!several || rows.first().message.accountId != account) && !folded) {
        answer({});
        return;
    }
    m_list.selectedIds([self, answer, account](const QList<ListRow> &rs, const QStringList &members) {
        if (!self || rs.isEmpty() || rs.first().message.accountId != account) {
            answer({});
            return;
        }
        answer(self->newestFirst(rs, members));
    });
}

// An attachment's "Ask the Assistant…" (askAboutAttachment): In App asks
// in the panel about the part; another target gets the file written.
void MailApp::askAssistantAttachment(const QString &handle) {
    if (!m_assistant)
        return;
    if (!m_assistant->action(QStringLiteral("askAttachment"), m_reader->askRef(handle)))
        m_reader->askHandle(handle);
}

void MailApp::viewAttachedMessage(const QString &handle) {
    m_windows->viewAttached(m_reader.get(), handle, [this](const QString &text) { showToast(text); });
}

bool MailApp::canAskAssistant(const QString &handle) const {
    return m_assistant
           && m_assistant->canAskFile(m_reader->askRef(handle).value(QStringLiteral("contentType")).toString());
}

QString MailApp::keyOf(const QString &id) const {
    return keytable::hint(id.toLatin1().constData());
}

QVariantList MailApp::helpSections() const {
    using keytable::Label;
    using keytable::Section;
    const auto title = [this](Section section) {
        switch (section) {
        case Section::Move:
            // Omarchy catalog (omarchy/po)
            return m_catalog.t(QStringLiteral("Move"));
        case Section::Messages:
            return m_catalog.t(QStringLiteral("Messages"));
        case Section::Reading:
            return m_catalog.t(QStringLiteral("Reading"));
        case Section::Reply:
            // Omarchy catalog (omarchy/po)
            return m_catalog.t(QStringLiteral("Quick reply"));
        case Section::List:
            return m_catalog.t(QStringLiteral("Message List"));
        case Section::General:
            return m_catalog.t(QStringLiteral("General"));
        case Section::Board:
            return m_catalog.t(QStringLiteral("Board"));
        default:
            break; // the other windows' own sheets
        }
        return QString();
    };
    const auto action = [this](const keytable::Entry &e) {
        switch (e.label) {
        case Label::Msgid:
            return Translator::plain(m_catalog.t(QString::fromUtf8(e.text)));
        case Label::LoadImages:
            return Translator::plain(m_reader->loadImagesLabel());
        case Label::TrustSender:
            return Translator::plain(m_reader->trustSenderLabel());
        case Label::DownloadPictures:
            return Translator::plain(m_reader->downloadPicturesLabel());
        case Label::SaveAll:
            return Translator::plain(m_reader->saveAllLabel());
        case Label::Include:
            break;
        }
        return QString();
    };
    QVariantList out;
    for (const Section section :
         {Section::Move, Section::Messages, Section::Reading, Section::Reply, Section::List, Section::General,
          Section::Board}) {
        QVariantList keys;
        for (const keytable::Entry &e : keytable::entries()) {
            if (e.section == section && e.inSheet)
                keys.append(QVariantMap{{QStringLiteral("keys"), QString::fromUtf8(e.shown)}, {QStringLiteral("action"), action(e)}});
        }
        out.append(QVariantMap{{QStringLiteral("title"), title(section)}, {QStringLiteral("keys"), keys}});
    }
    return out;
}

namespace {

// The last action of a list drawn with the icon of id, not its own (the
// glyph of a state: KeyHint.icon).
void withIcon(QVariantList &actions, const QString &id) {
    QVariantMap last = actions.last().toMap();
    last.insert(QStringLiteral("icon"), id);
    actions.last() = last;
}

} // namespace

QVariantList MailApp::actionKeys() const {
    QVariantList out;
    const auto add = [&out](const char *id, const QString &label) {
        out.append(QVariantMap{{QStringLiteral("keys"), keytable::hint(id)},
                               {QStringLiteral("id"), QString::fromLatin1(id)},
                               {QStringLiteral("label"), Translator::plain(label)}});
    };
    const ActionState s = m_actions.state();
    if (m_list.selectedCount() == 0)
        return out;
    if (s.reply)
        add("reply", jira::replyLabel(s.comment, m_catalog));
    if (s.replyAll)
        add("replyAll", m_catalog.t(QStringLiteral("Reply All")));
    if (s.forward)
        add("forward", m_catalog.t(QStringLiteral("Forward")));
    if (s.archive)
        add("archive", m_catalog.t(QStringLiteral("Archive")));
    if (s.trash)
        add("trash", m_actions.trashTooltip());
    if (s.move)
        add("moveTo", m_catalog.t(QStringLiteral("Move To")));
    if (s.junk)
        add("junk", m_catalog.t(QStringLiteral("Mark as Junk")));
    if (s.markRead)
        add("markRead", m_catalog.t(QStringLiteral("Mark as _Read")));
    if (s.markUnread)
        add("markUnread", m_catalog.t(QStringLiteral("Mark as _Unread")));
    if (s.on && s.toggleFlag) {
        add("toggleFlag", s.flagged ? m_catalog.t(QStringLiteral("Unstar")) : m_catalog.t(QStringLiteral("Star")));
        // As an icon the star shows the message's: full while it has one.
        if (!s.flagged)
            withIcon(out, QStringLiteral("unstarred"));
    }
    return out;
}

// --- an issue of a Jira account ------------------------------------------------------

bool MailApp::openTransitions() {
    if (m_readerPage != QLatin1String("message"))
        return false;
    if (m_conv->shown()) {
        const QString key = m_conv->issue().value(QStringLiteral("key")).toString();
        if (m_conv->issue().value(QStringLiteral("busy")).toBool())
            return false;
        return m_issues->openMenu(m_conv->issueSubject(), key);
    }
    if (m_issueCard->card().value(QStringLiteral("busy")).toBool())
        return false;
    return m_issues->openMenu(m_issueCard->subject(), QString());
}

void MailApp::openIssue(const QString &where) {
    const QVariantMap card = where == QLatin1String("conversation") ? m_conv->issue() : m_issueCard->card();
    if (!card.value(QStringLiteral("openable")).toBool())
        return;
    // issue_card.go openKey: only a URL of the account's own site
    // (jira::isIssueUrl decided openable), and here after the question every
    // link asks.
    askLink(card.value(QStringLiteral("url")).toString(), card.value(QStringLiteral("openTooltip")).toString(), QString(),
            m_catalog.t(QStringLiteral("_Cancel")), m_catalog.t(QStringLiteral("_Open Link")));
}

bool MailApp::fitsBody(int px, int room) const {
    return messagewindow::fitsBody(px, room);
}

// --- writing --------------------------------------------------------------------

int MailApp::composeCount() const {
    return m_compose->count();
}

// window.go row-activated (Enter, a double click): a draft opens in the
// compose window, a conversation's row folds or unfolds its thread, any
// other message opens in a window of its own (message_view.go
// openMessage). `open` false keeps to the draft (the narrow window's Enter
// on the list goes to the reading pane instead).
bool MailApp::openSelection(bool open) {
    if (m_list.selectedCount() != 1)
        return false;
    const std::optional<ListRow> row = m_list.selectedRow();
    if (!row)
        return false;
    if (m_list.state().inDrafts(row->message)) {
        m_actions.openSelection();
        return true;
    }
    if (!open)
        return false;
    if (row->thread) {
        m_list.toggleThread(row->key.thread);
        return true;
    }
    m_actions.openSelection();
    return true;
}

bool MailApp::requestClose() {
    if (m_quitting)
        return true;
    if (!m_compose->closeAll())
        return false;
    // The Contacts window's form with changes asks Discard Changes? first
    // (contacts_quit.go ConfirmContactsQuit); its Discard closes again
    // (quitAnswered).
    if (m_contacts && !m_contacts->confirmQuit())
        return false;
    // A quick reply is three calls (draft.create, draft.save,
    // message.send); ending between them leaves a draft nobody is shown
    // and loses the text. Closing waits for the replies on their way, once
    // and no longer than m_closeWaitMs, and closes by itself after. (The
    // other clients do not wait: their quit knows nothing of the bar.)
    if (m_closeWaited || m_quick.sendsInFlight() == 0) {
        // GTK main.go's shutdown: the panel, the one-shot requests and
        // the board's triage and replies end while the connection still
        // stands, and the sessionStop of the daemon's assistant goes out
        // before it closes (WaitAPISessions, at most 2 s). The calls go
        // through this loop, so closing waits for quitReady instead of
        // blocking it.
        if (m_assistant && !m_assistant->quit())
            return false;
        // The message windows go with the main window (nothing in them is
        // unsaved), and so does the Contacts window (its form was asked
        // about above).
        m_windows->shutdown();
        closeContacts();
        return true;
    }
    if (!m_closeWaiting) {
        m_closeWaiting = true;
        // Omarchy catalog (omarchy/po)
        showToast(m_catalog.t(QStringLiteral("Waiting for the reply to be sent…")));
        QTimer::singleShot(m_closeWaitMs, this, [this] { endCloseWait(); });
    }
    return false;
}

void MailApp::endCloseWait() {
    if (!m_closeWaiting)
        return;
    m_closeWaiting = false;
    m_closeWaited = true;
    emit closeWanted();
}

void MailApp::quitNow() {
    m_quitting = true;
    // A window that asked would keep the application (a close event that
    // is refused cancels the quit).
    m_compose->shutdown();
    m_windows->shutdown();
    closeContacts();
    QCoreApplication::quit();
}

QString MailApp::outboxRowText(const QString &state) const {
    OutboxInfo info;
    if (state == QLatin1String("queued"))
        info.state = OutboxState::Queued;
    else if (state == QLatin1String("sending"))
        info.state = OutboxState::Sending;
    else if (state == QLatin1String("failed"))
        return m_catalog.t(QStringLiteral("Failed"));
    else
        return QString();
    return outbox::bannerText(info, m_catalog).title;
}

QVariantList MailApp::quickModeItems() const {
    QVariantList out;
    const QVariantList modes = m_quick.modes();
    for (int i = 0; i < modes.size(); ++i) {
        const QVariantMap mode = modes.at(i).toMap();
        out.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                               {QStringLiteral("label"), Translator::plain(mode.value(QStringLiteral("label")).toString())},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("section"), false}});
    }
    // After the modes, Forward… (the menu of GTK's and macOS's mode
    // button): it opens the compose window at once.
    if (m_quick.canForward()) {
        out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("forward")},
                               {QStringLiteral("label"), Translator::plain(m_quick.forwardLabel())},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

// The banners over the message on show: of the Outbox (the delivery's
// state, Retry after a failure) and of a Drafts folder (Edit).
void MailApp::updateBanners() {
    QString banner, button;
    bool draft = false;
    if (m_list.selectedCount() == 1) {
        if (const std::optional<ListRow> row = m_list.selectedRow()) {
            draft = m_list.state().inDrafts(row->message);
            if (m_list.state().inOutbox(row->message)) {
                // What message.get said, when it did; the row's otherwise.
                std::optional<OutboxInfo> info = row->message.outbox;
                if (const reading::LoadedPtr lm = m_reader->cache().find(row->message.id); lm && lm->msg && lm->msg->outbox)
                    info = lm->msg->outbox;
                const outbox::Banner b = outbox::bannerText(info, m_catalog);
                if (b.shown) {
                    banner = b.title;
                    button = b.button;
                }
            }
        }
    }
    if (banner == m_outboxBanner && button == m_outboxButton && draft == m_draftBanner)
        return;
    m_outboxBanner = banner;
    m_outboxButton = button;
    m_draftBanner = draft;
    emit bannersChanged();
    emit actionKeysChanged();
}

// status.go applySyncState, the outbox's half: an account whose outbox
// counts moved since its last state has its outbox views read again. (Its
// folders are the mailbox's to read again, which it does.)
void MailApp::outboxWatch() {
    const QHash<QString, SyncState> &states = m_mailbox.syncStates();
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        const QPair<int, int> now{it->pendingOutbox, it->failedOutbox};
        const auto seen = m_outboxSeen.constFind(it.key());
        const bool moved = seen != m_outboxSeen.cend() && *seen != now;
        m_outboxSeen.insert(it.key(), now);
        if (moved)
            refreshOutboxViews(it.key());
    }
}

void MailApp::refreshOutboxViews(const QString &accountId) {
    const std::optional<Folder> outbox = m_list.state().folderByRole(accountId, FolderRole::Outbox);
    if (!outbox)
        return;
    if (m_list.selectedFolder() == FolderKey{accountId, outbox->id} && !m_list.isSearchActive())
        m_list.reload();
    if (m_list.selectedCount() != 1)
        return;
    const std::optional<ListRow> row = m_list.selectedRow();
    if (row && row->message.accountId == accountId && row->message.folderId == outbox->id)
        refetchMessage(row->message.id);
}

// message.get again for a message whose state moved at the daemon; what is
// on show follows when it is that message still.
void MailApp::refetchMessage(const QString &id) {
    const std::optional<MessageSummary> s = m_list.summary(id);
    if (!s)
        return;
    m_connection->client()->call(this, QString::fromLatin1(method::MessageGet), messageParams(s->accountId, id),
                                 [this, id](const CallResult &r) {
                                     MessageResult res;
                                     if (!r.ok || !MessageResult::fromJson(r.result, &res))
                                         return;
                                     if (const reading::LoadedPtr lm = m_reader->cache().find(id))
                                         lm->msg = std::make_shared<const Message>(res.message);
                                     if (res.message.outbox && m_list.state().message(id)) {
                                         m_list.state().setOutbox(id, res.message.outbox);
                                         m_list.refreshRows();
                                     }
                                     // The pane shows nothing of a message that the
                                     // delivery changes but its banner.
                                     updateBanners();
                                 });
}

// --- the toast and the question ---------------------------------------------------

void MailApp::setToast(const QString &text, const QString &button, int entry, int seconds) {
    m_toastText = text;
    m_toastButton = button;
    m_toastEntry = entry;
    if (text.isEmpty())
        m_toastTimer.stop();
    else
        m_toastTimer.start(seconds * 1000);
    emit toastChanged();
}

void MailApp::showToast(const QString &text) {
    if (!text.isEmpty())
        setToast(text, QString(), -1, ToastSeconds);
}

void MailApp::toastAction() {
    const int entry = m_toastEntry;
    dismissToast();
    if (entry >= 0)
        m_actions.undoEntry(entry);
}

void MailApp::dismissToast() {
    if (m_toastText.isEmpty())
        return;
    setToast(QString(), QString(), -1, 0);
}

void MailApp::askLink(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
                      const QString &open) {
    if (m_actions.questionOpen())
        m_actions.cancel();
    m_linkOpen = true;
    // ASCII, whatever came: the question shows where the link leads and
    // nothing in the address may reorder or hide a part of it.
    const QString encoded = htmlview::encodedLink(uri);
    if (encoded.isEmpty()) {
        m_linkOpen = false;
        emit questionChanged();
        return;
    }
    m_linkHost = htmlview::linkHost(encoded);
    m_linkUri = encoded;
    m_linkHeading = heading;
    m_linkBody = body;
    m_linkCancel = Translator::plain(cancel);
    m_linkConfirm = Translator::plain(open);
    emit questionChanged();
}

void MailApp::showNotice(const QString &heading, const QString &body) {
    if (questionOpen()) {
        showToast(heading);
        return;
    }
    m_noticeOpen = true;
    m_noticeHeading = heading;
    m_noticeBody = body;
    emit questionChanged();
}

bool MailApp::questionOpen() const {
    return m_noticeOpen || m_linkOpen || m_actions.questionOpen();
}

QString MailApp::questionHeading() const {
    if (m_noticeOpen)
        return m_noticeHeading;
    return m_linkOpen ? m_linkHeading : m_actions.questionHeading();
}

QString MailApp::questionBody() const {
    if (m_noticeOpen)
        return m_noticeBody;
    return m_linkOpen ? m_linkBody : m_actions.questionBody();
}

QString MailApp::questionAddress() const {
    return m_linkOpen && !m_noticeOpen ? m_linkUri : QString();
}

QString MailApp::questionHost() const {
    return m_linkOpen && !m_noticeOpen ? m_linkHost : QString();
}

QString MailApp::questionConfirm() const {
    if (m_noticeOpen)
        return QString();
    return m_linkOpen ? m_linkConfirm : m_actions.questionConfirmText();
}

QString MailApp::questionCancel() const {
    if (m_noticeOpen)
        return Translator::plain(m_catalog.t(QStringLiteral("_Close")));
    return m_linkOpen ? m_linkCancel : Translator::plain(m_catalog.t(QStringLiteral("_Cancel")));
}

QString MailApp::questionConfirmKey() const {
    return keytable::hint("questionConfirm");
}

void MailApp::confirmQuestion() {
    if (m_noticeOpen) {
        m_noticeOpen = false;
        emit questionChanged();
        return;
    }
    if (m_linkOpen) {
        const QString uri = m_linkUri;
        m_linkOpen = false;
        emit questionChanged();
        m_linkConfirmed = true;
        m_reader->confirmLink(uri);
        m_linkConfirmed = false;
        return;
    }
    m_actions.confirm();
}

void MailApp::cancelQuestion() {
    if (m_noticeOpen) {
        m_noticeOpen = false;
        emit questionChanged();
        return;
    }
    if (m_linkOpen) {
        m_linkOpen = false;
        emit questionChanged();
        return;
    }
    m_actions.cancel();
}

bool MailApp::open(const QUrl &url) {
    return m_options.open ? m_options.open(url) : QDesktopServices::openUrl(url);
}

// Folio's quick look (the window of Space in Omarchy's file manager), as
// GTK's preview and macOS's Quick Look: pictures, video, audio, PDF, text
// and archives, and nothing it shows is ever run. Without Folio the caller
// falls back to the default application.
bool MailApp::preview(const QString &path) {
    if (m_options.preview)
        return m_options.preview(path);
    const QString folio = QStandardPaths::findExecutable(QStringLiteral("folio"));
    if (folio.isEmpty())
        return false;
    // The path is absolute (the open directory's), never taken for an option.
    return QProcess::startDetached(folio, {QStringLiteral("preview"), path});
}

// --- small things the window asks ------------------------------------------------

// typing_gate.go focusTakesTyping: an editable text widget takes the keys;
// a read-only one (the body of a message, selectable) does not.
bool MailApp::takesTypingObject(const QObject *item) {
    if (!item)
        return false;
    if (!item->inherits("QQuickTextInput") && !item->inherits("QQuickTextEdit"))
        return false;
    const QVariant readOnly = item->property("readOnly");
    return !(readOnly.isValid() && readOnly.toBool());
}

bool MailApp::takesTyping(QQuickItem *item) const {
    return takesTypingObject(item);
}

QUrl MailApp::saveFolder() const {
    QString folder = m_saveFolder;
    if (folder.isEmpty() || !QFileInfo(folder).isDir())
        folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (folder.isEmpty())
        folder = QDir::homePath();
    return QUrl::fromLocalFile(folder);
}

QString MailApp::attachmentHandle(int index) const {
    return m_reader->attachmentHandle(index);
}

QString MailApp::saveAllHandle() const {
    return m_reader->saveAllHandle();
}

QString MailApp::imageHandle(const QString &cidUrl) const {
    return m_reader->imageHandle(cidUrl);
}

QUrl MailApp::saveFile(const QString &handle) const {
    const QString name = m_reader->handleFileName(handle);
    if (name.isEmpty())
        return QUrl(); // the message of the handle is no longer on show
    return QUrl::fromLocalFile(QDir(saveFolder().toLocalFile()).filePath(name));
}

void MailApp::saveAttachmentTo(const QString &handle, const QUrl &file) {
    if (!file.isLocalFile())
        return;
    if (m_reader->saveHandle(handle, file.toLocalFile()))
        m_saveFolder = QFileInfo(file.toLocalFile()).absolutePath();
}

void MailApp::saveAllTo(const QString &handle, const QUrl &folder) {
    if (!folder.isLocalFile())
        return;
    if (m_reader->saveAllHandle(handle, folder.toLocalFile()))
        m_saveFolder = folder.toLocalFile();
}
