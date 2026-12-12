// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/rpcclient.h"

#include "core/jsonrpc.h"
#include "core/paths.h"

#include <QLocalSocket>
#include <QPointer>
#include <QTimer>

namespace malachi {

QString CallError::text() const {
    switch (kind) {
    case Kind::None:
        return QString();
    case Kind::NotConnected:
        return QStringLiteral("not connected to malachid");
    case Kind::Timeout:
        return QStringLiteral("%1 timed out").arg(method);
    case Kind::Disconnected:
        return QStringLiteral("connection to malachid lost");
    case Kind::Daemon:
        return error.text();
    case Kind::Protocol:
        return QStringLiteral("malachid answered %1 with a malformed error").arg(method);
    }
    return QString();
}

RpcClient::RpcClient(QObject *parent) : QObject(parent) {
    qRegisterMetaType<malachi::RpcClient::Failure>();
    m_handshakeTimer = new QTimer(this);
    m_handshakeTimer->setSingleShot(true);
    connect(m_handshakeTimer, &QTimer::timeout, this, &RpcClient::handshakeTimedOut);
}

RpcClient::~RpcClient() {
    // Callbacks are dropped, not called: their targets may be gone.
    for (const Pending &p : std::as_const(m_pending))
        delete p.timer;
    m_pending.clear();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
}

void RpcClient::setState(State state) {
    if (state == m_state)
        return;
    m_state = state;
    emit stateChanged(state);
}

RpcClient::PendingCalls RpcClient::teardown() {
    ++m_generation;
    m_handshakeTimer->stop();
    m_handshake.reset();
    m_framer.clear();
    if (m_socket) {
        // Signals of the connection being dropped must not come back in.
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    PendingCalls pending;
    pending.swap(m_pending);
    for (const Pending &p : std::as_const(pending))
        delete p.timer;
    return pending;
}

void RpcClient::failPending(const PendingCalls &pending) {
    for (const Pending &p : pending) {
        // A callback before this one may have destroyed its context.
        if (!p.wanted())
            continue;
        CallResult r;
        r.error.kind = CallError::Kind::Disconnected;
        r.error.method = p.method;
        p.callback(r);
    }
}

void RpcClient::connectToDaemon(const QString &socketPath) {
    if (m_state == State::Ready) {
        // The connection that exists ends first, with everything that
        // says so; a slot or a callback of it may dial by itself.
        const QPointer<RpcClient> self(this);
        close();
        if (!self || m_state != State::Disconnected)
            return;
    }
    teardown();
    m_socketPath = socketPath;
    m_failure = Failure();
    m_disconnectReason.clear();

    const quint64 generation = m_generation;
    m_socket = new QLocalSocket(this);
    connect(m_socket, &QLocalSocket::connected, this, &RpcClient::socketConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &RpcClient::socketReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this,
            [this] { socketEnded(QStringLiteral("connection closed by malachid")); });
    connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError error) {
        switch (error) {
        case QLocalSocket::ServerNotFoundError:
        case QLocalSocket::ConnectionRefusedError:
            socketEnded(QStringLiteral("nothing listens on %1").arg(m_socketPath));
            break;
        case QLocalSocket::PeerClosedError:
            socketEnded(QStringLiteral("connection closed by malachid"));
            break;
        default:
            socketEnded(m_socket ? m_socket->errorString() : QStringLiteral("socket error"));
        }
    });
    m_handshakeTimer->start(m_handshakeTimeoutMs);
    const QPointer<RpcClient> self(this);
    setState(State::Connecting);
    if (!self || generation != m_generation || !m_socket)
        return; // a slot of stateChanged closed or dialled again
    m_socket->connectToServer(socketPath, QIODevice::ReadWrite);
}

void RpcClient::close() {
    const State before = m_state;
    const PendingCalls pending = teardown();
    m_disconnectReason.clear();
    const QPointer<RpcClient> self(this);
    setState(State::Disconnected);
    if (self && before == State::Ready)
        emit disconnected(QString());
    // Last, and without the client: a slot above may have destroyed it.
    failPending(pending);
}

