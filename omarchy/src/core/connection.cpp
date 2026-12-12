// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/connection.h"

#include "core/apimethods.h"
#include "core/daemonlocator.h"
#include "core/paths.h"

#include <QEventLoop>
#include <QLoggingCategory>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcConnection, "malachi.connection")

// connection.go maxConnWarned: bounds what is remembered of refusals, whose
// texts the peer on the socket chooses.
constexpr int MaxWarned = 16;

} // namespace

// --- ConnectionView ----------------------------------------------------------

ConnectionView ConnectionView::next(const ConnectionView &previous, State state, int daemonProtocol) {
    ConnectionView view;
    view.state = state;
    view.mismatch = state == State::Connecting ? previous.mismatch : daemonProtocol;
    return view;
}

bool ConnectionView::backendProtocol(int *version) const {
    int found = 0;
    bool mismatched = false;
    if (mismatch != 0) {
        found = mismatch;
        mismatched = true;
    } else if (state == State::Connected && info && info->protocolVersion != ProtocolVersion) {
        found = info->protocolVersion;
        mismatched = true;
    }
    if (version)
        *version = found;
    return mismatched;
}

ConnectionView::Line ConnectionView::line() const {
    if (backendProtocol())
        return Line::Mismatch;
    switch (state) {
    case State::Connecting: return Line::Connecting;
    case State::Disconnected: return Line::Unavailable;
    case State::Connected: break;
    }
    return Line::Connected;
}

bool ConnectionView::operator==(const ConnectionView &o) const {
    const bool sameInfo = info.has_value() == o.info.has_value()
                          && (!info || (info->version == o.info->version && info->protocolVersion == o.info->protocolVersion
                                        && info->pid == o.info->pid && info->storePath == o.info->storePath));
    return state == o.state && mismatch == o.mismatch && infoFailed == o.infoFailed && sameInfo;
}

// --- Connection --------------------------------------------------------------

Connection::Connection(const QString &socket, const QString &daemonPath, QObject *parent)
    : QObject(parent), m_supervisor(socket, daemonPath) {
    connect(&m_supervisor, &DaemonSupervisor::ready, this, [this] { ensured(QString()); });
    connect(&m_supervisor, &DaemonSupervisor::failed, this, &Connection::ensured);
    connect(&m_supervisor, &DaemonSupervisor::stopped, this, [this] {
        if (m_stopping)
            emit stopped();
    });
    connect(&m_client, &RpcClient::ready, this, &Connection::clientReady);
    connect(&m_client, &RpcClient::failed, this, &Connection::clientFailed);
    connect(&m_client, &RpcClient::disconnected, this, &Connection::clientDisconnected);
    connect(&m_client, &RpcClient::notification, this, [this](const QString &method, const QJsonObject &params) {
        if (m_ready)
            emit notification(method, params);
    });
    connect(&m_retry, &QTimer::timeout, this, [this] {
        // Only a dead socket is retried; an attempt underway is left to end.
        if (m_view.state == ConnectionView::State::Disconnected)
            attempt();
    });
}

Connection::~Connection() = default;

Connection *Connection::forProcess(QObject *parent) {
    const QString socket = paths::socketPath(QProcessEnvironment::systemEnvironment());
    const DaemonLocation daemon = DaemonLocator::locate();
    if (!daemon.found() && !daemon.disabled())
        qCInfo(lcConnection, "no daemon to start: %s", qPrintable(daemon.error));
    return new Connection(socket, daemon.path, parent);
}

void Connection::setTiming(const Timing &timing) {
    m_timing = timing;
    if (m_retry.isActive())
        m_retry.start(m_timing.reconnectIntervalMs);
}

void Connection::start() {
    if (m_started || m_stopping)
        return;
    m_started = true;
    if (!paths::socketPathFits(m_supervisor.socket())) {
        // Neither bind() nor connect() takes it; a daemon started with it
        // would only exit, again and again.
        qCWarning(lcConnection, "the socket path is %lld bytes, the system allows %d: %s (set MALACHI_SOCKET to a shorter path)",
                  qlonglong(m_supervisor.socket().toUtf8().size()), paths::MaxSocketPathBytes,
                  qPrintable(m_supervisor.socket()));
        setView(ConnectionView::next(m_view, ConnectionView::State::Disconnected, 0), QLatin1String(ReasonSocketPath));
        return;
    }
    m_retry.start(m_timing.reconnectIntervalMs);
    attempt();
}

void Connection::attempt() {
    if (m_stopping || m_ensuring || m_view.state == ConnectionView::State::Connected)
        return;
    ++m_attempts;
    setView(ConnectionView::next(m_view, ConnectionView::State::Connecting, 0), QString());
    // First the daemon is brought up or found running, then the socket is
    // dialled, whatever the supervisor said: something may answer there
    // all the same.
    m_ensuring = true;
    m_supervisor.ensure();
}

void Connection::ensured(const QString &failure) {
    if (!m_ensuring)
        return;
    m_ensuring = false;
    if (m_stopping)
        return;
    m_ensureFailure = failure;
    if (!failure.isEmpty())
        qCDebug(lcConnection, "backend not started: %s", qPrintable(failure));
    m_client.connectToDaemon(m_supervisor.socket());
}

