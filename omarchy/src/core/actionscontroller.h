// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The actions on messages and folders of the main window: a port of the
// GTK window's actions.go, undo.go, the outbox's cancel-send rule
// (outbox.go, selection.go cancelSends) and the folder actions of
// context_menus.go. Every action changes the list at once (rows gone,
// flags and folder counts changed), sends one call per account, and puts
// everything back with a toast when the daemon refused.
//
// The daemon does the work: message.flag, message.move, message.delete,
// folder.markRead, folder.empty, sync.trigger. Moves the daemon took can
// be taken back (Undo): message.move of each message to the folder it came
// from.
//
// The core opens no dialog. An action that asks first sets `question`
// (heading, body, the label of the confirming button); the view shows it
// and calls confirm() or cancel(). One question at a time: a new one
// replaces the one still open.
//
// Writing (stage Q2): a port of the GTK window's compose_open.go, drafts.go,
// the forward and open of selection.go, openMessage of message_view.go and
// retryOutbox and trackOutbox of outbox.go. The controller opens no window
// either: it decides what a reply, a forward, a new message or a draft
// opens with (composeRequested, composeparams.h) after the downloads and
// the question GTK has before draft.create, and whoever owns the compose
// sessions tells it how the request ended (composeOpened,
// composeAbandoned).
#pragma once

#include "core/actionrules.h"
#include "core/composeparams.h"
#include "core/contextmenu.h"
#include "core/listcontroller.h"
#include "core/loadedmessage.h"
#include "core/outbox.h"
#include "core/undo.h"

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace malachi {

class ActionsController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool questionOpen READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionHeading READ questionHeading NOTIFY questionChanged)
    Q_PROPERTY(QString questionBody READ questionBody NOTIFY questionChanged)
    // The label of the confirming button as GTK has it, with its mnemonic
    // underscore ("Move to _Trash"), and without.
    Q_PROPERTY(QString questionConfirmLabel READ questionConfirmLabel NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirmText READ questionConfirmText NOTIFY questionChanged)

    // What the selection allows (action_rules.go), for buttons and menus.
    Q_PROPERTY(bool canReply READ canReply NOTIFY availabilityChanged)
    Q_PROPERTY(bool canReplyAll READ canReplyAll NOTIFY availabilityChanged)
    Q_PROPERTY(bool canForward READ canForward NOTIFY availabilityChanged)
    Q_PROPERTY(bool canTrash READ canTrash NOTIFY availabilityChanged)
    Q_PROPERTY(bool canArchive READ canArchive NOTIFY availabilityChanged)
    Q_PROPERTY(bool canJunk READ canJunk NOTIFY availabilityChanged)
    Q_PROPERTY(bool canMove READ canMove NOTIFY availabilityChanged)
    Q_PROPERTY(bool canMarkRead READ canMarkRead NOTIFY availabilityChanged)
    Q_PROPERTY(bool canMarkUnread READ canMarkUnread NOTIFY availabilityChanged)
    Q_PROPERTY(bool canToggleFlag READ canToggleFlag NOTIFY availabilityChanged)
    Q_PROPERTY(bool flagged READ flagged NOTIFY availabilityChanged)
    // An action the account does not offer at all leaves the toolbar.
    Q_PROPERTY(bool offersTrash READ offersTrash NOTIFY availabilityChanged)
    Q_PROPERTY(bool offersArchive READ offersArchive NOTIFY availabilityChanged)
    Q_PROPERTY(bool offersReply READ offersReply NOTIFY availabilityChanged)
    // Reply writes a comment (an issue tracker's account).
    Q_PROPERTY(bool replyIsComment READ replyIsComment NOTIFY availabilityChanged)
    // "Cancel Sending" in the outbox, "Move to Trash" elsewhere.
    Q_PROPERTY(QString trashTooltip READ trashTooltip NOTIFY availabilityChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)