void RpcClient::failConnect(const Failure &failure) {
    teardown();
    // failure() answers before anything is told, and failed() belongs to
    // this attempt only: a slot of stateChanged that dials again (or
    // closes, or destroys the client) has ended it, and the next attempt
    // must not be told of this one's failure.
    m_failure = failure;
    const quint64 generation = m_generation;
    const QPointer<RpcClient> self(this);
    setState(State::Failed);
    if (!self || generation != m_generation || m_state != State::Failed)
        return;
    emit failed(failure);
}

void RpcClient::socketConnected() {
    if (!m_socket || m_state != State::Connecting)
        return;
    // The socket is open; the connection is usable only once both ends
    // proved that they hold the daemon's key. The state stays Connecting.
    m_handshake = std::make_unique<ClientHandshake>(paths::keyPath(m_socketPath));
    m_socket->write(m_handshake->start());
}

void RpcClient::handshakeTimedOut() {
    if (m_state != State::Connecting)
        return;
    Failure f;
    if (m_handshake) {
        f.kind = Failure::Kind::Handshake;
        f.handshake = HandshakeFailure::timedOut();
        f.text = f.handshake.text();
    } else {
        f.kind = Failure::Kind::Transport;
        f.text = QStringLiteral("connecting to %1 timed out").arg(m_socketPath);
    }
    failConnect(f);
}

void RpcClient::socketEnded(const QString &reason) {
    if (!m_socket)
        return;
    const quint64 generation = m_generation;
    // What the daemon sent before it closed still counts: an answer and
    // the end of the connection may arrive together.
    const QByteArray last = m_socket->isOpen() ? m_socket->readAll() : QByteArray();
    if (!last.isEmpty()) {
        // A slot or a callback of what was read may destroy the client.
        const QPointer<RpcClient> self(this);
        consume(last, generation);
        if (!self || generation != m_generation)
            return;
    }
    if (m_state == State::Connecting) {
        Failure f;
        f.kind = Failure::Kind::Transport;
        f.text = reason;
        failConnect(f);
        return;
    }
    endReady(reason);
}

void RpcClient::endReady(const QString &reason) {
    const PendingCalls pending = teardown();
    m_disconnectReason = reason;
    const QPointer<RpcClient> self(this);
    setState(State::Disconnected);
    if (self)
        emit disconnected(reason);
    failPending(pending);
}

void RpcClient::socketReadyRead() {
    if (!m_socket)
        return;
    consume(m_socket->readAll(), m_generation);
}

void RpcClient::consume(const QByteArray &bytes, quint64 generation) {
    if (generation != m_generation)
        return;
    // Every signal and callback below may destroy the client.
    const QPointer<RpcClient> self(this);
    QByteArray framed = bytes;
    if (m_state == State::Connecting) {
        if (!m_handshake)
            return;
        // While the handshake runs, what the daemon sends is read by the
        // handshake alone; whatever follows the system.authenticate answer
        // goes to the framer once the state is Ready.
        QByteArray send;
        switch (m_handshake->feed(bytes, &send)) {
        case ClientHandshake::Status::Waiting:
            if (!send.isEmpty() && m_socket)
                m_socket->write(send);
            return;
        case ClientHandshake::Status::Failed: {
            // Nothing is sent after a failure.
            Failure f;
            f.kind = Failure::Kind::Handshake;
            f.handshake = m_handshake->failure();
            f.text = f.handshake.text();
            failConnect(f);
            return;
        }
        case ClientHandshake::Status::Done:
            break;
        }
        framed = m_handshake->rest();
        finishHandshake(generation);
        if (!self || generation != m_generation)
            return;
    }
    if (m_state != State::Ready || framed.isEmpty())
        return;
    QList<QByteArray> lines;
    const bool ok = m_framer.append(framed, &lines);
    for (const QByteArray &line : std::as_const(lines)) {
        dispatch(line);
        // A slot or a callback destroyed the client (no member is read
        // then) or closed the connection.
        if (!self || generation != m_generation)
            return;
    }
    if (!ok)
        endReady(QStringLiteral("a line from malachid exceeds %1 bytes").arg(m_framer.maxLine()));
}