void Connection::clientReady() {
    m_warned.clear();
    const quint64 generation = ++m_generation;
    setView(ConnectionView::next(m_view, ConnectionView::State::Connected, 0), QString());
    m_client.call(
        QLatin1String(method::SystemInfo), QJsonObject(),
        [this, generation](const CallResult &result) { systemInfoAnswered(result, generation); },
        m_timing.systemInfoTimeoutMs);
}

void Connection::systemInfoAnswered(const CallResult &result, quint64 generation) {
    // The connection this answer was for is gone.
    if (generation != m_generation || m_view.state != ConnectionView::State::Connected)
        return;
    ConnectionView view = m_view;
    SystemInfo info;
    QString problem;
    if (result.ok && SystemInfo::fromJson(result.result, &info, &problem)) {
        view.info = info;
    } else {
        qCWarning(lcConnection, "system.info: %s", qPrintable(result.ok ? problem : result.error.text()));
        view.infoFailed = true;
    }
    setView(view, QString());
    int version = 0;
    if (view.backendProtocol(&version)) {
        // A daemon runs, but this client cannot use it: nothing is loaded.
        qCWarning(lcConnection, "the daemon speaks protocol %d, this client %d", version, ProtocolVersion);
        return;
    }
    setReady(true);
}

void Connection::clientFailed(const RpcClient::Failure &failure) {
    if (m_stopping)
        return;
    int daemonVersion = 0;
    QString reason = QLatin1String(ReasonTransport);
    if (failure.kind == RpcClient::Failure::Kind::Handshake) {
        if (failure.handshake.reason == HandshakeFailure::Reason::ProtocolMismatch)
            daemonVersion = failure.handshake.daemonVersion;
        reason = failure.handshake.name();
    } else if (m_ensureFailure == DaemonSupervisor::noDaemonReason()) {
        reason = QLatin1String(ReasonNoDaemon);
    } else if (!m_ensureFailure.isEmpty()) {
        reason = QLatin1String(ReasonDaemonFailed);
    }
    logRefusal(failure);
    setView(ConnectionView::next(m_view, ConnectionView::State::Disconnected, daemonVersion), reason);
}

void Connection::clientDisconnected(const QString &reason) {
    if (m_stopping)
        return;
    qCDebug(lcConnection, "backend unavailable: %s", qPrintable(reason));
    ++m_generation;
    const bool was = m_ready;
    m_ready = false;
    setView(ConnectionView::next(m_view, ConnectionView::State::Disconnected, 0), QLatin1String(ReasonLost));
    if (was)
        emit lost();
}

// connection.go logConnection: a daemon the handshake refused is worth a
// warning once per distinct text until a connection succeeds; nothing
// answering on the socket is routine while the daemon is down or starting.
void Connection::logRefusal(const RpcClient::Failure &failure) {
    if (failure.kind != RpcClient::Failure::Kind::Handshake) {
        qCDebug(lcConnection, "backend unavailable: %s", qPrintable(failure.text));
        return;
    }
    if (m_warned.contains(failure.text)) {
        qCDebug(lcConnection, "backend handshake failed: %s", qPrintable(failure.text));
        return;
    }
    if (m_warned.size() >= MaxWarned)
        m_warned.clear();
    m_warned.insert(failure.text);
    qCWarning(lcConnection, "backend handshake failed: %s", qPrintable(failure.text));
}

void Connection::setView(const ConnectionView &view, const QString &reason) {
    if (view == m_view && reason == m_reason)
        return;
    m_view = view;
    m_reason = reason;
    if (m_view.state != ConnectionView::State::Connected && m_ready) {
        m_ready = false;
    }
    emit changed();
}

void Connection::setReady(bool ready) {
    if (m_ready == ready)
        return;
    m_ready = ready;
    emit changed();
    if (ready)
        emit this->ready();
}

QString Connection::statusName() const {
    switch (m_view.line()) {
    case ConnectionView::Line::Connecting: return QStringLiteral("connecting");
    case ConnectionView::Line::Unavailable: return QStringLiteral("unavailable");
    case ConnectionView::Line::Mismatch: return QStringLiteral("mismatch");
    case ConnectionView::Line::Connected: break;
    }
    return QStringLiteral("connected");
}

int Connection::daemonProtocol() const {
    int version = 0;
    m_view.backendProtocol(&version);
    return version;
}

void Connection::shutdown() {
    if (m_stopping)
        return;
    m_stopping = true;
    m_retry.stop();
    m_ensuring = false;
    ++m_generation;
    const bool was = m_ready;
    m_ready = false;
    m_client.close();
    if (was)
        emit lost();
    m_supervisor.stop();
}

bool Connection::shutdownAndWait(int waitMs) {
    if (waitMs < 0)
        waitMs = int(m_supervisor.timing().stopTimeout.count()) + 2000;
    bool done = false;
    QEventLoop loop;
    const auto finished = connect(this, &Connection::stopped, &loop, [&] {
        done = true;
        loop.quit();
    });
    QTimer::singleShot(waitMs, &loop, &QEventLoop::quit);
    shutdown();
    if (!done)
        loop.exec();
    disconnect(finished);
    return done;
}

} // namespace malachi
