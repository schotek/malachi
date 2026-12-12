// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the desktop notifications of the GTK window:
// ui/internal/window/notify.go (notifyNewMessage, withdrawNotifications,
// withdraw, withdrawViewedNotifications, withdrawAccountNotifications,
// verifyNotifications), unified.go (withdrawUnifiedNotifications),
// folders.go (the call of verifyNotifications in onSyncFinished) and
// notify_open.go (OpenNotifiedMessage, openPendingNotified, the found and
// missing halves of withMessage).
//
// A notify.newMessage becomes a desktop notification unless the user looks
// at the mail right now (the main window is active; this client has no
// Board, so board.ViewsMail is just that) or the message arrived read. The
// notification is remembered (NotifiedSet) and taken back once it has
// nothing left to announce:
//
//   the message was read, moved or deleted here   withdrawMessages()
//   its folder is viewed in the active window     setWindowActive(),
//                                                  setSelectedFolder()
//   its account is gone or paused                 after the sidebar's
//                                                  account list (Mailbox::rebuilt)
//   the daemon says it is outdated                after a sync pass of its
//                                                  account (message.get)
//   the user dismissed it, or it expired          NotificationSink::closed
//
// The last line is no rule of the GTK client, whose GNotification never
// says so; a dismissed notification needs no withdrawal.
//
// A click on a notification takes it back and asks for the message to be
// opened in a window of its own (openMessageRequested; the window marks it
// read, as notify_open.go openNotified does), once the daemon confirmed it
// still has the message; otherwise the main window is asked to show
// itself (presentRequested). A click before the connection is up waits for
// it, the latest click replacing an earlier one.
//
// A message with a calendar invitation or cancellation is the calendar's
// business (ui/internal/window/calendar_alerts.go withInvitation): the
// application installs a provider (setInvitationNotes) that retitles the
// notification and gives its buttons, Accept and Show while an invitation
// is unanswered, Remove from Calendar until a cancellation is processed.
// Show is the click (ShowAction); the others take the notification back
// and go to the application's handler (setInvitationActions), which runs
// them in the calendar. Core does not link the calendar's bridge: without
// a provider the notification is the plain one, as listrows.h's
// invitationLook does.
//
// The keys of other notifications sent through the same sink (the
// calendar's alerts, "alert-…") are not this notifier's: their
// activations and closes are left alone.
//
// The sound of new mail goes with the notification (NotificationSink,
// Note::sound: the notification server plays it). With notifications off
// and the sound on it is played alone, as notify.go does, through a
// SoundPlayer (core/soundplayer.h).
//
// No Qt Gui and no text but the notification's.
#pragma once

#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/notified.h"
#include "core/notifsink.h"
#include "core/notiftext.h"
#include "core/rpcclient.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>
#include <optional>

namespace malachi {

class Connection;
class Mailbox;
class Settings;
class SoundPlayer;

// How the notification of a new message with an invitation reads
// (gobridge InvitationNote): its title and body ("" keeps the mail's)
// and its buttons.
struct InvitationNotification {
    QString title;
    QString body;
    QList<NoteAction> actions;
};

class NewMailNotifier : public QObject {
    Q_OBJECT
    // The notifications that may still show.
    Q_PROPERTY(int showing READ showing NOTIFY showingChanged)

public:
    // actions.go rpcTimeout: bounds each message.get.
    static constexpr int CallTimeoutMs = 5000;

    explicit NewMailNotifier(NotificationSink *sink, QObject *parent = nullptr);

    // Listens to the connection's notifications and calls the daemon over
    // its client; a click that waited is opened once it is ready.
    void attach(Connection *connection);
    // The same over a client alone (tests); notifications come through
    // handleNotification and readiness through connectionReady.
    void setClient(RpcClient *client);
    // The texts of the notifications; English without one.
    void setCatalog(const Catalog *catalog) { m_catalog = catalog; }
    // desktop-notifications and notification-sound; without settings
    // both are on.
    void setSettings(Settings *settings) { m_settings = settings; }
    // What plays the sound of new mail while notifications are off (not
    // owned); none plays without one.
    void setSoundPlayer(SoundPlayer *player) { m_player = player; }
    // The accounts and folders the sidebar knows: paused or removed
    // accounts' notifications go after each of its loads, and the All
    // Inboxes item covers their inboxes.
    void setMailbox(Mailbox *mailbox);
    // Whether the window already has the summary of a message (withMessage):
    // a click on its notification opens it without asking the daemon.
    using KnownSummary = std::function<std::optional<MessageSummary>(const QString &messageId)>;
    void setKnownSummary(KnownSummary known) { m_known = std::move(known); }

