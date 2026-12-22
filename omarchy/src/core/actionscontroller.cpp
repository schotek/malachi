// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/actionscontroller.h"

#include "core/apicompose.h"
#include "core/apimethods.h"
#include "core/attachmentrules.h"
#include "core/capabilities.h"
#include "core/composeopen.h"
#include "core/conversationdrafts.h"
#include "core/listrows.h"
#include "core/pendingdraft.h"
#include "core/readerformat.h"
#include "core/selection.h"
#include "core/settings.h"
#include "core/unified.h"
#include "core/withdownload.h"

#include <QLoggingCategory>
#include <QPointer>
#include <QVariantMap>

#include <memory>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcActions, "malachi.actions")

QString T(const char *msgid) {
    return QString::fromUtf8(msgid);
}

QStringList idsOf(const QList<MessageSummary> &list) {
    QStringList out;
    out.reserve(list.size());
    for (const MessageSummary &s : list)
        out.append(s.id);
    return out;
}

QList<unified::Group<MessageSummary>> accountGroups(const QList<MessageSummary> &list) {
    return unified::groupByAccount(list, [](const MessageSummary &s) { return s.accountId; });
}

// message_view.go subjectText
QString subjectText(const Catalog &tr, const QString &subject) {
    const QString s = subject.trimmed();
    return s.isEmpty() ? tr.t(T("(No subject)")) : s;
}

QString rowSubject(const Catalog &tr, const QList<ListRow> &rows) {
    if (rows.size() != 1)
        return QString();
    return subjectText(tr, rows.first().thread ? rows.first().summary.subject : rows.first().message.subject);
}

QVariantList menuGroups(const Catalog &tr, const QList<QList<contextmenu::Item>> &groups, const contextmenu::Labels &labels) {
    QVariantList out;
    for (const QList<contextmenu::Item> &g : groups) {
        QVariantList section;
        for (const contextmenu::Item &it : g) {
            section.append(QVariantMap{{QStringLiteral("id"), contextmenu::name(it.id)},
                                       {QStringLiteral("label"), contextmenu::label(tr, it.id, labels)},
                                       {QStringLiteral("enabled"), it.enabled}});
        }
        out.append(QVariant(section));
    }
    return out;
}

} // namespace

ActionsController::ActionsController(ListController *list, QObject *parent) : QObject(parent), m_list(list) {
    connect(list, &ListController::selectionChanged, this, &ActionsController::availabilityChanged);
    connect(list, &ListController::itemsChanged, this, &ActionsController::availabilityChanged);
}

QString ActionsController::trashTooltip() const {
    return state().outbox ? tr().t(T("Cancel Sending")) : tr().t(T("Move to Trash"));
}

// --- the question ----------------------------------------------------------------

void ActionsController::ask(const QString &heading, const QString &body, const QString &confirm,
                            std::function<void()> proceed) {
    // An earlier question still open is answered no.
    const std::function<void()> declined = std::move(m_declined);
    m_declined = nullptr;
    m_heading = heading;
    m_body = body;
    m_confirm = confirm;
    m_proceed = std::move(proceed);
    emit questionChanged();
    if (declined)
        declined();
}

QString ActionsController::questionConfirmText() const {
    QString s = m_confirm;
    return s.remove(QLatin1Char('_'));
}

void ActionsController::confirm() {
    if (!m_proceed)
        return;
    const std::function<void()> proceed = std::move(m_proceed);
    m_proceed = nullptr;
    m_declined = nullptr;
    m_heading.clear();
    m_body.clear();
    m_confirm.clear();
    emit questionChanged();
    proceed();
}

void ActionsController::cancel() {
    if (!m_proceed)
        return;
    m_proceed = nullptr;
    const std::function<void()> declined = std::move(m_declined);
    m_declined = nullptr;
    m_heading.clear();
    m_body.clear();
    m_confirm.clear();
    emit questionChanged();
    if (declined)
        declined();
}

// actions.go confirmTrash: asks only with the setting on.
void ActionsController::confirmTrash(int n, const QString &subject, std::function<void()> proceed) {
    if (m_list->settings() && !m_list->settings()->confirmDelete()) {
        proceed();
        return;
    }
    QString heading = tr().t(T("Move to Trash?"));
    if (n > 1)
        heading = tr().n(T("Move %d message to Trash?"), T("Move %d messages to Trash?"), n, {n});
    ask(heading, subject, tr().t(T("Move to _Trash")), std::move(proceed));
}

// --- calls -----------------------------------------------------------------------

void ActionsController::callThen(const QString &what, const char *method, const QJsonObject &params,
                                 std::function<void()> onErr, std::function<void()> onOk) {
    const auto done = [this, what, method, onErr = std::move(onErr), onOk = std::move(onOk)](const CallResult &r) {
        if (r.ok) {
            if (onOk)
                onOk();
            return;
        }
        qCWarning(lcActions).noquote() << method << r.error.text();
        m_list->showToast(reading::rpcErrorText(what, r.error, tr()));
        if (onErr)
            onErr();
    };
    RpcClient *client = m_list->client();
    if (!client) {
        CallResult r;
        r.error.kind = CallError::Kind::NotConnected;
        r.error.method = QString::fromLatin1(method);
        done(r);
        return;
    }
    client->call(this, QString::fromLatin1(method), params, done, ListController::CallTimeoutMs);
}

bool ActionsController::splitByAccount(const QStringList &ids, const std::function<void(const QStringList &)> &fn) {
    const QList<MessageSummary> list = m_list->summaries(ids);
    if (!unified::mixed(list, [](const MessageSummary &s) { return s.accountId; }))
        return false;
    for (const unified::Group<MessageSummary> &g : accountGroups(list))
        fn(idsOf(g.items));
    return true;
}

// --- flags -----------------------------------------------------------------------

