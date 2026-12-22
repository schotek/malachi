// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/gohost.h"

#include "app/assistantbridge.h"
#include "app/boardbridge.h"
#include "app/calendarbridge.h"
#include "app/contactsbridge.h"
#include "app/printbridge.h"
#include "app/rulesbridge.h"
#include "app/storagebridge.h"
#include "app/syncbridge.h"
#include "app/signaturebridge.h"
#include "app/translator.h"
#include "core/apierror.h"
#include "core/apimethods.h"
#include "core/connection.h"
#include "core/listformat.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"
#include "core/settings.h"

// The Go archive's own header (written by the build next to the archive):
// omgoDrain, omgoReply, … and, through bridge.h, the callbacks.
#include "libomarchygo.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>

#include <signal.h>

using namespace malachi;

namespace {

// The host the archive talks to. The archive's threads read it under the
// mutex to queue onto it; the main thread, which alone sets it, reads it
// as it is.
std::atomic<GoHost *> s_current{nullptr};
QMutex currentLock;
// The bridges' share of it (main thread only).
std::weak_ptr<GoHost> s_shared;

// The prefixes of the Board's events (gobridge/board.go) and the
// Assistant menu's (gobridge/assistant.go).
constexpr char BoardPrefix[] = "board.";
constexpr char AssistantPrefix[] = "assistant.";
// Signed mail's (gobridge/signatures.go).
constexpr char SignaturePrefix[] = "signature.";
// The mail rules' (gobridge/rules.go).
constexpr char RulesPrefix[] = "rules.";
// The Contacts window's (gobridge/contacts.go).
constexpr char ContactsPrefix[] = "contacts.";
// The printing's (gobridge/printing.go).
constexpr char PrintPrefix[] = "print.";
// The web storage assistant's (gobridge/storage.go).
constexpr char StoragePrefix[] = "storage.";
// The sync group's (gobridge/syncgroup.go).
constexpr char SyncPrefix[] = "sync.";

// A copy the archive owns and frees (malloc).
char *owned(const QByteArray &bytes) {
    char *out = static_cast<char *>(std::malloc(size_t(bytes.size()) + 1));
    if (out) {
        std::memcpy(out, bytes.constData(), size_t(bytes.size()));
        out[bytes.size()] = '\0';
    }
    return out;
}

char *owned(const QString &text) { return owned(text.toUtf8()); }

// Any JSON value as text; QJsonDocument writes only objects and arrays.
QByteArray jsonText(const QJsonValue &value) {
    if (value.isObject())
        return QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
    if (value.isArray())
        return QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact);
    const QByteArray wrapped = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return wrapped.mid(1, wrapped.size() - 2);
}

// Any JSON text as a value; undefined when it is none.
QJsonValue jsonValue(const QByteArray &text) {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson("[" + text + "]", &error);
    if (error.error != QJsonParseError::NoError || doc.array().size() != 1)
        return QJsonValue(QJsonValue::Undefined);
    return doc.array().at(0);
}

// The kinds of CallError as the archive names them (gobridge/host.go).
QString kindName(CallError::Kind kind) {
    switch (kind) {
    case CallError::Kind::NotConnected:
        return QStringLiteral("notConnected");
    case CallError::Kind::Disconnected:
        return QStringLiteral("disconnected");
    case CallError::Kind::Timeout:
        return QStringLiteral("timeout");
    case CallError::Kind::Daemon:
        return QStringLiteral("daemon");
    default:
        return QStringLiteral("protocol");
    }
}

// A failed call as omgoReply's error JSON.
QByteArray failureJson(const CallError &error) {
    QJsonObject out{{"kind", kindName(error.kind)}};
    if (error.kind == CallError::Kind::Daemon) {
        QJsonObject e{{"code", error.error.number()}, {"message", error.error.message}};
        if (!error.error.data.isUndefined())
            e.insert("data", error.error.data);
        out.insert("error", e);
    }
    return QJsonDocument(out).toJson(QJsonDocument::Compact);
}

// The inverse, for rpcText.
CallError callErrorOf(const QByteArray &json) {
    CallError out;
    out.kind = CallError::Kind::Protocol;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QString kind = o.value("kind").toString();
    if (kind == QLatin1String("notConnected"))
        out.kind = CallError::Kind::NotConnected;
    else if (kind == QLatin1String("disconnected"))
        out.kind = CallError::Kind::Disconnected;
    else if (kind == QLatin1String("timeout"))
        out.kind = CallError::Kind::Timeout;
    else if (kind == QLatin1String("daemon") && ApiError::fromJson(o.value("error"), &out.error))
        out.kind = CallError::Kind::Daemon;
    return out;
}