void RpcClient::finishHandshake(quint64 generation) {
    m_handshakeTimer->stop();
    m_handshake.reset();
    const QPointer<RpcClient> self(this);
    setState(State::Ready);
    if (!self || generation != m_generation)
        return;
    emit ready();
}

void RpcClient::dispatch(const QByteArray &line) {
    jsonrpc::Envelope envelope;
    if (!jsonrpc::decode(line, &envelope)) {
        ++m_malformedLines; // skipped, as the other clients do
        return;
    }
    if (envelope.kind == jsonrpc::Envelope::Kind::Notification) {
        emit notification(envelope.method, envelope.params);
        return;
    }
    // Counted like any other line that is not of the protocol, and the
    // call it answers ends below instead of waiting for its timeout.
    if (envelope.malformedError)
        ++m_malformedLines;
    if (!envelope.hasNumericId)
        return;
    const auto it = m_pending.find(envelope.id);
    if (it == m_pending.end())
        return; // a late answer of a call that timed out
    const Pending pending = *it;
    m_pending.erase(it);
    delete pending.timer;
    if (!pending.wanted())
        return;
    CallResult r;
    if (envelope.malformedError) {
        r.error.kind = CallError::Kind::Protocol;
        r.error.method = pending.method;
    } else if (envelope.isError) {
        r.error.kind = CallError::Kind::Daemon;
        r.error.error = envelope.error;
        r.error.method = pending.method;
    } else {
        r.ok = true;
        r.result = envelope.result;
    }
    pending.callback(r);
}

qint64 RpcClient::call(const QString &method, const QJsonObject &params, Callback callback, int timeoutMs) {
    return send(nullptr, false, method, params, std::move(callback), timeoutMs);
}

qint64 RpcClient::call(const QObject *context, const QString &method, const QJsonObject &params, Callback callback,
                       int timeoutMs) {
    if (!context)
        return 0;
    return send(context, true, method, params, std::move(callback), timeoutMs);
}

void RpcClient::contextDestroyed(QObject *context) {
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        if (it->bound && it->rawContext == context) {
            delete it->timer;
            it = m_pending.erase(it);
        } else {
            ++it;
        }
    }
}

qint64 RpcClient::send(const QObject *context, bool bound, const QString &method, const QJsonObject &params,
                       Callback callback, int timeoutMs) {
    // A call bound to the client itself ends with the client, as a call
    // without a context does. Its destruction is not watched: destroyed()
    // comes from ~QObject, after ~RpcClient, and no slot of the client may
    // run then.
    if (bound && context == this) {
        context = nullptr;
        bound = false;
    }
    if (m_state != State::Ready || !m_socket) {
        if (callback) {
            // From the event loop, like every other outcome.
            const QPointer<const QObject> guard(context);
            QTimer::singleShot(0, this, [callback = std::move(callback), method, guard, bound] {
                if (bound && !guard)
                    return;
                CallResult r;
                r.error.kind = CallError::Kind::NotConnected;
                r.error.method = method;
                callback(r);
            });
        }
        return 0;
    }
    const qint64 id = m_nextId++;
    Pending pending;
    pending.method = method;
    pending.callback = std::move(callback);
    pending.context = context;
    pending.rawContext = context;
    pending.bound = bound;
    if (bound)
        connect(context, &QObject::destroyed, this, &RpcClient::contextDestroyed, Qt::UniqueConnection);
    pending.timer = new QTimer(this);
    pending.timer->setSingleShot(true);
    connect(pending.timer, &QTimer::timeout, this, [this, id] { callTimedOut(id); });
    pending.timer->start(timeoutMs > 0 ? timeoutMs : DefaultCallTimeoutMs);
    m_pending.insert(id, pending);
    m_socket->write(jsonrpc::encodeRequest(id, method, params));
    return id;
}

void RpcClient::callTimedOut(qint64 id) {
    const auto it = m_pending.find(id);
    if (it == m_pending.end())
        return;
    const Pending pending = *it;
    m_pending.erase(it);
    pending.timer->deleteLater(); // this is its own timeout slot
    if (!pending.wanted())
        return;
    CallResult r;
    r.error.kind = CallError::Kind::Timeout;
    r.error.method = pending.method;
    pending.callback(r);
}

} // namespace malachi