void ActionsController::setSeen(const QStringList &given, bool seen) {
    const QStringList ids = messagesOnly(given);
    if (ids.isEmpty())
        return;
    if (splitByAccount(ids, [this, seen](const QStringList &g) { setSeen(g, seen); }))
        return; // the All Inboxes list: one call per account
    ListState &m = m_list->state();
    QStringList todo;
    QString account;
    auto folderOf = std::make_shared<QHash<QString, FolderKey>>();
    for (const QString &id : ids) {
        const std::optional<MessageSummary> s = m_list->summary(id);
        if (!s || s->isSeen() == seen || m.inOutbox(*s))
            continue; // keys bypass the disabled actions
        todo.append(id);
        account = s->accountId;
        folderOf->insert(id, FolderKey{s->accountId, s->folderId});
    }
    if (todo.isEmpty())
        return;
    const auto apply = [this, todo, folderOf](bool on) {
        const QStringList flagName{QString::fromLatin1(flag::Seen)};
        const QStringList changed =
            on ? m_list->state().applyFlags(todo, flagName, {}) : m_list->state().applyFlags(todo, {}, flagName);
        if (changed.isEmpty())
            return;
        // Marking unread raises the unread count of each message's folder.
        QHash<QString, int> perFolder;
        QList<FolderKey> order;
        for (const QString &id : changed) {
            const FolderKey k = folderOf->value(id);
            const QString name = k.account + QChar(0) + k.folder;
            if (!perFolder.contains(name))
                order.append(k);
            ++perFolder[name];
        }
        for (const FolderKey &k : std::as_const(order)) {
            const int n = perFolder.value(k.account + QChar(0) + k.folder);
            m_list->adjustCounts(k, on ? -n : n, 0);
        }
        m_list->refreshRows();
    };
    apply(seen);
    const int n = int(todo.size());
    QString what;
    if (seen && n == 1)
        what = tr().t(T("Marking the message as read"));
    else if (seen)
        what = tr().n(T("Marking %d message as read"), T("Marking %d messages as read"), n, {n});
    else if (n == 1)
        what = tr().t(T("Marking the message as unread"));
    else
        what = tr().n(T("Marking %d message as unread"), T("Marking %d messages as unread"), n, {n});
    const QStringList flagName{QString::fromLatin1(flag::Seen)};
    callThen(what, method::MessageFlag,
             seen ? messageFlagParams(account, todo, flagName, {}) : messageFlagParams(account, todo, {}, flagName),
             [apply, seen] { apply(!seen); },
             [this, todo, seen] {
                 if (seen)
                     emit messagesHandled(todo);
             });
}

void ActionsController::setFlagged(const QStringList &given, bool on) {
    const QStringList ids = messagesOnly(given);
    if (ids.isEmpty())
        return;
    if (splitByAccount(ids, [this, on](const QStringList &g) { setFlagged(g, on); }))
        return;
    ListState &m = m_list->state();
    QStringList todo;
    QString account;
    for (const QString &id : ids) {
        const std::optional<MessageSummary> s = m_list->summary(id);
        if (!s || s->isFlagged() == on || m.inOutbox(*s))
            continue;
        todo.append(id);
        account = s->accountId;
    }
    if (todo.isEmpty())
        return;
    const auto apply = [this, todo](bool on) {
        const QStringList flagName{QString::fromLatin1(flag::Flagged)};
        if (on)
            m_list->state().applyFlags(todo, flagName, {});
        else
            m_list->state().applyFlags(todo, {}, flagName);
        m_list->refreshRows();
    };
    apply(on);
    const int n = int(todo.size());
    QString what;
    if (on && n == 1)
        what = tr().t(T("Starring the message"));
    else if (on)
        what = tr().n(T("Starring %d message"), T("Starring %d messages"), n, {n});
    else if (n == 1)
        what = tr().t(T("Removing the star"));
    else
        what = tr().n(T("Removing the star from %d message"), T("Removing the star from %d messages"), n, {n});
    const QStringList flagName{QString::fromLatin1(flag::Flagged)};
    callThen(what, method::MessageFlag,
             on ? messageFlagParams(account, todo, flagName, {}) : messageFlagParams(account, todo, {}, flagName),
             [apply, on] { apply(!on); }, nullptr);
}

// --- moves -----------------------------------------------------------------------

// actions.go trackMoves: the cached folder counts follow the messages to
// target (a null target: leaving the store); returns the reverse.
std::function<void()> ActionsController::trackMoves(const QList<MessageSummary> &list, const FolderKey &target) {
    if (list.isEmpty())
        return [] {};
    struct Counts {
        FolderKey source;
        int unread = 0;
        int total = 0;
    };
    auto sources = std::make_shared<QList<Counts>>();
    QHash<QString, int> at;
    for (const MessageSummary &s : list) {
        const QString name = s.accountId + QChar(0) + s.folderId;
        int i = at.value(name, -1);
        if (i < 0) {
            i = int(sources->size());
            at.insert(name, i);
            sources->append(Counts{FolderKey{s.accountId, s.folderId}, 0, 0});
        }
        ++(*sources)[i].total;
        if (!s.isSeen())
            ++(*sources)[i].unread;
    }
    const auto shift = [this, sources, target](int sign) {
        for (const Counts &c : std::as_const(*sources))
            m_list->moveCounts(c.source, target, sign * c.unread, sign * c.total);
    };
    shift(1);
    return [shift] { shift(-1); };
}

QList<MessageSummary> ActionsController::movable(const QStringList &ids) const {
    QList<MessageSummary> out;
    for (const MessageSummary &s : m_list->summaries(ids)) {
        if (!m_list->state().inOutbox(s))
            out.append(s);
    }
    return out;
}

void ActionsController::trashIds(const QStringList &given, const QString &subject) {
    const QStringList ids = messagesOnly(given);
    if (ids.isEmpty())
        return;
    ListState &m = m_list->state();
    const QList<MessageSummary> list = m_list->summaries(ids);
    if (list.isEmpty())
        return;
    QList<MessageSummary> queued;
    for (const MessageSummary &s : list) {
        if (m.inOutbox(s))
            queued.append(s);
    }
    if (queued.size() == list.size()) {
        cancelSends(queued);
        return;
    }
    if (!queued.isEmpty())
        return; // a selection is one folder's; outbox rows never mix in
    confirmTrash(int(list.size()), subject, [this, list] {
        const QList<unified::Group<MessageSummary>> groups = accountGroups(list);
        const int group = nextUndoGroup(int(groups.size()));
        for (const unified::Group<MessageSummary> &g : groups) {
            const QList<MessageSummary> items = g.items;
            const QStringList ids = idsOf(items);
            const std::function<void()> restore = m_list->removeRows(ids);
            const QString account = items.first().accountId;
            emit messagesLeaving(account, ids);
            // message.delete moves to the Trash folder; a message already
            // there is expunged instead (no target count to credit).
            const std::optional<Folder> trash = m_list->state().folderByRole(account, FolderRole::Trash);
            QList<MessageSummary> moving, expunged;
            for (const MessageSummary &s : items) {
                if (trash && s.folderId == trash->id)
                    expunged.append(s);
                else
                    moving.append(s);
            }
            const std::function<void()> undoMoves = trackMoves(moving, trash ? FolderKey{account, trash->id} : FolderKey{});
            const std::function<void()> undoExpunge = trackMoves(expunged, FolderKey{});
            const int n = int(items.size());
            const QString what = n > 1 ? tr().n(T("Moving %d message to Trash"), T("Moving %d messages to Trash"), n, {n})
                                       : tr().t(T("Moving the message to Trash"));
            callThen(what, method::MessageDelete, messageDeleteParams(account, ids),
                     [restore, undoMoves, undoExpunge] {
                         restore();
                         undoExpunge();
                         undoMoves();
                     },
                     [this, trash, moving, group, ids] {
                         emit messagesHandled(ids);
                         if (trash)
                             recordUndo(undo::Kind::Trash, trash->id, moving, group);
                     });
        }
    });
}