void replyFailure(qint64 id, CallError::Kind kind) {
    CallError e;
    e.kind = kind;
    QByteArray failure = failureJson(e);
    omgoReply(id, nullptr, failure.data());
}

QString text(const char *s) { return s ? QString::fromUtf8(s) : QString(); }

// The notifications the archive takes (gobridge/dispatch.go hands each to
// the Calendar and the Board, and each decides again): the calendar's four
// (calendardata.IsCalendarNotification), the board's three (its
// notify.signaturesChanged signed mail's too), the
// profile's (Preferences → AI → About You, gobridge/board_profile.go), the
// event proposals' of the panel's cards (gobridge/assistant_calendar.go)
// and of the task proposals (gobridge/assistant_tasks.go), the events of
// the daemon's assistant over an AI provider account
// (gobridge/ai_provider.go), the mail rules' (gobridge/rules.go), the
// Contacts window's (gobridge/contacts.go) and the sync group's
// (gobridge/syncgroup.go). The rest is not written out for nothing.
bool forArchive(const QString &method) {
    static const char *const methods[] = {notify::CalendarChanged,    notify::CalendarState,  notify::EventAlert,
                                          notify::InvitationsChanged, notify::BoardChanged,   notify::MessagesChanged,
                                          notify::SignaturesChanged,  notify::AssistantProfileChanged,
                                          notify::AssistantEvent,     notify::EventProposalChanged, notify::RulesChanged,
                                          notify::ContactsChanged,    notify::TasksChanged,   notify::TaskAlert,
                                          notify::TaskProposalChanged, notify::SyncGroupState,
                                          notify::SyncSettingsChanged};
    for (const char *m : methods)
        if (method == QLatin1String(m))
            return true;
    return false;
}

} // namespace

CallError callErrorOfFailure(const QByteArray &failure) { return callErrorOf(failure); }

// The callbacks of bridge.h. wake and call come from the archive's
// threads: they only queue onto the host. The others come on the main
// thread from inside a call of a bridge into the archive and answer at
// once, or (emitEvent) queue what they were given. (Not "emit": Qt's
// keyword.)
struct GoHost::Callbacks {
    static void wake() {
        QMutexLocker lock(&currentLock);
        if (GoHost *h = s_current.load())
            QMetaObject::invokeMethod(h, [] { omgoDrain(); }, Qt::QueuedConnection);
    }

    static void call(int64_t id, const char *method, const char *params, int64_t timeoutMs) {
        const QString m = text(method);
        const QByteArray p(params ? params : "");
        {
            QMutexLocker lock(&currentLock);
            if (GoHost *h = s_current.load()) {
                QMetaObject::invokeMethod(
                    h, [h, id, m, p, timeoutMs] { h->call(id, m, p, timeoutMs); }, Qt::QueuedConnection);
                return;
            }
        }
        // Nobody to make it: the sources read it as no connection.
        replyFailure(id, CallError::Kind::NotConnected);
    }

    static void emitEvent(const char *kind, const char *json) {
        GoHost *h = s_current.load();
        if (!h)
            return;
        const QString k = text(kind);
        const QByteArray j(json ? json : "");
        QMetaObject::invokeMethod(h, [h, k, j] { h->handle(k, j); }, Qt::QueuedConnection);
    }

    static char *translate(int op, const char *a, const char *b, int64_t n) {
        GoHost *h = s_current.load();
        return h ? owned(h->translate(op, text(a), text(b), n)) : nullptr;
    }

    static char *strftime(int64_t unixSeconds, int32_t offsetSeconds, const char *format) {
        GoHost *h = s_current.load();
        return h ? owned(h->strftime(unixSeconds, offsetSeconds, text(format))) : nullptr;
    }

    static char *rpcText(const char *what, const char *failure) {
        GoHost *h = s_current.load();
        return h ? owned(h->rpcText(text(what), QByteArray(failure ? failure : ""))) : nullptr;
    }

    static char *setting(const char *key, const char *value) {
        GoHost *h = s_current.load();
        if (!h)
            return nullptr;
        const QByteArray v(value ? value : "");
        const QByteArray out = h->setting(text(key), value ? &v : nullptr);
        return out.isNull() ? nullptr : owned(out);
    }
};

