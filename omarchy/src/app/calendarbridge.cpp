// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/calendarbridge.h"

#include "app/gohost.h"
#include "app/translator.h"
#include "core/apimethods.h"
#include "core/listrows.h"
#include "core/notifsink.h"
#include "core/notiftext.h"
#include "core/settings.h"

// The Go archive's own header (written by the build next to the archive):
// omcalInit, omcalAction, … and, through bridge.h, the callbacks.
#include "libomarchygo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdlib>

using namespace malachi;

namespace {

// How often the now line and "synced … ago" move while the Calendar shows
// (calendar.go calendarStatusTick).
constexpr int TickMs = 60 * 1000;

// The provider of the message list's invitation looks (listrows.h
// invitationLook): the GTK row's pill, struck subject and preview line
// (gobridge/listinvitation.go). The archive answers at once on this
// thread, through the translate and strftime callbacks of the current
// bridge; it needs no Calendar shown. A summary not read from JSON (raw
// empty) is none.
InvitationLook listInvitation(const InvitationSummary &summary, const QString &snippet) {
    QByteArray json = summary.raw.isEmpty() ? QByteArray() : QJsonDocument(summary.raw).toJson(QJsonDocument::Compact);
    QByteArray snip = snippet.toUtf8();
    char *answer = omcalListInvitation(json.data(), snip.data());
    const QJsonObject o = answer ? QJsonDocument::fromJson(QByteArray(answer)).object() : QJsonObject();
    std::free(answer);
    InvitationLook look;
    const QString kind = o.value(QLatin1String("pill")).toString();
    if (kind != QLatin1String("none"))
        look.kind = kind;
    look.title = o.value(QLatin1String("title")).toString();
    look.strike = o.value(QLatin1String("strike")).toBool();
    look.preview = o.contains(QLatin1String("preview")) ? o.value(QLatin1String("preview")).toString() : snippet;
    return look;
}

} // namespace

CalendarBridge::CalendarBridge(Connection *connection, Translator *translator, Settings *settings,
                               const Options &options, QObject *parent)
    : QObject(parent), m_translator(translator), m_settings(settings),
      m_host(GoHost::acquire(connection, translator, settings)) {
    m_samples = options.samples || !connection || qEnvironmentVariable("MALACHI_CALENDAR_SAMPLES") == QLatin1String("1");
    if (translator)
        connect(translator, &Translator::changed, this, &CalendarBridge::retranslate);
    m_tick.setInterval(TickMs);
    connect(&m_tick, &QTimer::timeout, this, [this] { action(QStringLiteral("tick")); });

    if (m_host->calendar())
        qWarning("malachi.calendar: a second calendar bridge takes the calendar over");
    m_host->setCalendar(this);
    m_host->updateCatalog();
    // The message list's invitation pills and preview lines.
    setInvitationLookProvider(&listInvitation);
    // The locale's first day of the week, Qt's Monday 1 … Sunday 7 as Go's
    // Sunday 0 … Saturday 6.
    omcalInit(m_samples ? 1 : 0, int(m_host->locale().firstDayOfWeek()) % 7);
}

CalendarBridge::~CalendarBridge() {
    if (!isCurrent())
        return;
    // Before the host may go: the calendar's calls are answered to nobody,
    // and nothing of it runs any more (the Board, if any, stays).
    omcalStop();
    // The rows have no pill without the bridge (listrows.h).
    setInvitationLookProvider(InvitationLookProvider());
    m_host->setCalendar(nullptr);
    // m_host goes with the members: the last bridge shuts the archive down.
}

CalendarBridge *CalendarBridge::instance() {
    GoHost *h = GoHost::current();
    return h ? h->calendar() : nullptr;
}

bool CalendarBridge::isCurrent() const { return m_host && m_host->calendar() == this; }

bool CalendarBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    if (name == QLatin1String("enter"))
        m_tick.start();
    else if (name == QLatin1String("leave"))
        m_tick.stop();
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omcalAction(n.data(), a.data()) != 0;
}

void CalendarBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("state")) {
        m_state = o.toVariantMap();
        emit stateChanged();
    } else if (kind == QLatin1String("detailState")) {
        m_detail = o.toVariantMap();
        emit detailChanged();
    } else if (kind == QLatin1String("editorState")) {
        m_editor = o.toVariantMap();
        emit editorChanged();
    } else if (kind == QLatin1String("editorRaise")) {
        emit editorRaised();
    } else if (kind == QLatin1String("timeZones")) {
        QStringList zones;
        const QJsonArray list = o.value("zones").toArray();
        zones.reserve(list.size());
        for (const QJsonValue &z : list)
            zones.append(z.toString());
        if (zones != m_timeZones) {
            m_timeZones = zones;
            emit timeZonesChanged();
        }
    } else if (kind == QLatin1String("closePopover")) {
        emit closePopover();
    } else if (kind == QLatin1String("toast")) {
        emit toast(o.value("text").toString());
    } else if (kind == QLatin1String("signIn")) {
        emit signInRequested(o.value("account").toString());
    } else if (kind == QLatin1String("question")) {
        emit question(o.toVariantMap());
    } else if (kind == QLatin1String("questionClosed")) {
        emit questionClosed(o.value("id").toInt());
    } else if (kind == QLatin1String("openLink")) {
        emit openLink(o.value("url").toString());
    } else if (kind == QLatin1String("showInvitation")) {
        emit showInvitation(o.value("account").toString(), o.value("message").toString());
    } else if (kind == QLatin1String("prefsState")) {
        m_prefs = o.toVariantMap();
        emit prefsChanged();
    } else if (kind == QLatin1String("prefsToast")) {
        emit prefsToast(o.value("text").toString());
    } else if (kind == QLatin1String("prefsPassword")) {
        emit passwordRequested(o.toVariantMap());
    } else if (kind == QLatin1String("caldavState")) {
        m_caldav = o.toVariantMap();
        emit caldavChanged();
    } else if (kind == QLatin1String("caldavRaise")) {
        emit caldavRaised();
    } else if (kind == QLatin1String("invitationState")) {
        const QString h = o.value("handle").toString();
        m_invitations.insert(h, o.value("state").toObject().toVariantMap());
        emit invitationChanged(h);
    } else if (kind == QLatin1String("invitationClosed")) {
        const QString h = o.value("handle").toString();
        if (m_invitations.remove(h))
            emit invitationChanged(h);
    } else if (kind == QLatin1String("showInCalendar")) {
        emit showInCalendar();
    } else if (kind == QLatin1String("alertShow")) {
        showAlert(o);
    } else if (kind == QLatin1String("alertWithdraw")) {
        if (m_sink)
            m_sink->withdraw(o.value("key").toString());
    } else if (kind == QLatin1String("present")) {
        emit presentRequested();
    } else if (kind == QLatin1String("tasksState")) {
        m_tasks = o.toVariantMap();
        emit tasksChanged();
    } else if (kind == QLatin1String("taskDetailState")) {
        m_taskDetail = o.toVariantMap();
        emit taskDetailChanged();
    } else if (kind == QLatin1String("taskEditorState")) {
        m_taskEditor = o.toVariantMap();
        emit taskEditorChanged();
    } else if (kind == QLatin1String("taskEditorRaise")) {
        emit taskEditorRaised();
    } else if (kind == QLatin1String("taskShowMessage")) {
        emit showTaskMessage(o.value("account").toString(), o.value("message").toString());
    }
}

void CalendarBridge::setNotifications(NotificationSink *sink) {
    if (m_sink)
        disconnect(m_sink, nullptr, this, nullptr);
    m_sink = sink;
    if (sink)
        connect(sink, &NotificationSink::activated, this, &CalendarBridge::alertActivated);
    // NotificationSink::closed of an alert: nothing. GNotification reports
    // no close, so in the GTK client closing an alert dismisses nothing
    // (calendar_alerts.go): it stays due for the other clients.
}

// An event's alert (alert-…) or a task's reminder (task-alert-…): the
// calendar's notifications; the sink's others are the mail's.
static bool isAlertKey(const QString &key) {
    return key.startsWith(QLatin1String("alert-")) || key.startsWith(QLatin1String("task-alert-"));
}

void CalendarBridge::showAlert(const QJsonObject &alert) {
    // presentAlert: the archive already left it out with notifications
    // off (Enabled); the sound goes with it under its own key, as the
    // mail's (Notifier).
    if (!m_sink || (m_settings && !m_settings->desktopNotifications()))
        return;
    Note note;
    note.key = alert.value("key").toString();
    if (!isAlertKey(note.key))
        return;
    note.title = notiftext::capped(alert.value("title").toString().trimmed());
    note.body = notiftext::capped(alert.value("body").toString().trimmed());
    for (const QJsonValue &v : alert.value("target").toArray())
        note.target.append(v.toString());
    for (const QJsonValue &v : alert.value("actions").toArray()) {
        const QJsonObject a = v.toObject();
        const NoteAction action{a.value("id").toString(), a.value("label").toString()};
        if (!action.id.isEmpty() && action.id != QLatin1String(NotificationSink::DefaultAction))
            note.actions.append(action);
    }
    note.sound = !m_settings || m_settings->notificationSound();
    m_sink->send(note);
}

void CalendarBridge::alertActivated(const QString &key, const QString &which, const QStringList &target) {
    // The sink's other notifications are the mail Notifier's.
    if (!isAlertKey(key))
        return;
    // A task's reminder (task-alert-…) or an event's alert (alert-…).
    action(key.startsWith(QLatin1String("task-alert-")) ? QStringLiteral("taskAlertActivated")
                                                        : QStringLiteral("alertActivated"),
           {{QStringLiteral("key"), key}, {QStringLiteral("action"), which}, {QStringLiteral("target"), target}});
}

std::optional<InvitationNotification> CalendarBridge::invitationNote(const InvitationSummary &summary) const {
    if (!isCurrent() || summary.raw.isEmpty())
        return std::nullopt;
    QByteArray json = QJsonDocument(summary.raw).toJson(QJsonDocument::Compact);
    char *answer = omcalInvitationNotification(json.data());
    const QJsonObject o = answer ? QJsonDocument::fromJson(QByteArray(answer)).object() : QJsonObject();
    std::free(answer);
    if (!o.value(QLatin1String("retitled")).toBool())
        return std::nullopt;
    InvitationNotification out;
    out.title = o.value(QLatin1String("title")).toString();
    out.body = o.value(QLatin1String("body")).toString();
    for (const QJsonValue &v : o.value(QLatin1String("actions")).toArray()) {
        const QJsonObject a = v.toObject();
        out.actions.append(NoteAction{a.value("id").toString(), a.value("label").toString()});
    }
    return out;
}

void CalendarBridge::updateCatalog() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    clearInvitationLooks();
}

void CalendarBridge::retranslate() {
    updateCatalog();
    // Every text of the state again (one state, when it differs).
    if (isCurrent())
        action(QStringLiteral("tick"));
}