// selection.go cancelSends and outbox.go cancelSendFrom.
void ActionsController::cancelSends(const QList<MessageSummary> &list) {
    if (list.isEmpty())
        return;
    QString heading, body;
    if (list.size() == 1) {
        heading = tr().t(T("Cancel sending this message?"));
        body = tr().t(T("“%s” will be removed from the outbox and not sent."), {subjectText(tr(), list.first().subject)});
    } else {
        heading = selection::cancelSendingQuestion(tr(), int(list.size()));
    }
    ask(heading, body, tr().t(T("Do Not _Send")), [this, list] {
        const QStringList ids = idsOf(list);
        const std::function<void()> restore = m_list->removeRows(ids);
        const std::function<void()> undoCounts = trackMoves(list, FolderKey{});
        const QString account = list.first().accountId;
        emit messagesLeaving(account, ids);
        // What the user cancels is not "sent" when the outbox shrinks.
        const int n = int(list.size());
        m_outbox.cancelled(account, n);
        callThen(tr().t(T("Cancelling the send")), method::MessageDelete, messageDeleteParams(account, ids),
                 [this, account, n, restore, undoCounts] {
                     m_outbox.uncancelled(account, n);
                     restore();
                     undoCounts();
                 },
                 [this, account] { emit outboxChanged(account); });
    });
}

void ActionsController::archiveIds(const QStringList &ids) {
    const Catalog &c = tr();
    moveIdsToRole(
        ids, FolderRole::Archive, undo::Kind::Archive,
        [&c](int n) {
            return n == 1 ? c.t(T("Archiving the message")) : c.n(T("Archiving %d message"), T("Archiving %d messages"), n, {n});
        },
        c.t(T("This account has no archive folder")));
}

void ActionsController::junkIds(const QStringList &given, const QString &subject) {
    const QStringList ids = messagesOnly(given);
    if (ids.isEmpty())
        return;
    QList<MessageSummary> list = m_list->summaries(ids);
    if (list.isEmpty())
        return;
    // The All Inboxes list: messages of accounts without a Junk folder are
    // skipped; the toast only when none has one.
    list.removeIf([this](const MessageSummary &s) {
        return !m_list->state().folderByRole(s.accountId, FolderRole::Junk).has_value();
    });
    if (list.isEmpty()) {
        m_list->showToast(tr().t(T("This account has no junk folder")));
        return;
    }
    const int n = int(list.size());
    const QString heading =
        n > 1 ? tr().n(T("Mark %d message as junk?"), T("Mark %d messages as junk?"), n, {n}) : tr().t(T("Mark as junk?"));
    // Unlike Trash the question is always asked: the move feeds the
    // server's spam filter, which Undo does not take back.
    ask(heading, subject, tr().t(T("Mark as _Junk")), [this, list] {
        const Catalog &c = tr();
        moveIdsToRole(
            idsOf(list), FolderRole::Junk, undo::Kind::Junk,
            [&c](int n) {
                return n == 1 ? c.t(T("Marking the message as junk"))
                              : c.n(T("Marking %d message as junk"), T("Marking %d messages as junk"), n, {n});
            },
            c.t(T("This account has no junk folder")));
    });
}

void ActionsController::moveIdsToRole(const QStringList &given, FolderRole role, undo::Kind kind,
                                      const std::function<QString(int)> &what, const QString &missing) {
    const QStringList ids = messagesOnly(given);
    if (ids.isEmpty())
        return;
    const QList<MessageSummary> list = movable(ids);
    if (list.isEmpty())
        return;
    // One move (and one Undo entry) per account; an account without the
    // folder is skipped, the toast says so only when none of them has it.
    struct Move {
        QList<MessageSummary> items;
        QString target;
    };
    QList<Move> moves;
    for (const unified::Group<MessageSummary> &g : accountGroups(list)) {
        if (const std::optional<Folder> target = m_list->state().folderByRole(g.account, role))
            moves.append(Move{g.items, target->id});
    }
    if (moves.isEmpty()) {
        m_list->showToast(missing);
        return;
    }
    const int group = nextUndoGroup(int(moves.size()));
    for (const Move &mv : std::as_const(moves))
        moveListTo(mv.items, mv.target, kind, what, group);
}

void ActionsController::moveIdsTo(const QStringList &given, const QString &targetFolderId) {
    const QStringList ids = messagesOnly(given);
    if (ids.isEmpty())
        return;
    if (targetFolderId.isEmpty())
        return;
    const Catalog &c = tr();
    moveListTo(movable(ids), targetFolderId, undo::Kind::Move, [&c](int n) { return contextmenu::movingText(c, n); }, 0);
}

void ActionsController::moveListTo(QList<MessageSummary> list, const QString &target, undo::Kind kind,
                                   const std::function<QString(int)> &what, int group) {
    // The messages already in the target stay where they are.
    list.removeIf([&target](const MessageSummary &s) { return s.folderId == target; });
    if (list.isEmpty() || accountGroups(list).size() > 1)
        return; // Move To is off for rows of several accounts
    const QString account = list.first().accountId;
    const FolderKey targetKey{account, target};
    if (!m_list->state().folder(targetKey))
        return; // not a folder of this account
    const QStringList ids = idsOf(list);
    const std::function<void()> restore = m_list->removeRows(ids);
    emit messagesLeaving(account, ids);
    const std::function<void()> undoCounts = trackMoves(list, targetKey);
    callThen(what(int(list.size())), method::MessageMove, messageMoveParams(account, ids, target),
             [restore, undoCounts] {
                 restore();
                 undoCounts();
             },
             [this, targetKey, kind, list, group, ids] {
                 emit messagesHandled(ids);
                 const std::optional<Folder> f = m_list->state().folder(targetKey);
                 // A folder the daemon does not keep drops the rows: nothing
                 // to move back.
                 if (!f || f->synced)
                     recordUndo(kind, targetKey.folder, list, group);
             });
}

// --- on the selection --------------------------------------------------------------

