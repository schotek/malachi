// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/notifier.h"

#include "core/apimethods.h"
#include "core/apireading.h"
#include "core/connection.h"
#include "core/mailbox.h"
#include "core/settings.h"
#include "core/soundplayer.h"
#include "core/unified.h"

namespace malachi {

namespace {

QString mname(const char *name) {
    return QString::fromLatin1(name);
}

} // namespace

NewMailNotifier::NewMailNotifier(NotificationSink *sink, QObject *parent) : QObject(parent), m_sink(sink) {
    if (sink) {
        connect(sink, &NotificationSink::activated, this, &NewMailNotifier::activated);
        connect(sink, &NotificationSink::closed, this, &NewMailNotifier::closed);
    }
}

void NewMailNotifier::attach(Connection *connection) {
    m_client = connection->client();
    connect(connection, &Connection::notification, this, &NewMailNotifier::handleNotification);
    connect(connection, &Connection::ready, this, &NewMailNotifier::connectionReady);
    // A new connection's first states are no ends of passes.
    connect(connection, &Connection::lost, this, [this] { m_status.clear(); });
}

void NewMailNotifier::setClient(RpcClient *client) {
    m_client = client;
}

void NewMailNotifier::setMailbox(Mailbox *mailbox) {
    m_mailbox = mailbox;
    if (mailbox)
        connect(mailbox, &Mailbox::rebuilt, this, &NewMailNotifier::withdrawAccounts);
}

const Catalog &NewMailNotifier::tr() const {
    static const Catalog english;
    return m_catalog ? *m_catalog : english;
}

bool NewMailNotifier::shouldNotify() const {
    // Q-3 of docs/plans/omarchy-client.md (two clients of one daemon) is
    // open: until it is decided, the preference alone says.
    return !m_settings || m_settings->desktopNotifications();
}

void NewMailNotifier::setWindowActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    withdrawViewed();
}

void NewMailNotifier::setSelectedFolder(const FolderKey &key) {
    if (m_selected == key)
        return;
    m_selected = key;
    withdrawViewed();
}

void NewMailNotifier::withdrawMessages(const QStringList &messageIds) {
    withdraw(m_notified.remove(messageIds));
}

void NewMailNotifier::handleNotification(const QString &method, const QJsonObject &params) {
    if (method == QLatin1String(notify::NewMessage)) {
        NewMessage n;
        if (NewMessage::fromJson(params, &n))
            onNewMessage(n);
        return;
    }
    if (method == QLatin1String(notify::SyncState)) {
        SyncStateNotification n;
        if (SyncStateNotification::fromJson(params, &n))
            syncState(n.state);
        return;
    }
}

void NewMailNotifier::onNewMessage(const NewMessage &n) {
    // The user looks at the mail only in an active window (this client has
    // no Board: board.ViewsMail is the window's being active).
    if (m_active || n.message.isSeen())
        return;
    const bool sound = !m_settings || m_settings->notificationSound();
    if (!shouldNotify()) {
        // notify.go plays the sound with notifications off too; with them
        // on, the notification server plays it with the notification.
        if (sound && m_player)
            m_player->playNewMail();
        return;
    }
    if (!m_sink || n.message.id.isEmpty() || n.accountId.isEmpty())
        return;
    const notiftext::Text text = notiftext::of(tr(), n.message);
    Note note;
    note.key = notiftext::notificationId(n.message.id);
    note.title = text.title;
    note.body = text.body;
    note.target = notiftext::targetOf(n.accountId, n.message.id);
    note.sound = sound;
    QStringList offered;
    // calendar_alerts.go withInvitation: an invitation or a cancellation
    // retitles the notification and adds its buttons.
    if (m_invitationNotes && n.message.invitation) {
        if (const std::optional<InvitationNotification> inv = m_invitationNotes(*n.message.invitation)) {
            const QString title = notiftext::capped(inv->title.trimmed());
            const QString body = notiftext::capped(inv->body.trimmed());
            if (!title.isEmpty())
                note.title = title;
            if (!body.isEmpty())
                note.body = body;
            for (const NoteAction &a : inv->actions) {
                if (a.id.isEmpty() || a.id == QLatin1String(NotificationSink::DefaultAction))
                    continue;
                note.actions.append(a);
                offered.append(a.id);
            }
        }
    }
    m_sink->send(note);
    m_keys.insert(note.key, n.message.id);
    if (offered.isEmpty())
        m_offered.remove(note.key);
    else
        m_offered.insert(note.key, offered);
    withdraw(m_notified.add(n.message.id, FolderKey{n.accountId, n.folderId}));
    emit showingChanged();
}

void NewMailNotifier::withdraw(const QStringList &ids) {
    if (ids.isEmpty())
        return;
    for (const QString &id : ids) {
        const QString key = notiftext::notificationId(id);
        m_keys.remove(key);
        m_offered.remove(key);
        if (m_sink)
            m_sink->withdraw(key);
    }
    emit showingChanged();
}

void NewMailNotifier::withdrawViewed() {
    if (!m_active || m_selected.folder.isEmpty())
        return;
    if (unified::isUnified(m_selected)) {
        for (const Folder &f : unifiedInboxes())
            withdraw(m_notified.removeFolder(FolderKey{f.accountId, f.id}));
        return;
    }
    withdraw(m_notified.removeFolder(m_selected));
}

