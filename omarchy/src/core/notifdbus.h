// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The notifications of this client on the session bus: the Desktop
// Notifications Specification (org.freedesktop.Notifications), which
// Omarchy's notification daemon (mako) serves. It stands where the GTK
// client has GNotification (ui/internal/window/notify.go sends through
// gio.Application) and gsound (ui/internal/sound): the sound of new mail
// is left to the server, by the hint "sound-name" or "suppress-sound".
//
// Mail text never becomes markup. A server that says it reads markup in
// the body ("body-markup" among its capabilities) gets the body with
// &, < and > escaped, as the specification asks; any other server gets
// the text as it is; the summary is plain text for every server. Control
// characters go from both, the summary is one line and both are capped.
//
// Nothing waits for the bus: every call is asynchronous. A note sent
// before the server's capabilities are known waits for them (MaxQueued at
// most); a note sent under a key whose notification still shows replaces
// it (replaces_id); a notification the server could not show is reported
// closed. The signals of the server reach every client of the bus: those
// about other applications' notifications are ignored, and an action is
// passed on only when the note has it.
#pragma once

#include "core/notifsink.h"

#include <QDBusConnection>
#include <QHash>
#include <QList>
#include <QVariantMap>

#include <optional>

class QDBusPendingCallWatcher;
class QDBusServiceWatcher;

namespace malachi {

class DBusNotifications : public NotificationSink {
    Q_OBJECT

public:
    static constexpr char Service[] = "org.freedesktop.Notifications";
    static constexpr char Path[] = "/org/freedesktop/Notifications";
    static constexpr char Interface[] = "org.freedesktop.Notifications";

    // What every notification says of its sender.
    static constexpr char AppName[] = "Malachi Mail";
    // The desktop file without ".desktop" (share/malachi-omarchy.desktop);
    // also the name of the app's icon.
    static constexpr char DesktopEntry[] = "malachi-omarchy";
    static constexpr char Category[] = "email.arrived";
    // The event of the sound theme (XDG sound naming), as the GTK client
    // plays it.
    static constexpr char SoundName[] = "message-new-email";

    // Bytes of UTF-8 of a summary and of a body on the wire.
    static constexpr int SummaryMax = 200;
    static constexpr int BodyMax = 1000;
    // Notes waiting for the server's capabilities, and closed
    // notifications a late action is still resolved for.
    static constexpr int MaxQueued = 50;
    static constexpr int MaxRecent = 64;

    explicit DBusNotifications(const QDBusConnection &bus = QDBusConnection::sessionBus(), QObject *parent = nullptr);

    void send(const Note &note) override;
    void withdraw(const QString &key) override;

    // The server's capabilities; false until it answered (or could not).
    bool capabilitiesKnown() const { return m_capabilities == Capabilities::Known; }
    QStringList capabilities() const { return m_caps; }
    // Notifications that show or are on their way.
    int showing() const { return int(m_shown.size()); }

    // The arguments of Notify for a note and a server of the given
    // capabilities, after app_name, replaces_id and app_icon.
    struct Wire {
        QString summary;
        QString body;
        QStringList actions;
        QVariantMap hints;
    };
    static Wire wireOf(const Note &note, const QStringList &capabilities);

    // The text for a server that reads markup: &, < and > as entities.
    static QString escapeMarkup(const QString &text);
    // Escaped markup capped at maxBytes of UTF-8 like notiftext::capped,
    // on a character boundary that cuts no entity in two.
    static QString cappedMarkup(const QString &markup, int maxBytes);
    // The text without control characters and without format characters
    // (bidirectional overrides and isolates, zero-width characters, the
    // byte order mark, the soft hyphen: Unicode's Cf, as jira.Clean and
    // the display cleaners of the Go UI drop them); a tab becomes a space;
    // line breaks (also U+2028 and U+2029) stay in a body and become
    // spaces in a summary; trimmed and capped at maxBytes of UTF-8.
    static QString wireText(const QString &text, bool oneLine, int maxBytes);

private slots:
    void onActionInvoked(uint id, const QString &action);
    void onNotificationClosed(uint id, uint reason);

private:
    enum class Capabilities { Unknown, Asking, Known };

    // The notification of one key.
    struct Shown {
        quint32 id = 0;       // the server's, 0 before its first answer
        bool pending = false; // a Notify is on its way
        bool withdrawn = false;
        std::optional<Note> next; // sent while pending
        QStringList target;
        QStringList actions; // the ids the note has, DefaultAction included
    };
    struct Recent {
        quint32 id = 0;
        QString key;
        QStringList target;
        QStringList actions;
    };

    void askCapabilities();
    void capabilitiesArrived(QDBusPendingCallWatcher *watcher);
    void serverChanged();
    void dispatch(const Note &note);
    void notifyAnswered(const QString &key, quint64 generation, QDBusPendingCallWatcher *watcher);
    void close(quint32 id);
    void forget(const QString &key);
    void reportClosed(const QString &key);

    QDBusConnection m_bus;
    QDBusServiceWatcher *m_watcher = nullptr;
    Capabilities m_capabilities = Capabilities::Unknown;
    QStringList m_caps;
    // Raised when the server goes or comes: answers of the one before are
    // dropped.
    quint64 m_generation = 0;
    QList<Note> m_queue;
    QHash<QString, Shown> m_shown;
    QHash<quint32, QString> m_keys;
    QList<Recent> m_recent;
};

} // namespace malachi