// A pending draft's row (core/pendingdraft.h) is the draft, not a
// message: no message.* call takes its id. Every action on given messages
// leaves such ids out.
QStringList ActionsController::messagesOnly(const QStringList &ids) {
    QStringList out;
    out.reserve(ids.size());
    for (const QString &id : ids) {
        if (!pendingdraft::is(id))
            out.append(id);
    }
    return out;
}

void ActionsController::markRead() {
    if (m_list->pendingSelected())
        return;
    m_list->selectedIds([this](const QList<ListRow> &, const QStringList &ids) { setSeen(ids, true); });
}

void ActionsController::markUnread() {
    if (m_list->pendingSelected())
        return;
    m_list->selectedIds([this](const QList<ListRow> &, const QStringList &ids) { setSeen(ids, false); });
}

void ActionsController::toggleFlag() {
    if (m_list->pendingSelected())
        return;
    m_list->selectedIds(
        [this](const QList<ListRow> &rows, const QStringList &ids) { setFlagged(ids, m_list->flagTargetOf(rows)); });
}

// window.go updateActions: a key acts only while its action is enabled for
// the selection (a Jira issue has no Trash, Archive or Junk of its own).
void ActionsController::archive() {
    if (!canArchive())
        return;
    m_list->selectedIds([this](const QList<ListRow> &, const QStringList &ids) { archiveIds(ids); });
}

void ActionsController::junk() {
    if (!canJunk())
        return;
    m_list->selectedIds(
        [this](const QList<ListRow> &rows, const QStringList &ids) { junkIds(ids, rowSubject(tr(), rows)); });
}

void ActionsController::trash() {
    if (!canTrash())
        return;
    // A pending draft alone goes as a conversation's draft card's Discard.
    if (const std::optional<ListRow> row = m_list->selectedRow()) {
        if (const std::optional<Draft> d = m_list->pendingDraft(row->message.id)) {
            discardPendingDraft(*d);
            return;
        }
    }
    if (m_list->pendingSelected())
        return;
    m_list->selectedIds(
        [this](const QList<ListRow> &rows, const QStringList &ids) { trashIds(ids, rowSubject(tr(), rows)); });
}

void ActionsController::moveTo(const QString &folderId) {
    if (m_list->pendingSelected())
        return;
    m_list->selectedIds([this, folderId](const QList<ListRow> &, const QStringList &ids) { moveIdsTo(ids, folderId); });
}

// --- folders -----------------------------------------------------------------------

void ActionsController::markFolderRead(const QString &accountId, const QString &folderId) {
    // The daemon's notify.messagesChanged brings the counts and the list
    // up to date.
    callThen(contextmenu::markingReadText(tr()), method::FolderMarkRead, folderParams(accountId, folderId), nullptr, nullptr);
}

void ActionsController::emptyFolder(const QString &accountId, const QString &folderId) {
    const std::optional<Folder> f = m_list->state().folder(FolderKey{accountId, folderId});
    if (!f || (f->role != FolderRole::Trash && f->role != FolderRole::Junk))
        return;
    const bool junk = f->role == FolderRole::Junk;
    const contextmenu::Question q = contextmenu::emptyQuestion(tr(), junk, f->total);
    ask(q.heading, q.body, q.confirm, [this, accountId, folderId, junk] {
        // The moves into the folder cannot be taken back any more.
        m_undo.forgetFolder(accountId, folderId);
        emit undoChanged();
        callThen(contextmenu::emptyingText(tr(), junk), method::FolderEmpty, folderParams(accountId, folderId), nullptr,
                 nullptr);
    });
}

void ActionsController::startSync(const QJsonObject &params) {
    callThen(tr().t(T("Checking for new mail")), method::SyncTrigger, params, nullptr, nullptr);
}

void ActionsController::checkMail() {
    startSync(syncTriggerParams());
}

void ActionsController::checkAccount(const QString &accountId) {
    startSync(syncTriggerParams(accountId));
}

void ActionsController::checkFolder(const QString &accountId, const QString &folderId) {
    const std::optional<Folder> f = m_list->state().folder(FolderKey{accountId, folderId});
    if (unified::isUnified(FolderKey{accountId, folderId})) {
        checkMail();
        return;
    }
    // A view of an issue tracker is a selection of its account's issues.
    if (f && f->virtualFolder != VirtualFolder::None) {
        checkAccount(accountId);
        return;
    }
    startSync(syncTriggerParams(accountId, folderId));
}

// --- menus -------------------------------------------------------------------------

contextmenu::MessageState ActionsController::messageMenuState() const {
    const QList<ListRow> rows = m_list->selectedRows();
    contextmenu::MessageState s;
    if (rows.isEmpty())
        return s;
    const ActionState st = state();
    s.count = st.count;
    s.mixedAccounts = st.mixed;
    s.open = st.open;
    s.draft = m_list->state().inDrafts(rows.first().message);
    s.outbox = st.outbox;
    s.offerReply = st.supported.reply;
    s.offerReplyAll = st.supported.replyAll;
    s.offerForward = st.supported.forward;
    s.offerArchive = st.supported.archive;
    s.offerMove = st.supported.move;
    s.offerJunk = st.supported.junk;
    s.offerTrash = st.supported.trash;
    s.reply = st.reply;
    s.replyAll = st.replyAll;
    s.forward = st.forward;
    s.markRead = st.markRead;
    s.markUnread = st.markUnread;
    s.toggleFlag = st.toggleFlag;
    s.archive = st.archive;
    s.move = st.move;
    s.junk = st.junk;
    s.trash = st.trash;
    s.changeStatus = st.changeStatus;
    // Print… (context_menus.go: OfferPrint, Print while count <=
    // printing.MaxMessages).
    if (m_printOffer) {
        s.offerPrint = true;
        s.print = m_printOffer(st.count);
    }
    // Create Rule from Message… (rules_menus.go addRuleMenuItem): one
    // message of a mail account outside the outbox, drafts and sent mail.
    const MessageSummary &first = rows.first().message;
    const ListState &m = m_list->state();
    const std::optional<Account> a = m.account(first.accountId);
    const std::optional<Folder> f = m.folder(FolderKey{first.accountId, first.folderId});
    if (a && f && !st.mixed)
        s.offerRule = rulesOffer(*a, *f, st.count).value(QStringLiteral("createRule")).toBool();
    // Create Task… (U15): one message, not a Jira event; the outbox and
    // drafts are left out by messageItems.
    s.offerTask = m_tasksOffered && !st.mixed && !(first.issue && first.issue->item == IssueItemKind::Event);
    // A pending draft's row is no message: none of these takes it.
    if (m_list->pendingSelected()) {
        s.print = false;
        s.offerRule = false;
        s.offerTask = false;
    }
    return s;
}