public:
    // The shortcut named on the toast's button; a key name, not translated.
    static constexpr char UndoShortcut[] = "Ctrl+Z";
    // How long the toast of a move stays; Ctrl+Z works after it. Shorter
    // than GTK's 8 s (the owner's choice).
    static constexpr int UndoToastSeconds = 3;

    explicit ActionsController(ListController *list, QObject *parent = nullptr);

    ActionState state() const { return m_list->selectionState(true); }
    bool canReply() const { return state().reply; }
    bool canReplyAll() const { return state().replyAll; }
    bool canForward() const { return state().forward; }
    bool canTrash() const { return state().trash; }
    bool canArchive() const { return state().archive; }
    bool canJunk() const { return state().junk; }
    bool canMove() const { return state().move; }
    bool canMarkRead() const { return state().markRead; }
    bool canMarkUnread() const { return state().markUnread; }
    bool canToggleFlag() const {
        const ActionState s = state();
        return s.on && s.toggleFlag;
    }
    bool flagged() const { return state().flagged; }
    bool offersTrash() const { return state().supported.trash; }
    bool offersArchive() const { return state().supported.archive; }
    bool offersReply() const { return state().supported.reply; }
    bool replyIsComment() const { return state().comment; }
    QString trashTooltip() const;

    // --- on the selection (the toolbar, the menus, the keys)

    Q_INVOKABLE void markRead();
    Q_INVOKABLE void markUnread();
    // Stars every selected message unless all carry a star already.
    Q_INVOKABLE void toggleFlag();
    Q_INVOKABLE void archive();
    Q_INVOKABLE void junk();
    // Move to Trash; in the outbox, cancel the send.
    Q_INVOKABLE void trash();
    Q_INVOKABLE void moveTo(const QString &folderId);

    // --- on given messages

    void setSeen(const QStringList &ids, bool seen);
    void setFlagged(const QStringList &ids, bool on);
    void trashIds(const QStringList &ids, const QString &subject);
    void archiveIds(const QStringList &ids);
    void junkIds(const QStringList &ids, const QString &subject);
    void moveIdsTo(const QStringList &ids, const QString &targetFolderId);

    // --- folders (context_menus.go)

    Q_INVOKABLE void markFolderRead(const QString &accountId, const QString &folderId);
    Q_INVOKABLE void emptyFolder(const QString &accountId, const QString &folderId);
    // Check for new mail: of every account, of one, of one folder (a view
    // of an issue tracker checks its account).
    Q_INVOKABLE void checkMail();
    Q_INVOKABLE void checkAccount(const QString &accountId);
    Q_INVOKABLE void checkFolder(const QString &accountId, const QString &folderId);

    // --- writing (compose_open.go, drafts.go, selection.go)

    // What the reading pane knows, for the line above a quote and for the
    // downloads before a reply or a forward: its cache's entry of a message
    // (null when it has none) and one message.download (the reader's, which
    // joins a download on its way and keeps what it brought). Without them
    // nothing is known of a message but its summary, and the controller
    // calls message.download itself.
    struct Reading {
        std::function<reading::LoadedPtr(const QString &id)> loaded;
        std::function<void(const QString &accountId, const QString &id, std::function<void(const CallError &)> done)> download;
    };
    void setReading(Reading reading) { m_reading = std::move(reading); }

    // The account New Message writes from (NewMessageAccount).
    QString newMessageAccount() const;
    Q_INVOKABLE void newMessage();
    // A mailto: link: a new message the daemon fills in (draft.create's
    // mailto).
    Q_INVOKABLE void openMailto(const QString &uri);
    // Reply, Reply All and Forward of the selection, as the window's
    // actions: off while the selection does not allow them. Forward takes
    // one message, or 2 to selection::MaxForward in one new message.
    Q_INVOKABLE void reply();
    Q_INVOKABLE void replyAll();
    Q_INVOKABLE void forward();
    // Enter or a double click on the selection: each row as openMessage,
    // at most selection::MaxOpen rows.
    Q_INVOKABLE void openSelection();
    // The Edit of the banner over a message of a Drafts folder.
    Q_INVOKABLE void editDraft();
    // A reply or forward of message id (openComposeWith): ownHtml is the
    // user's own text written before the window, opened runs once a window
    // holds it. Nothing for an unknown message or while a window for the
    // message is being prepared.
    void openCompose(ComposeKind kind, const QString &id, const QString &ownHtml = QString(),
                     std::function<void()> opened = nullptr);
    // What sends a reply without a window (the quick-reply bar) needs of
    // the same rules: the line above the quote as openCompose computes it
    // ("" for a message the list does not know), and the download a reply
    // from the compose window would wait for, whatever its outcome (done
    // runs at once when none is needed).
    QString replyAttribution(ComposeKind kind, const QString &id) const;
    void prepareReply(const QString &id, std::function<void()> done);
    // A message of a Drafts folder in the compose window (openDraft).
    void openDraft(const QString &id);
    // The Board's Reply (window/board_actions.go boardReply, compose_open.go
    // openReply): a reply to message id of accountId, or on an account that
    // comments a comment on its issue; person names the sender in the
    // quote's line ("%s wrote:"). One request per message at a time, as
    // the mail's own.
    void openBoardReply(const QString &accountId, const QString &id, bool comment, const QString &person);
    // The draft a case of the Board links (its suggested reply), in the
    // compose window as it is (the session reads it with draft.get).
    void openBoardDraft(const QString &accountId, const QString &draftId);
    // A conversation's draft card's Discard (conversation_draft.go
    // discardThreadDraft): after the question (heading, its yes confirm),
    // draft.delete; notify.draftsChanged takes the card away.
    void discardThreadDraft(const QString &heading, const QString &confirm, const Draft &draft);
    // A pending draft's row (core/pendingdraft.h) to Trash: as
    // discardThreadDraft with the draft card's question, unless raiseDraft
    // brought forward a compose window that edits it.
    void discardPendingDraft(const Draft &draft);
    // Brings forward a compose window that edits the draft; true when one
    // does (ComposeManager::raiseDraft).
    void setRaiseDraft(std::function<bool(const Draft &)> raise) { m_raiseDraft = std::move(raise); }
    // As a double click opens message s: of a Drafts folder in the compose
    // window, any other (one of the Outbox too) in a window of its own.
    void openMessage(const MessageSummary &s);
    // Several messages in one new message, each attached whole
    // (forwardMessages); one request at a time.
    void forwardMessages(const QStringList &ids);
    // How a request of composeRequested ended: a window holds it now, or
    // nothing will open. Either lets the next request for the message
    // through; a request nobody answers is abandoned after
    // ComposeGuardMs.
    Q_INVOKABLE void composeOpened(int requestId);
    Q_INVOKABLE void composeAbandoned(int requestId);
    bool isComposing(const QString &messageId) const { return m_composing.contains(messageId); }
    bool isForwardingMany() const { return m_forwardingMany; }
    static constexpr int ComposeGuardMs = 35000;

    // --- the outbox (outbox.go)

    // Queues the failed message again (outbox.retry); its row and banner
    // say Queued at once.
    Q_INVOKABLE void retryOutbox(const QString &id);
    // The Retry of the banner over the selected message.
    Q_INVOKABLE void retrySelected();
    // The folders of the account were read: what left its outbox without
    // being cancelled here was sent, and a toast says how many.
    void trackOutbox(const QString &accountId);
    // The same for every account the list knows: for whoever hears only
    // that the folders were read again, not whose (an account whose outbox
    // did not move says nothing).
    void trackOutboxes();
    const outbox::Tracker &outboxTracker() const { return m_outbox; }

    // --- menus: groups of {id, label, enabled} (contextmenu::messageItems,
    // folderItems, accountItems) and the Move To targets {folderId, label,
    // depth, enabled}.

    Q_INVOKABLE QVariantList messageMenu() const;
    Q_INVOKABLE QVariantList folderMenu(const QString &accountId, const QString &folderId) const;
    Q_INVOKABLE QVariantList accountMenu() const;
    // The same with what only the sidebar's row knows: whether the row
    // folds and is folded (Fold reads Expand or Collapse), and whether the
    // folder is pinned (Favourite reads Remove from Favourites).
    QVariantList folderMenu(const QString &accountId, const QString &folderId, bool foldable, bool collapsed,
                            bool favourite) const;
    QVariantList accountMenu(bool foldable, bool collapsed) const;
    // The menu of the Favourites heading.
    QVariantList favouritesMenu(bool collapsed) const;
    Q_INVOKABLE QVariantList moveTargets() const;
    contextmenu::MessageState messageMenuState() const;

    // --- the mail rules' items (GTK rules_menus.go)

    // What the rules offer for a menu (app/rulesbridge.h offer, over the
    // Go archive): {accountId, accountKind, folder: {id, role, selectable,
    // virtual}, count} → {createRule, applyRules, applyEnabled}. Unset:
    // neither Create Rule from Message… nor Apply Rules… is offered.
    using RulesOffer = std::function<QVariantMap(const QVariantMap &args)>;
    void setRulesOffer(RulesOffer offer) { m_rulesOffer = std::move(offer); }
    // --- Print (GTK print.go, context_menus.go)

    // Whether count selected rows can be printed now (app/printbridge.h
    // enabled "mail", over the Go archive: at most printing.MaxMessages).
    // Unset: Print… is not offered.
    using PrintOffer = std::function<bool(int count)>;
    void setPrintOffer(PrintOffer offer) { m_printOffer = std::move(offer); }

    // Create Rule from Message…'s message: the one selected row's summary
    // as the API writes what rules.FromMessage reads ({id, accountId,
    // folderId, from, bulk}); empty for none or several.
    QVariantMap ruleMessage() const;

    // --- Tasks (docs/plans/tasks.md U15)

    // Whether this client has tasks (the Go bridge's tasks view). Unset:
    // Create Task… is not offered.
    void setTasksOffered(bool offered) { m_tasksOffered = offered; }
    // Create Task…'s message: the one selected row's {accountId, messageId,
    // subject} (a folded thread's newest message); empty for none, several,
    // the outbox, drafts and a Jira event.
    QVariantMap taskMessage() const;

    // --- Undo (undo.go)

    bool canUndo() const { return m_undo.size() > 0; }
    // Ctrl+Z: the newest move is taken back.
    Q_INVOKABLE void undoLast();
    // The button of a move's toast.
    Q_INVOKABLE void undoEntry(int id);
    const undo::Stack &undoStack() const { return m_undo; }
    // The board's Archive or Delete (undo.go recordBoardUndo): e
    // (undo::fromBoard) goes to the folder of its role and on the stack,
    // with text in the toast of its Undo. Its Undo runs boardUndo
    // (setBoardUndo), not message.move: the board's code puts the case
    // and its messages back.
    void recordBoardUndo(undo::Entry e, const QString &text);
    void setBoardUndo(std::function<void(const undo::Entry &)> boardUndo) { m_boardUndo = std::move(boardUndo); }

    // --- the question

    bool questionOpen() const { return bool(m_proceed); }
    QString questionHeading() const { return m_heading; }
    QString questionBody() const { return m_body; }
    QString questionConfirmLabel() const { return m_confirm; }
    QString questionConfirmText() const;
    Q_INVOKABLE void confirm();
    Q_INVOKABLE void cancel();
    // A question of another part of the window (the board's Delete, the
    // assistant's consent): the same sheet, proceed on its confirm;
    // declined (may be null) on its cancel, or when another question takes
    // the sheet before an answer.
    void askFirst(const QString &heading, const QString &body, const QString &confirm, std::function<void()> proceed,
                  std::function<void()> declined = nullptr) {
        ask(heading, body, confirm, std::move(proceed));
        m_declined = std::move(declined);
    }

