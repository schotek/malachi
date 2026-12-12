// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/notifdbus.h"

#include "core/notiftext.h"

#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QTimer>

#include <limits>

namespace malachi {

namespace {

QDBusMessage methodCall(const char *method) {
    return QDBusMessage::createMethodCall(QString::fromLatin1(DBusNotifications::Service),
                                          QString::fromLatin1(DBusNotifications::Path),
                                          QString::fromLatin1(DBusNotifications::Interface),
                                          QString::fromLatin1(method));
}

} // namespace

QString DBusNotifications::escapeMarkup(const QString &text) {
    QString out;
    out.reserve(text.size() + 16);
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&':
            out += QLatin1String("&amp;");
            break;
        case '<':
            out += QLatin1String("&lt;");
            break;
        case '>':
            out += QLatin1String("&gt;");
            break;
        default:
            out += c;
        }
    }
    return out;
}

QString DBusNotifications::cappedMarkup(const QString &markup, int maxBytes) {
    const QByteArray bytes = markup.toUtf8();
    if (bytes.size() <= maxBytes)
        return markup;
    // A character the cut went through is dropped whole (a pair of
    // surrogates is one character of four bytes).
    int cut = qMax(0, maxBytes);
    while (cut > 0 && (uchar(bytes.at(cut)) & 0xC0) == 0x80)
        cut--;
    // An entity the cut went through is dropped whole.
    const int amp = int(bytes.lastIndexOf('&', cut - 1));
    if (amp >= 0 && bytes.indexOf(';', amp) >= cut)
        cut = amp;
    return QString::fromUtf8(bytes.left(cut)) + QChar(0x2026);
}

QString DBusNotifications::wireText(const QString &text, bool oneLine, int maxBytes) {
    QString out;
    out.reserve(text.size());
    const QList<uint> points = text.toUcs4();
    for (const uint point : points) {
        const char32_t u = point;
        if (u == '\n' || u == '\r' || u == 0x2028 || u == 0x2029) {
            out += oneLine ? QLatin1Char(' ') : QLatin1Char('\n');
            continue;
        }
        if (u == '\t') {
            out += QLatin1Char(' ');
            continue;
        }
        // The C0 and C1 controls and DEL: a NUL would end the string on
        // the bus, the others have no business in a notification.
        if (u < 0x20 || (u >= 0x7f && u < 0xa0))
            continue;
        // Format characters: an override or an isolate could turn the
        // text round ("Eve\u202Etxt.exe"), the invisible ones hide.
        if (QChar::category(u) == QChar::Other_Format)
            continue;
        out += QString::fromUcs4(&u, 1);
    }
    return notiftext::capped(out.trimmed(), maxBytes);
}

DBusNotifications::Wire DBusNotifications::wireOf(const Note &note, const QStringList &capabilities) {
    Wire w;
    w.summary = wireText(note.title, true, SummaryMax);
    // With markup, the escaped text is what is capped: escaping first and
    // capping then keeps the body within its bound and every entity whole.
    if (capabilities.contains(QLatin1String("body-markup")))
        w.body = cappedMarkup(escapeMarkup(wireText(note.body, false, std::numeric_limits<int>::max())), BodyMax);
    else
        w.body = wireText(note.body, false, BodyMax);
    if (capabilities.contains(QLatin1String("actions"))) {
        // The default action has no label of its own: the notification
        // itself is its button.
        w.actions << QString::fromLatin1(DefaultAction) << QString();
        for (const NoteAction &a : note.actions) {
            if (a.id.isEmpty() || a.id == QLatin1String(DefaultAction))
                continue;
            w.actions << a.id << wireText(a.label, true, SummaryMax);
        }
    }
    w.hints.insert(QStringLiteral("desktop-entry"), QString::fromLatin1(DesktopEntry));
    w.hints.insert(QStringLiteral("category"), QString::fromLatin1(Category));
    if (note.sound)
        w.hints.insert(QStringLiteral("sound-name"), QString::fromLatin1(SoundName));
    else
        w.hints.insert(QStringLiteral("suppress-sound"), true);
    return w;
}