void NewMailNotifier::withdrawAccounts() {
    if (!m_mailbox)
        return;
    QSet<QString> keep;
    for (const Account &a : m_mailbox->accounts()) {
        if (a.enabled)
            keep.insert(a.id);
    }
    withdraw(m_notified.removeAccountsExcept(keep));
    // The inboxes of All Inboxes may have come with this load.
    withdrawViewed();
}

QList<Folder> NewMailNotifier::unifiedInboxes() const {
    if (!m_mailbox)
        return {};
    return unified::inboxes(m_mailbox->accounts(), m_mailbox->folders());
}

void NewMailNotifier::closed(const QString &key) {
    // Dismissed or expired: nothing is left to withdraw.
    m_offered.remove(key);
    const QString id = m_keys.take(key);
    if (id.isEmpty())
        return;
    if (!m_notified.remove({id}).isEmpty())
        emit showingChanged();
}

void NewMailNotifier::activated(const QString &key, const QString &action, const QStringList &target) {
    // Another notification of the sink (the calendar's alerts).
    if (!key.startsWith(notiftext::notificationId(QString())))
        return;
    notiftext::Target t;
    // The target came back over the session bus: no more trusted than the
    // click.
    if (!notiftext::parseTarget(target, &t))
        return;
    if (action == QLatin1String(NotificationSink::DefaultAction)) {
        openNotified(t.account, t.message);
        return;
    }
    // A button: only one the notification offers.
    if (!m_offered.value(key).contains(action))
        return;
    if (action == QLatin1String(ShowAction)) {
        openNotified(t.account, t.message);
        return;
    }
    // Accept, Remove from Calendar: the notification goes
    // (CalendarInvitationAction's withdrawNotifications), the calendar
    // answers.
    withdrawMessages({t.message});
    if (m_invitationActions)
        m_invitationActions(action, t.account, t.message);
}

void NewMailNotifier::openNotified(const QString &accountId, const QString &messageId) {
    if (accountId.isEmpty() || messageId.isEmpty())
        return;
    withdrawMessages({messageId});
    if (!m_client || !m_client->isReady()) {
        m_pending = notiftext::Target{accountId, messageId};
        emit presentRequested();
        return;
    }
    if (m_known) {
        if (m_known(messageId)) {
            emit openMessageRequested(accountId, messageId);
            return;
        }
    }
    m_client->call(this, mname(method::MessageGet), messageParams(accountId, messageId),
                   [this, accountId, messageId](const CallResult &r) {
                       MessageResult res;
                       if (r.ok && MessageResult::fromJson(r.result, &res))
                           emit openMessageRequested(accountId, messageId);
                       else
                           emit presentRequested();
                   },
                   CallTimeoutMs);
}

void NewMailNotifier::connectionReady() {
    if (!m_pending)
        return;
    const notiftext::Target t = *m_pending;
    m_pending.reset();
    openNotified(t.account, t.message);
}

void NewMailNotifier::syncState(const SyncState &state) {
    const auto prev = m_status.constFind(state.accountId);
    const bool wasSyncing = prev != m_status.constEnd() && *prev == SyncStatus::Syncing;
    m_status.insert(state.accountId, state.status);
    // folders.go onSyncFinished: the account left the syncing state.
    if (wasSyncing && state.status != SyncStatus::Syncing)
        verify(state.accountId);
}

void NewMailNotifier::verify(const QString &accountId) {
    const QList<NotifiedEntry> entries = m_notified.ofAccount(accountId);
    if (entries.isEmpty())
        return;
    const auto running = m_verifying.find(accountId);
    if (running != m_verifying.end()) {
        *running = true;
        return;
    }
    m_verifying.insert(accountId, false);
    verifyNext(accountId, entries, {});
}

void NewMailNotifier::verifyNext(const QString &accountId, QList<NotifiedEntry> entries, QStringList outdated) {
    if (entries.isEmpty() || !m_client) {
        verifyDone(accountId, outdated);
        return;
    }
    const NotifiedEntry e = entries.takeFirst();
    m_client->call(this, mname(method::MessageGet), messageParams(accountId, e.id),
                   [this, accountId, e, entries, outdated](const CallResult &r) mutable {
                       MessageResult res;
                       CallError error = r.error;
                       if (r.ok && !MessageResult::fromJson(r.result, &res)) {
                           error = CallError();
                           error.kind = CallError::Kind::Protocol;
                       }
                       const NotifiedVerdict v = notificationOutdated(e, res.message, error);
                       if (!v.ok) {
                           // The next pass asks again.
                           verifyDone(accountId, outdated);
                           return;
                       }
                       if (v.outdated)
                           outdated.append(e.id);
                       verifyNext(accountId, entries, outdated);
                   },
                   CallTimeoutMs);
}

void NewMailNotifier::verifyDone(const QString &accountId, const QStringList &outdated) {
    const bool again = m_verifying.take(accountId);
    withdrawMessages(outdated);
    if (again)
        verify(accountId);
}

} // namespace malachi