    // The button of an invitation's notification that opens the message,
    // as a click does (the GTK app.open-message).
    static constexpr char ShowAction[] = "notifShow";
    // The calendar's retitling of a message with an invitation; none (or
    // no answer) leaves the mail notification as it is.
    using InvitationNotes = std::function<std::optional<InvitationNotification>(const InvitationSummary &)>;
    void setInvitationNotes(InvitationNotes provider) { m_invitationNotes = std::move(provider); }
    // Runs a button of an invitation's notification other than Show (its
    // id as the provider gave it) for the message; the notification was
    // taken back before.
    using InvitationActions =
        std::function<void(const QString &action, const QString &accountId, const QString &messageId)>;
    void setInvitationActions(InvitationActions handler) { m_invitationActions = std::move(handler); }

    // Whether this client sends desktop notifications at all. The user's
    // desktop-notifications preference; the place where a decision about
    // which of two clients of one daemon notifies (docs/plans/
    // omarchy-client.md, Q-3) would plug in. No such rule exists yet:
    // every client notifies.
    bool shouldNotify() const;

    // --- what the window says
    // The main window became active or inactive.
    void setWindowActive(bool active);
    bool windowActive() const { return m_active; }
    // The folder the main window lists (unified::key() for All Inboxes);
    // a null key for none.
    void setSelectedFolder(const FolderKey &key);
    // The window read, moved or deleted these messages.
    Q_INVOKABLE void withdrawMessages(const QStringList &messageIds);

    // --- what the daemon says
    void handleNotification(const QString &method, const QJsonObject &params);
    // notify.newMessage, typed.
    void onNewMessage(const NewMessage &n);
    // The connection is usable: a click that waited for it is opened.
    void connectionReady();

    // A click on the notification of a message (the sink's activation).
    void openNotified(const QString &accountId, const QString &messageId);

    int showing() const { return m_notified.size(); }
    const NotifiedSet &notified() const { return m_notified; }

signals:
    // Open the message in a window of its own and mark it read.
    void openMessageRequested(const QString &accountId, const QString &messageId);
    // Show the main window: a click on a notification of a message the
    // daemon no longer has, or before the connection is up.
    void presentRequested();
    void showingChanged();

private:
    void activated(const QString &key, const QString &action, const QStringList &target);
    void closed(const QString &key);
    void withdraw(const QStringList &ids);
    void withdrawViewed();
    void withdrawAccounts();
    void syncState(const SyncState &state);
    void verify(const QString &accountId);
    void verifyNext(const QString &accountId, QList<NotifiedEntry> entries, QStringList outdated);
    void verifyDone(const QString &accountId, const QStringList &outdated);
    QList<Folder> unifiedInboxes() const;
    const Catalog &tr() const;

    QPointer<NotificationSink> m_sink;
    QPointer<RpcClient> m_client;
    QPointer<Settings> m_settings;
    SoundPlayer *m_player = nullptr;
    QPointer<Mailbox> m_mailbox;
    const Catalog *m_catalog = nullptr;
    KnownSummary m_known;
    InvitationNotes m_invitationNotes;
    InvitationActions m_invitationActions;

    NotifiedSet m_notified;
    // The key of every notification the set holds, to the message.
    QHash<QString, QString> m_keys;
    // The buttons each notification offers (an invitation's), by key: an
    // activation of another is refused.
    QHash<QString, QStringList> m_offered;
    bool m_active = false;
    FolderKey m_selected;
    // The last state of each account (applySyncState's prev).
    QHash<QString, SyncStatus> m_status;
    // Accounts whose check runs; true when a pass ended meanwhile.
    QHash<QString, bool> m_verifying;
    // A click that waits for the connection.
    std::optional<notiftext::Target> m_pending;
};

} // namespace malachi