DBusNotifications::DBusNotifications(const QDBusConnection &bus, QObject *parent)
    : NotificationSink(parent), m_bus(bus) {
    if (!m_bus.isConnected())
        return;
    const QString service = QString::fromLatin1(Service);
    const QString path = QString::fromLatin1(Path);
    const QString interface = QString::fromLatin1(Interface);
    m_bus.connect(service, path, interface, QStringLiteral("ActionInvoked"), this,
                  SLOT(onActionInvoked(uint, QString)));
    m_bus.connect(service, path, interface, QStringLiteral("NotificationClosed"), this,
                  SLOT(onNotificationClosed(uint, uint)));
    m_watcher = new QDBusServiceWatcher(service, m_bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] { serverChanged(); });
}

void DBusNotifications::send(const Note &note) {
    if (note.key.isEmpty())
        return;
    if (!m_bus.isConnected()) {
        // No session bus: nothing shows.
        const QString key = note.key;
        QTimer::singleShot(0, this, [this, key] { emit closed(key); });
        return;
    }
    if (m_capabilities != Capabilities::Known) {
        for (int i = int(m_queue.size()) - 1; i >= 0; i--) {
            if (m_queue.at(i).key == note.key)
                m_queue.removeAt(i);
        }
        m_queue.append(note);
        while (m_queue.size() > MaxQueued)
            reportClosed(m_queue.takeFirst().key);
        askCapabilities();
        return;
    }
    Shown &s = m_shown[note.key];
    if (s.pending) {
        s.next = note;
        s.withdrawn = false;
        return;
    }
    dispatch(note);
}

void DBusNotifications::withdraw(const QString &key) {
    for (int i = int(m_queue.size()) - 1; i >= 0; i--) {
        if (m_queue.at(i).key == key) {
            m_queue.removeAt(i);
            reportClosed(key);
        }
    }
    const auto it = m_shown.find(key);
    if (it == m_shown.end())
        return;
    if (it->pending) {
        // Its id is not known yet: closed once the server names it.
        it->withdrawn = true;
        it->next.reset();
        return;
    }
    close(it->id);
    forget(key);
    emit closed(key);
}

void DBusNotifications::askCapabilities() {
    if (m_capabilities != Capabilities::Unknown)
        return;
    m_capabilities = Capabilities::Asking;
    const quint64 generation = m_generation;
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(methodCall("GetCapabilities")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, generation](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (generation == m_generation)
            capabilitiesArrived(w);
    });
}

void DBusNotifications::capabilitiesArrived(QDBusPendingCallWatcher *watcher) {
    const QDBusPendingReply<QStringList> reply = *watcher;
    // A server that cannot say what it does gets the plainest
    // notification: plain text, no actions.
    m_caps = reply.isError() ? QStringList() : reply.value();
    m_capabilities = Capabilities::Known;
    const QList<Note> queue = m_queue;
    m_queue.clear();
    for (const Note &note : queue)
        send(note);
}

void DBusNotifications::serverChanged() {
    // The ids were the old server's; what it showed is gone with it.
    m_generation++;
    m_capabilities = Capabilities::Unknown;
    m_caps.clear();
    const QStringList keys = m_shown.keys();
    m_shown.clear();
    m_keys.clear();
    m_recent.clear();
    for (const QString &key : keys)
        emit closed(key);
    if (!m_queue.isEmpty())
        askCapabilities();
}