QVariantMap ActionsController::taskMessage() const {
    const QList<ListRow> rows = m_list->selectedRows();
    if (rows.size() != 1 || !m_tasksOffered)
        return {};
    const MessageSummary &msg = rows.first().message;
    if (state().outbox || m_list->state().inDrafts(msg) || (msg.issue && msg.issue->item == IssueItemKind::Event))
        return {};
    return {{QStringLiteral("accountId"), msg.accountId},
            {QStringLiteral("messageId"), msg.id},
            {QStringLiteral("subject"), msg.subject}};
}

QVariantMap ActionsController::rulesOffer(const Account &account, const Folder &folder, int count) const {
    if (!m_rulesOffer)
        return {};
    const QVariantMap f{{QStringLiteral("id"), folder.id},
                        {QStringLiteral("role"), folder.roleName},
                        {QStringLiteral("selectable"), folder.selectable},
                        {QStringLiteral("virtual"), folder.virtualName}};
    return m_rulesOffer({{QStringLiteral("accountId"), account.id},
                         {QStringLiteral("accountKind"), account.config.kindName},
                         {QStringLiteral("folder"), f},
                         {QStringLiteral("count"), count}});
}

QVariantMap ActionsController::ruleMessage() const {
    const QList<ListRow> rows = m_list->selectedRows();
    if (rows.size() != 1 || m_list->pendingSelected())
        return {};
    const MessageSummary &msg = rows.first().message;
    QVariantList from;
    for (const Address &x : msg.from)
        from.append(QVariantMap{{QStringLiteral("name"), x.name}, {QStringLiteral("address"), x.address}});
    QVariantMap out{{QStringLiteral("id"), msg.id},
                    {QStringLiteral("accountId"), msg.accountId},
                    {QStringLiteral("folderId"), msg.folderId},
                    {QStringLiteral("from"), from}};
    if (msg.bulk) {
        out.insert(QStringLiteral("bulk"), QVariantMap{{QStringLiteral("kind"), msg.bulk->kind},
                                                       {QStringLiteral("listId"), msg.bulk->listId},
                                                       {QStringLiteral("domain"), msg.bulk->domain}});
    }
    return out;
}

QVariantList ActionsController::messageMenu() const {
    if (m_list->selectedCount() == 0)
        return QVariantList();
    const ActionState st = state();
    contextmenu::Labels labels;
    labels.comment = st.comment;
    labels.flagged = st.flagged;
    labels.outbox = st.outbox;
    labels.count = st.count;
    return menuGroups(tr(), contextmenu::messageItems(messageMenuState()), labels);
}

QVariantList ActionsController::folderMenu(const QString &accountId, const QString &folderId) const {
    return folderMenu(accountId, folderId, false, false, false);
}

QVariantList ActionsController::folderMenu(const QString &accountId, const QString &folderId, bool foldable,
                                           bool collapsed, bool favourite) const {
    const FolderKey k{accountId, folderId};
    if (unified::isUnified(k)) {
        return menuGroups(tr(), {{contextmenu::Item{contextmenu::ItemId::CheckMail, true}}}, contextmenu::Labels());
    }
    const ListState &m = m_list->state();
    const std::optional<Folder> f = m.folder(k);
    const std::optional<Account> a = m.account(accountId);
    if (!f || !a)
        return QVariantList();
    contextmenu::FolderState fs;
    fs.selectable = f->selectable;
    fs.role = f->role;
    fs.unread = f->unread;
    fs.total = f->total;
    fs.canDelete = capabilities::can(*a, capability::Delete);
    fs.foldable = foldable;
    // Apply Rules… (rules_menus.go addApplyRulesItem): a mail account's
    // folder that holds messages, enabled when a rule of it is on.
    const QVariantMap offer = rulesOffer(*a, *f, 0);
    fs.offerRules = offer.value(QStringLiteral("applyRules")).toBool();
    fs.rules = offer.value(QStringLiteral("applyEnabled")).toBool();
    contextmenu::Labels labels;
    labels.junk = f->role == FolderRole::Junk;
    labels.collapsed = collapsed;
    labels.favourite = favourite;
    return menuGroups(tr(), contextmenu::folderItems(fs), labels);
}

QVariantList ActionsController::accountMenu() const {
    return accountMenu(false, false);
}

QVariantList ActionsController::accountMenu(bool foldable, bool collapsed) const {
    contextmenu::Labels labels;
    labels.collapsed = collapsed;
    return menuGroups(tr(), contextmenu::accountItems(foldable), labels);
}

QVariantList ActionsController::favouritesMenu(bool collapsed) const {
    contextmenu::Labels labels;
    labels.collapsed = collapsed;
    return menuGroups(tr(), contextmenu::favouritesItems(), labels);
}

QVariantList ActionsController::moveTargets() const {
    const QList<ListRow> rows = m_list->selectedRows();
    if (rows.isEmpty())
        return QVariantList();
    const ListState &m = m_list->state();
    const QString account = rows.first().message.accountId;
    // The current folder only when every selected row is in one.
    QString current = rows.first().message.folderId;
    for (const ListRow &r : rows) {
        if (r.message.accountId != account)
            return QVariantList();
        if (r.message.folderId != current)
            current.clear();
    }
    const std::optional<Account> a = m.account(account);
    if (!a)
        return QVariantList();
    QList<contextmenu::Entry> entries;
    for (const FolderEntry &e : foldertree::folderTree(*a, m.folders.value(account))) {
        if (!e.header)
            entries.append(contextmenu::Entry{e.folder, e.depth});
    }
    QVariantList out;
    for (const contextmenu::Target &t : contextmenu::moveTargets(entries, current)) {
        out.append(QVariantMap{{QStringLiteral("folderId"), t.folder.id},
                               {QStringLiteral("label"), folderTitle(tr(), t.folder)},
                               {QStringLiteral("depth"), t.depth},
                               {QStringLiteral("enabled"), t.enabled}});
    }
    return out;
}

// --- Undo --------------------------------------------------------------------------

int ActionsController::nextUndoGroup(int n) {
    if (n < 2)
        return 0;
    return ++m_undoGroup;
}

void ActionsController::recordUndo(undo::Kind kind, const QString &target, const QList<MessageSummary> &list, int group) {
    std::optional<undo::Entry> e = undo::record(kind, target, list);
    if (!e)
        return;
    e->group = group;
    if (kind == undo::Kind::Move) {
        if (const std::optional<Folder> f = m_list->state().folder(FolderKey{e->account, target}))
            e->targetName = f->name;
    }
    const undo::Entry pushed = m_undo.push(*e);
    emit undoChanged();
    emit undoToast(undo::done(pushed, tr()), undo::button(QString::fromLatin1(UndoShortcut), tr()), pushed.id,
                   UndoToastSeconds);
}