std::shared_ptr<GoHost> GoHost::acquire(Connection *connection, Translator *translator, Settings *settings) {
    if (std::shared_ptr<GoHost> alive = s_shared.lock()) {
        if (alive->m_connection != connection || alive->m_translator != translator || alive->m_settings != settings)
            qWarning("malachi.gohost: a bridge over another connection shares the archive's host");
        return alive;
    }
    std::shared_ptr<GoHost> made(new GoHost(connection, translator, settings));
    s_shared = made;
    return made;
}

GoHost *GoHost::current() { return s_current.load(); }

namespace {

// signalsOnStack gives every handler of non-Go code that lacks SA_ONSTACK
// the flag. cgo's rule: a signal may arrive on a thread of the Go archive
// while it runs a goroutine on a stack of a few kilobytes; a handler
// without SA_ONSTACK then runs on that stack, overwrites what lies beyond
// it and the archive dies later at an address of its own stack. Qt,
// QtWebEngine and the libraries they load install handlers of their own,
// some only once they are first used, so this runs again now and then.
void signalsOnStack() {
    for (int sig = 1; sig < NSIG; ++sig) {
        if (sig == SIGKILL || sig == SIGSTOP)
            continue;
        struct sigaction a;
        if (::sigaction(sig, nullptr, &a) != 0)
            continue;
        const bool handled = (a.sa_flags & SA_SIGINFO) ? a.sa_sigaction != nullptr
                                                        : a.sa_handler != SIG_DFL && a.sa_handler != SIG_IGN;
        if (!handled || (a.sa_flags & SA_ONSTACK))
            continue;
        a.sa_flags |= SA_ONSTACK;
        ::sigaction(sig, &a, nullptr);
    }
}

} // namespace

GoHost::GoHost(Connection *connection, Translator *translator, Settings *settings)
    : m_connection(connection), m_translator(translator), m_settings(settings) {
    updateCatalog();
    if (settings)
        connect(settings, &Settings::changed, this, &GoHost::settingChanged);
    if (connection) {
        connect(connection, &Connection::ready, this, [] { omgoConnection(1); });
        connect(connection, &Connection::lost, this, [] { omgoConnection(0); });
        connect(connection, &Connection::notification, this, [](const QString &method, const QJsonObject &params) {
            if (method == QLatin1String(notify::AccountsChanged)) {
                omgoAccountsChanged();
                return;
            }
            if (!forArchive(method))
                return;
            QByteArray m = method.toUtf8();
            QByteArray p = QJsonDocument(params).toJson(QJsonDocument::Compact);
            omgoNotify(m.data(), p.data());
        });
    }

    static const omgo_callbacks table{&Callbacks::wake,      &Callbacks::call,     &Callbacks::emitEvent,
                                      &Callbacks::translate, &Callbacks::strftime, &Callbacks::rpcText,
                                      &Callbacks::setting};
    {
        QMutexLocker lock(&currentLock);
        s_current.store(this);
    }
    omgo_set_callbacks(&table);
    // A drain of its own: what a host before this one left queued woke
    // that host (the loop wakes once until it is drained), so nothing
    // would wake this one for it.
    QMetaObject::invokeMethod(this, [] { omgoDrain(); }, Qt::QueuedConnection);
    // The handlers there are now, and those that come later.
    signalsOnStack();
    auto *onStack = new QTimer(this);
    onStack->setInterval(2000);
    connect(onStack, &QTimer::timeout, this, [] { signalsOnStack(); });
    onStack->start();
}

GoHost::~GoHost() {
    // Before the callbacks go: the calls still waiting fail, and nothing
    // of either bridge runs any more.
    omgoShutdown();
    {
        QMutexLocker lock(&currentLock);
        if (s_current.load() == this)
            s_current.store(nullptr);
    }
    omgo_set_callbacks(nullptr);
}

void GoHost::setCalendar(CalendarBridge *calendar) { m_calendar = calendar; }

void GoHost::setBoard(BoardBridge *board) { m_board = board; }

void GoHost::setAssistant(AssistantBridge *assistant) { m_assistant = assistant; }

void GoHost::setSignatures(SignatureBridge *signatures) { m_signatures = signatures; }

void GoHost::setRules(RulesBridge *rules) { m_rules = rules; }

void GoHost::setContacts(ContactsBridge *contacts) { m_contacts = contacts; }

void GoHost::setPrint(PrintBridge *print) { m_print = print; }

void GoHost::setStorage(StorageBridge *storage) { m_storage = storage; }

void GoHost::setSync(SyncBridge *sync) { m_sync = sync; }

