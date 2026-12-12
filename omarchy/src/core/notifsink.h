// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Where desktop notifications go: what the GTK client leaves to
// GNotification (gio.Application.SendNotification, WithdrawNotification and
// the application action a click activates). The session bus stands behind
// it (core/notifdbus.h); the tests put a fake there.
//
// Every text of a Note is plain text and may be hostile (a sender's name,
// a subject): a sink never lets a notification server read it as markup.
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace malachi {

// A button of a notification.
struct NoteAction {
    QString id;    // what activated() names; never NotificationSink::DefaultAction
    QString label; // a text of this client, translated
};

// One desktop notification.
struct Note {
    // Names the notification: a note sent under the key of one that still
    // shows replaces it, and withdraw() takes the key.
    QString key;
    QString title; // one line
    QString body;
    // Handed back by activated(); opaque to the sink.
    QStringList target;
    // Whether the notification server may play the sound of new mail.
    bool sound = false;
    QList<NoteAction> actions;
};

class NotificationSink : public QObject {
    Q_OBJECT

public:
    // The action of a click on the notification itself.
    static constexpr char DefaultAction[] = "default";

    using QObject::QObject;

    // Shows the note, in place of the one of the same key when that still
    // shows.
    virtual void send(const Note &note) = 0;
    // Takes back the notification of the key; nothing when none shows.
    virtual void withdraw(const QString &key) = 0;

signals:
    // The user clicked the notification (DefaultAction) or one of its
    // buttons. `target` is the note's, as it was sent; it came back over a
    // public bus and is checked like any input.
    void activated(const QString &key, const QString &action, const QStringList &target);
    // The notification no longer shows: it expired, was dismissed or was
    // withdrawn.
    void closed(const QString &key);
};

} // namespace malachi