void ActionsController::recordBoardUndo(undo::Entry e, const QString &text) {
    const FolderRole role = e.kind == undo::Kind::BoardTrash ? FolderRole::Trash : FolderRole::Archive;
    if (const std::optional<Folder> f = m_list->state().folderByRole(e.account, role))
        e.target = f->id;
    const undo::Entry pushed = m_undo.push(e);
    emit undoChanged();
    emit undoToast(text, undo::button(QString::fromLatin1(UndoShortcut), tr()), pushed.id, UndoToastSeconds);
}

void ActionsController::undoLast() {
    const std::optional<undo::Entry> e = m_undo.pop();
    if (!e) {
        m_list->showToast(undo::nothing(tr()));
        return;
    }
    emit undoChanged();
    runUndoGroup(*e);
}

void ActionsController::undoEntry(int id) {
    const std::optional<undo::Entry> e = m_undo.take(id);
    if (!e)
        return;
    emit undoChanged();
    runUndoGroup(*e);
}

void ActionsController::runUndoGroup(const undo::Entry &e) {
    for (const undo::Entry &other : m_undo.takeGroup(e.group))
        runUndo(other);
    emit undoChanged();
    runUndo(e);
}

void ActionsController::runUndo(const undo::Entry &e) {
    emit undoToastDismissed();
    const std::optional<Account> a = m_list->state().account(e.account);
    if (!a || !a->enabled || (undo::isBoard(e.kind) && !m_boardUndo)) {
        m_list->showToast(undo::failed(tr()));
        return;
    }
    if (undo::isBoard(e.kind)) {
        // The board's code moves the messages back and the case with them
        // (board.Controller.UndoArchive), saying itself when it cannot.
        m_boardUndo(e);
        afterUndo(e);
        return;
    }
    const QList<undo::MoveCall> calls = undo::calls(e);
    if (calls.isEmpty())
        return;
    struct Progress {
        int left = 0;
        bool failed = false;
    };
    auto progress = std::make_shared<Progress>();
    progress->left = int(calls.size());
    const auto finish = [this, progress, e] {
        if (--progress->left > 0)
            return;
        if (!progress->failed)
            m_list->showToast(undo::undone(e, tr()));
        afterUndo(e);
    };
    for (const undo::MoveCall &c : calls) {
        callThen(contextmenu::movingText(tr(), int(c.messageIds.size())), method::MessageMove, c.params(),
                 [progress, finish] {
                     progress->failed = true;
                     finish();
                 },
                 finish);
    }
}

// undo.go afterUndo and unified.go unifiedAfterUndo: the account's counts
// are read again, and the folder on display is listed again when it is one
// the messages left or came back to, selecting those that came back.
void ActionsController::afterUndo(const undo::Entry &e) {
    emit m_list->foldersStale(e.account);
    const ListState &m = m_list->state();
    QList<undo::Moved> back;
    if (m.selectedUnified()) {
        if (m.search.active)
            return;
        const QList<Folder> inboxes = m.unifiedInboxes();
        for (undo::Moved mv : e.moves) {
            if (unified::covers(true, e.account, mv.fromFolderId, inboxes)) {
                mv.threadId = m.threadKey(e.account, mv.threadId);
                back.append(mv);
            }
        }
        if (back.isEmpty() && !unified::covers(true, e.account, e.target, inboxes))
            return;
    } else {
        const FolderKey sel = m.selected;
        if (sel.account != e.account || m.search.active)
            return;
        back = undo::reselect(e, sel.account, sel.folder);
        if (back.isEmpty() && sel.folder != e.target)
            return;
    }
    QList<QList<ListKey>> candidates;
    for (const undo::Moved &mv : std::as_const(back)) {
        candidates.append(
            {ListKey{QString(), mv.messageId}, ListKey{mv.threadId, mv.messageId}, ListKey{mv.threadId, QString()}});
    }
    m_list->reloadSelecting(candidates);
}

// --- writing (compose_open.go, drafts.go, selection.go) ---------------------

reading::LoadedPtr ActionsController::loaded(const QString &id) const {
    return m_reading.loaded ? m_reading.loaded(id) : nullptr;
}

void ActionsController::download(const QString &accountId, const QString &id, std::function<void(const CallError &)> done) {
    if (m_reading.download) {
        m_reading.download(accountId, id, std::move(done));
        return;
    }
    RpcClient *client = m_list->client();
    if (!client) {
        CallError e;
        e.kind = CallError::Kind::NotConnected;
        e.method = QString::fromLatin1(method::MessageDownload);
        done(e);
        return;
    }
    client->call(this, QString::fromLatin1(method::MessageDownload), messageParams(accountId, id),
                 [done = std::move(done)](const CallResult &r) {
                     if (!r.ok)
                         qCWarning(lcActions) << method::MessageDownload << "failed, kind" << int(r.error.kind) << "code"
                                              << r.error.error.number();
                     done(r.ok ? CallError() : r.error);
                 },
                 reading::DownloadTimeoutMs);
}

void ActionsController::request(ComposeParams params, const QString &messageId, bool many, std::function<void()> opened) {
    params.requestId = ++m_lastRequest;
    const int id = params.requestId;
    m_requests.insert(id, ComposeRequest{messageId, many, std::move(opened)});
    // Whoever takes the request answers it; one nobody answered must not
    // hold the message for good.
    QTimer::singleShot(ComposeGuardMs, this, [this, id] { endRequest(id, false); });
    emit composeRequested(params);
}

void ActionsController::endRequest(int requestId, bool opened) {
    const auto it = m_requests.constFind(requestId);
    if (it == m_requests.constEnd())
        return;
    const ComposeRequest r = *it;
    m_requests.erase(it);
    if (r.many)
        m_forwardingMany = false;
    else if (!r.messageId.isEmpty())
        m_composing.remove(r.messageId);
    if (opened && r.opened)
        r.opened();
}

void ActionsController::composeOpened(int requestId) {
    endRequest(requestId, true);
}

void ActionsController::composeAbandoned(int requestId) {
    endRequest(requestId, false);
}

QString ActionsController::newMessageAccount() const {
    const ListState &st = m_list->state();
    QString folder, message;
    if (!unified::isUnified(st.selected))
        folder = st.selected.account;
    if (const std::optional<ListRow> row = m_list->selectedRow())
        message = row->message.accountId;
    return capabilities::newMessageFrom(st.accounts, folder, message);
}