void DBusNotifications::dispatch(const Note &note) {
    Shown &s = m_shown[note.key];
    s.pending = true;
    s.withdrawn = false;
    s.target = note.target;
    const Wire w = wireOf(note, m_caps);
    s.actions.clear();
    for (int i = 0; i + 1 < w.actions.size(); i += 2)
        s.actions.append(w.actions.at(i));

    QDBusMessage call = methodCall("Notify");
    call << QString::fromLatin1(AppName) << QVariant::fromValue(quint32(s.id)) << QString::fromLatin1(DesktopEntry)
         << w.summary << w.body << w.actions << w.hints << int(-1);
    const QString key = note.key;
    const quint64 generation = m_generation;
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, key, generation](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        notifyAnswered(key, generation, w);
    });
}

void DBusNotifications::notifyAnswered(const QString &key, quint64 generation, QDBusPendingCallWatcher *watcher) {
    if (generation != m_generation)
        return; // the server that was asked is gone, and the key was reported closed
    const auto it = m_shown.find(key);
    if (it == m_shown.end())
        return;
    const QDBusPendingReply<uint> reply = *watcher;
    it->pending = false;
    if (reply.isError() || reply.value() == 0) {
        // Nothing shows, and what waited behind it gets its own try.
        const std::optional<Note> next = it->next;
        if (it->id != 0)
            m_keys.remove(it->id);
        m_shown.erase(it);
        if (next)
            send(*next);
        else
            emit closed(key);
        return;
    }
    const quint32 id = reply.value();
    if (it->id != 0 && it->id != id)
        m_keys.remove(it->id);
    it->id = id;
    m_keys.insert(id, key);
    if (it->withdrawn) {
        close(id);
        forget(key);
        emit closed(key);
        return;
    }
    if (it->next) {
        const Note next = *it->next;
        it->next.reset();
        dispatch(next);
    }
}

void DBusNotifications::close(quint32 id) {
    if (id == 0)
        return;
    QDBusMessage call = methodCall("CloseNotification");
    call << QVariant::fromValue(id);
    m_bus.asyncCall(call);
}

void DBusNotifications::forget(const QString &key) {
    const auto it = m_shown.find(key);
    if (it == m_shown.end())
        return;
    if (it->id != 0) {
        m_keys.remove(it->id);
        // An action of a notification the server has just closed may
        // still be on its way.
        m_recent.append(Recent{it->id, key, it->target, it->actions});
        while (m_recent.size() > MaxRecent)
            m_recent.removeFirst();
    }
    m_shown.erase(it);
}

void DBusNotifications::reportClosed(const QString &key) {
    QTimer::singleShot(0, this, [this, key] { emit closed(key); });
}

void DBusNotifications::onActionInvoked(uint id, const QString &action) {
    QString key;
    QStringList target, actions;
    const auto live = m_keys.constFind(id);
    if (live != m_keys.constEnd()) {
        key = *live;
        const Shown s = m_shown.value(key);
        target = s.target;
        actions = s.actions;
    } else {
        for (int i = int(m_recent.size()) - 1; i >= 0; i--) {
            if (m_recent.at(i).id == id) {
                key = m_recent.at(i).key;
                target = m_recent.at(i).target;
                actions = m_recent.at(i).actions;
                break;
            }
        }
    }
    // Another application's notification, or an action the note never had.
    if (key.isEmpty() || !actions.contains(action))
        return;
    emit activated(key, action, target);
}

void DBusNotifications::onNotificationClosed(uint id, uint reason) {
    Q_UNUSED(reason);
    const auto live = m_keys.constFind(id);
    if (live == m_keys.constEnd())
        return;
    const QString key = *live;
    const auto it = m_shown.find(key);
    if (it == m_shown.end()) {
        m_keys.remove(id);
        return;
    }
    if (it->pending) {
        // Closed while its replacement is on the way: the answer names
        // what shows then.
        m_keys.remove(id);
        m_recent.append(Recent{quint32(id), key, it->target, it->actions});
        while (m_recent.size() > MaxRecent)
            m_recent.removeFirst();
        it->id = 0;
        return;
    }
    forget(key);
    emit closed(key);
}

} // namespace malachi