void GoHost::updateCatalog() {
    m_catalog = m_translator ? m_translator->catalog() : Catalog();
    // The locale the translator set for the application: it keeps the
    // region of a language asked for with one ("en-GB": the week from
    // Monday), which the catalog's language ("en") does not have.
    m_locale = QLocale();
}

void GoHost::handle(const QString &kind, const QByteArray &json) {
    if (kind.startsWith(QLatin1String(BoardPrefix))) {
        if (m_board)
            m_board->handle(kind.mid(int(std::strlen(BoardPrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(AssistantPrefix))) {
        if (m_assistant)
            m_assistant->handle(kind.mid(int(std::strlen(AssistantPrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(SignaturePrefix))) {
        if (m_signatures)
            m_signatures->handle(kind.mid(int(std::strlen(SignaturePrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(RulesPrefix))) {
        if (m_rules)
            m_rules->handle(kind.mid(int(std::strlen(RulesPrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(ContactsPrefix))) {
        if (m_contacts)
            m_contacts->handle(kind.mid(int(std::strlen(ContactsPrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(PrintPrefix))) {
        if (m_print)
            m_print->handle(kind.mid(int(std::strlen(PrintPrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(StoragePrefix))) {
        if (m_storage)
            m_storage->handle(kind.mid(int(std::strlen(StoragePrefix))), json);
        return;
    }
    if (kind.startsWith(QLatin1String(SyncPrefix))) {
        if (m_sync)
            m_sync->handle(kind.mid(int(std::strlen(SyncPrefix))), json);
        return;
    }
    if (m_calendar)
        m_calendar->handle(kind, json);
}

void GoHost::call(qint64 id, const QString &method, const QByteArray &params, qint64 timeoutMs) {
    if (!m_connection) {
        replyFailure(id, CallError::Kind::NotConnected);
        return;
    }
    const QJsonObject p = QJsonDocument::fromJson(params).object();
    // The call ends with the host (context this): the archive's calls
    // failed at its shutdown before.
    m_connection->client()->call(
        this, method, p,
        [id](const CallResult &r) {
            if (r.ok) {
                QByteArray result = jsonText(r.result);
                omgoReply(id, result.data(), nullptr);
                return;
            }
            QByteArray failure = failureJson(r.error);
            omgoReply(id, nullptr, failure.data());
        },
        int(qBound(qint64(0), qint64(timeoutMs), qint64(std::numeric_limits<int>::max()))));
}

void GoHost::settingChanged(const QString &key) {
    // Every key, once the setter that wrote it has returned; the archive
    // picks (gobridge/dispatch.go settingsChangedAll). Another window's
    // Not Now, or a removed account's offers pruned: the calendar's
    // sidebar again. The board's keys are its own to write; it follows
    // Mail's chat (the layout and the shortening of its bubbles) and the
    // assistant's keys (its triage and Suggest Reply; it writes the two
    // consents itself, and follows them as GTK follows GSettings), as the
    // Assistant menu does (whether it shows, its target, its provider).
    // The sync group's settings (gobridge/syncgroup.go) put what the user
    // changed of the shared keys, and see their own writes come back.
    QMetaObject::invokeMethod(
        this,
        [key] {
            QByteArray k = key.toUtf8();
            omgoSettingsChanged(k.data());
        },
        Qt::QueuedConnection);
}

QString GoHost::translate(int op, const QString &a, const QString &b, qint64 n) const {
    switch (op) {
    case OMGO_N:
        // The form alone: the Go helpers format it themselves.
        return m_catalog.nPattern(a, b, n);
    case OMGO_C:
        return m_catalog.c(a, b);
    default:
        return m_catalog.t(a);
    }
}

QString GoHost::strftime(qint64 unixSeconds, int offsetSeconds, const QString &format) const {
    const QDateTime t = QDateTime::fromSecsSinceEpoch(unixSeconds, QTimeZone::fromSecondsAheadOfUtc(offsetSeconds));
    return listformat::strftime(t, format, m_locale);
}

QString GoHost::rpcText(const QString &what, const QByteArray &failure) const {
    return reading::rpcErrorText(what, callErrorOf(failure), m_catalog);
}

QByteArray GoHost::setting(const QString &key, const QByteArray *value) {
    if (!m_settings)
        return QByteArray();
    if (value) {
        const QJsonValue v = jsonValue(*value);
        if (!v.isUndefined())
            m_settings->setValue(key, v.toVariant());
        return QByteArray();
    }
    const QVariant held = m_settings->value(key);
    if (!held.isValid())
        return QByteArray();
    return jsonText(QJsonValue::fromVariant(held));
}