void ActionsController::newMessage() {
    if (!capabilities::canComposeNew(m_list->state().accounts))
        return;
    ComposeParams p;
    p.kind = ComposeKind::New;
    p.accountId = newMessageAccount();
    emit composeRequested(p);
}

void ActionsController::openMailto(const QString &uri) {
    if (uri.isEmpty() || !capabilities::canComposeNew(m_list->state().accounts))
        return;
    ComposeParams p;
    p.kind = ComposeKind::New;
    p.accountId = newMessageAccount();
    p.mailto = uri;
    emit composeRequested(p);
}

void ActionsController::reply() {
    const std::optional<ListRow> row = m_list->selectedRow();
    if (row && state().reply)
        openCompose(ComposeKind::Reply, row->message.id);
}

void ActionsController::replyAll() {
    const std::optional<ListRow> row = m_list->selectedRow();
    if (row && state().replyAll)
        openCompose(ComposeKind::ReplyAll, row->message.id);
}

// selection.go forwardSelection
void ActionsController::forward() {
    if (!state().forward)
        return;
    const QList<ListRow> rows = m_list->selectedRows();
    if (rows.size() == 1) {
        openCompose(ComposeKind::Forward, rows.first().message.id);
    } else if (rows.size() > 1 && rows.size() <= selection::MaxForward) {
        m_list->selectedIds([this](const QList<ListRow> &, const QStringList &ids) {
            forwardMessages(ids.mid(0, selection::MaxForward));
        });
    }
}

// selection.go openSelection
void ActionsController::openSelection() {
    const QList<ListRow> rows = m_list->selectedRows();
    if (rows.size() > selection::MaxOpen)
        return; // the action is off; a key bypasses that
    for (const ListRow &r : rows)
        openMessage(r.message);
}

void ActionsController::editDraft() {
    if (const std::optional<ListRow> row = m_list->selectedRow())
        openDraft(row->message.id);
}

// conversation_draft.go discardThreadDraft (the window's part, a draft a
// compose window edits, is the caller's).
void ActionsController::discardThreadDraft(const QString &heading, const QString &confirm, const Draft &draft) {
    if (draft.id.isEmpty())
        return;
    const QString account = draft.accountId, id = draft.id;
    ask(heading, QString(), confirm, [this, account, id] {
        callThen(tr().t(T("Discarding the draft")), method::DraftDelete, draftParams(account, id), nullptr, nullptr);
    });
}

// The Trash of a pending draft's row: as the Discard of a conversation's
// draft card (conversation_draft.go discardThreadDraft), a draft a compose
// window edits comes forward there instead.
void ActionsController::discardPendingDraft(const Draft &draft) {
    if (m_raiseDraft && m_raiseDraft(draft))
        return;
    discardThreadDraft(conversation::discardQuestion(tr()), conversation::draftDiscardLabel(tr()), draft);
}

// message_view.go openMessage
void ActionsController::openMessage(const MessageSummary &s) {
    if (pendingdraft::is(s.id) || m_list->state().inDrafts(s)) {
        openDraft(s.id);
        return;
    }
    emit messageWindowRequested(s.id);
}

// compose_open.go openComposeWith
void ActionsController::openCompose(ComposeKind kind, const QString &id, const QString &ownHtml, std::function<void()> opened) {
    if (kind != ComposeKind::Reply && kind != ComposeKind::ReplyAll && kind != ComposeKind::Forward)
        return;
    if (pendingdraft::is(id))
        return;
    const std::optional<MessageSummary> s = m_list->summary(id);
    if (!s || m_composing.contains(id))
        return;
    const ListState &st = m_list->state();
    const std::optional<Account> own = st.account(s->accountId);
    if (kind == ComposeKind::Reply && own && own->can(capability::Comment)) {
        openCommentFor(s->accountId, s->id, ownHtml, std::move(opened));
        return;
    }
    // The account the draft is written in.
    ComposeParams p;
    p.kind = kind;
    p.accountId = s->accountId;
    if (kind == ComposeKind::Forward && own && !own->can(capability::Compose)) {
        Account target;
        if (!capabilities::forwardFrom(st.accounts, st.selected.account, &target)) {
            // Forward is off without such an account; this is only reached
            // around the disabled action.
            qCWarning(lcActions) << "forward: no account writes mail";
            return;
        }
        p.accountId = target.id;
        p.messageAccountId = s->accountId;
    }
    const reading::LoadedPtr lm = loaded(id);
    const ComposeSource src = composeopen::composeSource(id, *s, lm);
    p.messageId = id;
    p.attribution = composeopen::attribution(kind, src, tr());
    p.ownHtml = ownHtml;
    p.source = src;

    const QPointer<ActionsController> self(this);
    // create hands the request on; m_composing holds id.
    const auto create = [self, p, id, opened]() {
        if (self)
            self->request(p, id, false, opened);
    };

    m_composing.insert(id);
    const QString account = s->accountId;
    if (kind != ComposeKind::Forward) {
        if (!composeopen::replyNeedsDownload(lm)) {
            create();
            return;
        }
        // The quote takes its pictures from what the daemon has: those on
        // the mail server only are downloaded first, without a question.
        // Should that fail the reply goes on all the same, and the compose
        // window says what the quote lacks (draft.create's skipped).
        download(account, id, [create](const CallError &) { create(); });
        return;
    }
    if (!composeopen::forwardNeedsDownload(lm)) {
        create();
        return;
    }
    download(account, id, [self, create, id](const CallError &error) {
        if (!self)
            return;
        if (!composeopen::askForwardWithout(error)) {
            create();
            return;
        }
        // The question has no answer for Cancel: the request ends here, and
        // a confirmation starts it again.
        self->m_composing.remove(id);
        const Catalog &c = self->tr();
        self->ask(c.t(T("Forward Without Attachments?")), reading::rpcErrorText(c.t(T("Downloading the attachments")), error, c),
                  c.t(T("_Forward Without Attachments")), [self, create, id] {
                      if (!self || self->m_composing.contains(id))
                          return;
                      self->m_composing.insert(id);
                      create();
                  });
    });
}

// quick_reply.go quickReplyHost.Attribution
QString ActionsController::replyAttribution(ComposeKind kind, const QString &id) const {
    const std::optional<MessageSummary> s = m_list->summary(id);
    if (!s)
        return QString();
    return composeopen::attribution(kind, composeopen::composeSource(id, *s, loaded(id)), tr());
}

// quick_reply.go quickReplyHost.BeforeCreate
void ActionsController::prepareReply(const QString &id, std::function<void()> done) {
    const std::optional<MessageSummary> s = m_list->summary(id);
    if (!s || !composeopen::replyNeedsDownload(loaded(id))) {
        done();
        return;
    }
    download(s->accountId, id, [done = std::move(done)](const CallError &) { done(); });
}