signals:
    void questionChanged();
    void availabilityChanged();
    void undoChanged();
    // A move the daemon took: the toast with its Undo button, shown in
    // place of the toast of an earlier move for `seconds`.
    void undoToast(const QString &text, const QString &buttonLabel, int entryId, int seconds);
    // The toast of the last move is outdated.
    void undoToastDismissed();
    // The outbox of the account changed (a send was cancelled): its
    // folders are read again (folders.go onOutboxChanged).
    void outboxChanged(const QString &accountId);
    // A compose window is to open with these (composeparams.h).
    void composeRequested(const malachi::ComposeParams &params);
    // The message is to open in a window of its own (openMessageWindow).
    void messageWindowRequested(const QString &messageId);
    // The outbox state of the message changed here ahead of the daemon
    // (Retry): whatever shows its banner renders it again.
    void outboxStateChanged(const QString &messageId);
    // outbox.retry was refused: the message is read again (message.get)
    // for its true state.
    void outboxRefetchRequested(const QString &messageId);
    // The daemon took a mark as read, a move or a move to Trash of these
    // messages: their desktop notifications are outdated (notify.go
    // withdrawMessages, which the GTK actions call on success).
    void messagesHandled(const QStringList &messageIds);
    // These messages of the account leave the list here (a move, a move
    // to Trash, a send cancelled), before the daemon answered: the windows
    // opened from them close (message_view.go closeMessageWindow, which
    // the GTK actions call where they remove the rows).
    void messagesLeaving(const QString &accountId, const QStringList &messageIds);

