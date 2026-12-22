// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The host of the Go archive (omarchy/gobridge, libomarchygo.a): what the
// Calendar (calendarbridge.h), the Board (boardbridge.h) and the Assistant
// menu (assistantbridge.h) share of it. One Go runtime lives in the
// process, so one table of callbacks (gobridge/bridge.h omgo_callbacks)
// serves them all, and this object owns it:
//
// - wake: the archive queued functions for the main thread; omgoDrain runs
//   there, soon;
// - call: a call to the daemon, made on the main thread through the
//   Connection's RpcClient and answered with omgoReply exactly once (no
//   connection: notConnected at once);
// - event: something for a window, queued onto the main thread and handed
//   by its kind to the Calendar's bridge, or, prefixed "board.", to the
//   Board's, or, prefixed "assistant.", to the Assistant menu's, or,
//   prefixed "signature.", to signed mail's (signaturebridge.h), or,
//   prefixed "rules.", to the mail rules' (rulesbridge.h), or, prefixed
//   "contacts.", to the Contacts window's (contactsbridge.h), or, prefixed
//   "storage.", to the web storage assistant's (storagebridge.h), or,
//   prefixed "sync.", to the sync group's (syncbridge.h) (each
//   without the prefix);
// - translate, strftime, rpcText, setting: answered at once on the main
//   thread from the shared catalogs (the GTK msgids, po/), listformat::
//   strftime in the user's language, reading::rpcErrorText and Settings.
//
// What the daemon and the application say goes to both bridges in the
// archive (gobridge/dispatch.go): the connection's ready and lost
// (omgoConnection), notify.accountsChanged (omgoAccountsChanged), the
// calendar's and the board's notifications (omgoNotify) and a change of
// account-services-dismissed (omgoSettingsChanged).
//
// The host lives as long as any bridge holds it (acquire); the last one to
// go shuts the archive down (omgoShutdown: the calls still waiting fail)
// and empties the table, once. A bridge going alone stops only its own
// side (omcalStop, omboardStop, omassistantStop).
#pragma once

#include "core/catalog.h"

#include <QByteArray>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QString>

#include <memory>

class AssistantBridge;
class BoardBridge;
class CalendarBridge;
class ContactsBridge;
class PrintBridge;
class RulesBridge;
class SignatureBridge;
class StorageBridge;
class SyncBridge;
class Translator;

namespace malachi {
class Connection;
class Settings;
struct CallError;
}

// A failed call as the archive writes it (gobridge host.go FailureJSON):
// the CallError the daemon's answer was (the board's inline editor turns
// Discard's failure into the draft controller's own toast).
malachi::CallError callErrorOfFailure(const QByteArray &failure);

class GoHost : public QObject {
    Q_OBJECT

public:
    // The host of the process: the one alive, else a new one over
    // connection, translator and settings (not owned; they outlive it, and
    // a second bridge passes the same).
    static std::shared_ptr<GoHost> acquire(malachi::Connection *connection, Translator *translator,
                                           malachi::Settings *settings);
    // The host alive; null when there is none.
    static GoHost *current();
    ~GoHost() override;

    // The bridges the archive's events go to; null none. A bridge sets
    // itself as it is made and clears itself as it goes (only when it is
    // still the one set).
    void setCalendar(CalendarBridge *calendar);
    void setBoard(BoardBridge *board);
    void setAssistant(AssistantBridge *assistant);
    void setSignatures(SignatureBridge *signatures);
    void setRules(RulesBridge *rules);
    void setContacts(ContactsBridge *contacts);
    void setPrint(PrintBridge *print);
    void setStorage(StorageBridge *storage);
    void setSync(SyncBridge *sync);
    CalendarBridge *calendar() const { return m_calendar; }
    BoardBridge *board() const { return m_board; }
    AssistantBridge *assistant() const { return m_assistant; }
    SignatureBridge *signatures() const { return m_signatures; }
    RulesBridge *rules() const { return m_rules; }
    ContactsBridge *contacts() const { return m_contacts; }
    PrintBridge *print() const { return m_print; }
    StorageBridge *storage() const { return m_storage; }
    SyncBridge *sync() const { return m_sync; }

    // Takes the translator's catalog and locale again, at once.
    void updateCatalog();
    // The user's formatting locale (the calendar's first day of the week).
    QLocale locale() const { return m_locale; }

private:
    struct Callbacks;

    GoHost(malachi::Connection *connection, Translator *translator, malachi::Settings *settings);

    // On the main thread, queued from the archive's callbacks.
    void handle(const QString &kind, const QByteArray &json);
    void call(qint64 id, const QString &method, const QByteArray &params, qint64 timeoutMs);
    void settingChanged(const QString &key);

    // The archive's callbacks on the main thread, answered at once.
    QString translate(int op, const QString &a, const QString &b, qint64 n) const;
    QString strftime(qint64 unixSeconds, int offsetSeconds, const QString &format) const;
    QString rpcText(const QString &what, const QByteArray &failure) const;
    QByteArray setting(const QString &key, const QByteArray *value);

    QPointer<malachi::Connection> m_connection;
    Translator *m_translator;
    malachi::Settings *m_settings;
    malachi::Catalog m_catalog;
    QLocale m_locale;
    // Plain pointers: each bridge clears itself in its destructor.
    CalendarBridge *m_calendar = nullptr;
    BoardBridge *m_board = nullptr;
    AssistantBridge *m_assistant = nullptr;
    SignatureBridge *m_signatures = nullptr;
    RulesBridge *m_rules = nullptr;
    ContactsBridge *m_contacts = nullptr;
    PrintBridge *m_print = nullptr;
    StorageBridge *m_storage = nullptr;
    SyncBridge *m_sync = nullptr;
};