// compose_open.go openReply (the Board's Reply: the message need not be
// in the list, so the daemon makes the draft from its id alone)
void ActionsController::openBoardReply(const QString &accountId, const QString &id, bool comment,
                                       const QString &person) {
    if (accountId.isEmpty() || id.isEmpty())
        return;
    if (comment) {
        openCommentFor(accountId, id, QString(), nullptr);
        return;
    }
    if (m_composing.contains(id))
        return;
    m_composing.insert(id);
    ComposeParams p;
    p.kind = ComposeKind::Reply;
    p.accountId = accountId;
    p.messageId = id;
    if (!person.isEmpty()) {
        ComposeSource src;
        src.id = id;
        src.from.append(Address{person, QString()});
        p.attribution = composeopen::attribution(ComposeKind::Reply, src, tr());
    }
    request(p, id, false, nullptr);
}

void ActionsController::openBoardDraft(const QString &accountId, const QString &draftId) {
    if (accountId.isEmpty() || draftId.isEmpty())
        return;
    ComposeParams p;
    p.kind = ComposeKind::Edit;
    p.accountId = accountId;
    p.draftId = draftId;
    emit composeRequested(p);
}

// compose_open.go openCommentFor
void ActionsController::openCommentFor(const QString &accountId, const QString &id, const QString &ownHtml,
                                       std::function<void()> opened) {
    if (m_composing.contains(id))
        return;
    m_composing.insert(id);
    ComposeParams p;
    p.kind = ComposeKind::Reply;
    p.comment = true;
    p.accountId = accountId;
    p.messageId = id;
    p.ownHtml = ownHtml;
    request(p, id, false, std::move(opened));
}

// selection.go forwardMessages
void ActionsController::forwardMessages(const QStringList &ids) {
    if (ids.size() < 2 || m_forwardingMany)
        return;
    const std::optional<MessageSummary> s = m_list->summary(ids.first());
    if (!s)
        return;
    const ListState &st = m_list->state();
    ComposeParams p;
    p.kind = ComposeKind::Forward;
    p.accountId = s->accountId;
    const std::optional<Account> own = st.account(s->accountId);
    if (own && !own->can(capability::Compose)) {
        Account target;
        if (!capabilities::forwardFrom(st.accounts, st.selected.account, &target))
            return;
        p.accountId = target.id;
        p.messageAccountId = s->accountId;
    }
    p.messageIds = ids.mid(0, MaxForwardMessages);
    m_forwardingMany = true;
    request(p, QString(), true, nullptr);
}

// drafts.go openDraft
void ActionsController::openDraft(const QString &id) {
    // A pending draft's row: the draft itself, read with draft.get by the
    // compose session as a conversation's draft card's Edit opens it (a
    // window that edits it already comes forward).
    if (const std::optional<Draft> d = m_list->pendingDraft(id)) {
        ComposeParams p;
        p.kind = ComposeKind::Edit;
        p.accountId = d->accountId;
        p.draftId = d->id;
        emit composeRequested(p);
        return;
    }
    if (pendingdraft::is(id))
        return;
    const std::optional<MessageSummary> s = m_list->summary(id);
    if (!s || m_composing.contains(id))
        return;
    const auto done = [this, id](const CallResult &r) {
        m_composing.remove(id);
        CallError error = r.error;
        DraftOpenResult res;
        if (r.ok) {
            QString problem;
            if (!DraftOpenResult::fromJson(r.result, &res, &problem)) {
                error.kind = CallError::Kind::Protocol;
                error.method = QString::fromLatin1(method::DraftOpen);
                error.error.message = problem;
            }
        }
        if (reading::failed(error)) {
            // The kind only: the daemon's words may quote the server.
            qCWarning(lcActions) << method::DraftOpen << "failed, kind" << int(error.kind) << "code" << error.error.number();
            if (composeopen::draftOpenUnsupported(error)) {
                emit messageWindowRequested(id);
                return;
            }
            m_list->showToast(composeopen::draftOpenErrorText(error, tr()));
            return;
        }
        ComposeParams p;
        p.kind = ComposeKind::Edit;
        p.accountId = res.draft.accountId;
        p.messageId = id;
        p.draftId = res.draft.id;
        p.draft = res.draft;
        p.blocked = res.blocked;
        emit composeRequested(p);
        if (const int n = int(res.skipped.size()); n > 0)
            m_list->showToast(composeopen::skippedText(n, tr()));
    };
    m_composing.insert(id);
    RpcClient *client = m_list->client();
    if (!client) {
        CallResult r;
        r.error.kind = CallError::Kind::NotConnected;
        r.error.method = QString::fromLatin1(method::DraftOpen);
        done(r);
        return;
    }
    client->call(this, QString::fromLatin1(method::DraftOpen), draftOpenParams(s->accountId, id), done,
                 composeopen::ComposeTimeoutMs);
}

// --- the outbox (outbox.go) -------------------------------------------------

void ActionsController::retryOutbox(const QString &id) {
    const std::optional<MessageSummary> s = m_list->summary(id);
    if (!s)
        return;
    if (const reading::LoadedPtr lm = loaded(id); lm && lm->msg && lm->msg->outbox) {
        const auto m = std::make_shared<Message>(*lm->msg);
        m->outbox = outbox::requeued(*m->outbox);
        lm->msg = m;
    }
    if (const std::optional<MessageSummary> row = m_list->state().message(id); row && row->outbox) {
        m_list->state().setOutbox(id, outbox::requeued(*row->outbox));
        m_list->refreshRows();
    }
    emit outboxStateChanged(id);
    callThen(tr().t(T("Retrying the send")), method::OutboxRetry, outboxRetryParams(s->accountId, id),
             [this, id] { emit outboxRefetchRequested(id); }, nullptr);
}

void ActionsController::retrySelected() {
    if (const std::optional<ListRow> row = m_list->selectedRow())
        retryOutbox(row->message.id);
}

void ActionsController::trackOutbox(const QString &accountId) {
    int total = 0;
    if (const std::optional<Folder> f = m_list->state().folderByRole(accountId, FolderRole::Outbox))
        total = f->total;
    if (const int sent = m_outbox.track(accountId, total); sent > 0)
        m_list->showToast(outbox::sentText(sent, tr()));
}

void ActionsController::trackOutboxes() {
    const QList<Account> accounts = m_list->state().accounts;
    for (const Account &a : accounts)
        trackOutbox(a.id);
}

} // namespace malachi
