// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/printportal.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QObject>
#include <QTimer>

namespace {

const QString Service = QStringLiteral("org.freedesktop.portal.Desktop");
const QString ObjectPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString PrintInterface = QStringLiteral("org.freedesktop.portal.Print");
const QString RequestInterface = QStringLiteral("org.freedesktop.portal.Request");

// How long Print's answer is waited for: the job is queued by then, or
// the portal says nothing more (the PDF goes either way).
constexpr int PrintAnswerMs = 120 * 1000;

// An a{sv} inside a variant as QtDBus hands it over: a QDBusArgument
// until it is read.
QVariantMap mapOf(const QVariant &v) {
    if (v.userType() == qMetaTypeId<QDBusArgument>())
        return qdbus_cast<QVariantMap>(v.value<QDBusArgument>());
    return v.toMap();
}

// A handle_token of this process's: letters, digits and '_' only.
QString nextToken() {
    static int serial = 0;
    return QStringLiteral("malachi_print_%1").arg(++serial);
}

} // namespace

// One request of the portal (org.freedesktop.portal.Request): the call
// made, its Response awaited on the request's object path (the one the
// handle_token gives, else the one the call answered), then done once and
// the request gone. A failed call is response 2 with its error.
class PortalRequest : public QObject {
    Q_OBJECT

public:
    using Done = std::function<void(uint response, const QVariantMap &results, const QString &error)>;

    PortalRequest(const QDBusConnection &bus, Done done) : m_bus(bus), m_done(std::move(done)) {
        m_timer.setSingleShot(true);
        // Nothing more came: as if it was printed (nothing to say).
        connect(&m_timer, &QTimer::timeout, this, [this] { end(0, {}, QString()); });
    }

    void start(const QString &method, QVariantList args, QVariantMap options, int answerMs) {
        if (!m_bus.isConnected()) {
            QTimer::singleShot(0, this, [this] { end(2, {}, QStringLiteral("no session bus")); });
            return;
        }
        const QString token = nextToken();
        options.insert(QStringLiteral("handle_token"), token);
        QString sender = m_bus.baseService().mid(1);
        sender.replace(QLatin1Char('.'), QLatin1Char('_'));
        listen(ObjectPath + QStringLiteral("/request/") + sender + QLatin1Char('/') + token);
        QDBusMessage call = QDBusMessage::createMethodCall(Service, ObjectPath, PrintInterface, method);
        args.append(options);
        call.setArguments(args);
        auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            const QDBusPendingReply<QDBusObjectPath> reply = *w;
            if (reply.isError()) {
                end(2, {}, reply.error().name() + QStringLiteral(": ") + reply.error().message());
                return;
            }
            // An older portal answers another path than the token's.
            const QString path = reply.value().path();
            if (!path.isEmpty() && path != m_path) {
                unlisten();
                listen(path);
            }
        });
        if (answerMs > 0)
            m_timer.start(answerMs);
    }

public slots:
    void response(uint code, const QVariantMap &results) { end(code, results, QString()); }

private:
    void listen(const QString &path) {
        m_path = path;
        m_bus.connect(Service, path, RequestInterface, QStringLiteral("Response"), this,
                      SLOT(response(uint, QVariantMap)));
    }
    void unlisten() {
        if (m_path.isEmpty())
            return;
        m_bus.disconnect(Service, m_path, RequestInterface, QStringLiteral("Response"), this,
                         SLOT(response(uint, QVariantMap)));
        m_path.clear();
    }
    void end(uint code, const QVariantMap &results, const QString &error) {
        if (m_ended)
            return;
        m_ended = true;
        m_timer.stop();
        unlisten();
        const Done done = std::move(m_done);
        deleteLater();
        if (done)
            done(code, results, error);
    }

    QDBusConnection m_bus;
    Done m_done;
    QString m_path;
    QTimer m_timer;
    bool m_ended = false;
};

namespace {

class DesktopPrintPortal : public PrintPortal {
public:
    void preparePrint(const QString &title, PrepareDone done) override {
        auto *request = new PortalRequest(QDBusConnection::sessionBus(),
                                          [done](uint code, const QVariantMap &results, const QString &error) {
            Prepared p;
            if (!error.isEmpty()) {
                p.outcome = Outcome::Failed;
                p.error = error;
            } else if (code != 0) {
                p.outcome = Outcome::Cancelled;
            } else {
                p.outcome = Outcome::Ok;
                p.settings = mapOf(results.value(QStringLiteral("settings")));
                p.pageSetup = mapOf(results.value(QStringLiteral("page-setup")));
                p.token = results.value(QStringLiteral("token")).toUInt();
            }
            done(p);
        });
        request->start(QStringLiteral("PreparePrint"),
                       {QString(), title, QVariant::fromValue(QVariantMap()), QVariant::fromValue(QVariantMap())},
                       {{QStringLiteral("modal"), true}}, 0);
    }

    void print(const QString &title, int fd, quint32 token, PrintDone done) override {
        auto *request = new PortalRequest(QDBusConnection::sessionBus(),
                                          [done](uint code, const QVariantMap &, const QString &error) {
            Printed p;
            if (!error.isEmpty()) {
                p.outcome = Outcome::Failed;
                p.error = error;
            } else {
                p.outcome = code == 0 ? Outcome::Ok : Outcome::Cancelled;
            }
            done(p);
        });
        // The descriptor is duplicated here; the caller closes its own.
        request->start(QStringLiteral("Print"), {QString(), title, QVariant::fromValue(QDBusUnixFileDescriptor(fd))},
                       {{QStringLiteral("token"), QVariant::fromValue(uint(token))}}, PrintAnswerMs);
    }
};

} // namespace

std::shared_ptr<PrintPortal> makeDesktopPrintPortal() {
    return std::make_shared<DesktopPrintPortal>();
}

#include "printportal.moc"