private:
    void ask(const QString &heading, const QString &body, const QString &confirm, std::function<void()> proceed);
    void confirmTrash(int n, const QString &subject, std::function<void()> proceed);
    void callThen(const QString &what, const char *method, const QJsonObject &params, std::function<void()> onErr,
                  std::function<void()> onOk);
    static QStringList messagesOnly(const QStringList &ids);
    bool splitByAccount(const QStringList &ids, const std::function<void(const QStringList &)> &fn);
    std::function<void()> trackMoves(const QList<MessageSummary> &list, const FolderKey &target);
    QList<MessageSummary> movable(const QStringList &ids) const;
    void moveIdsToRole(const QStringList &ids, FolderRole role, undo::Kind kind, const std::function<QString(int)> &what,
                       const QString &missing);
    void moveListTo(QList<MessageSummary> list, const QString &target, undo::Kind kind,
                    const std::function<QString(int)> &what, int group);
    void cancelSends(const QList<MessageSummary> &list);
    void recordUndo(undo::Kind kind, const QString &target, const QList<MessageSummary> &list, int group);
    int nextUndoGroup(int n);
    void runUndoGroup(const undo::Entry &e);
    void runUndo(const undo::Entry &e);
    void afterUndo(const undo::Entry &e);
    void startSync(const QJsonObject &params);
    reading::LoadedPtr loaded(const QString &id) const;
    void download(const QString &accountId, const QString &id, std::function<void(const CallError &)> done);
    void openCommentFor(const QString &accountId, const QString &id, const QString &ownHtml, std::function<void()> opened);
    void request(ComposeParams params, const QString &messageId, bool many, std::function<void()> opened);
    void endRequest(int requestId, bool opened);
    const Catalog &tr() const { return m_list->catalog(); }

    ListController *m_list;
    undo::Stack m_undo;
    int m_undoGroup = 0;
    std::function<void(const undo::Entry &)> m_boardUndo;
    RulesOffer m_rulesOffer;
    std::function<bool(const Draft &)> m_raiseDraft;
    PrintOffer m_printOffer;
    bool m_tasksOffered = false;
    // The rules' offer for a folder of an account and count selected rows.
    QVariantMap rulesOffer(const Account &account, const Folder &folder, int count) const;

    QString m_heading;
    QString m_body;
    QString m_confirm;
    std::function<void()> m_proceed;
    // askFirst's declined of the open question.
    std::function<void()> m_declined;

    struct ComposeRequest {
        QString messageId; // the message the guard holds; "" for several
        bool many = false;
        std::function<void()> opened;
    };
    Reading m_reading;
    QHash<int, ComposeRequest> m_requests;
    QSet<QString> m_composing; // a window for the message is being prepared
    bool m_forwardingMany = false;
    int m_lastRequest = 0;
    outbox::Tracker m_outbox;
};

} // namespace malachi
