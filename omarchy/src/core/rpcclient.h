// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Transport/RPCClient.swift; Go:
// ui/internal/client.
//
// A JSON-RPC 2.0 client for the malachid unix socket. It is transport only:
// it sends requests, matches responses by id and forwards notifications.
// Reconnecting is the owner's job: connectToDaemon() is single-shot, and
// the owner (the daemon's supervisor, the application's connection state)
// calls it again after Disconnected or Failed when it wants another try.
//
// Every connection is authenticated before it is used (docs/api.md §1.4):
// connectToDaemon() runs the handshake, and the state stays Connecting
// meanwhile. A call made in any state but Ready never reaches the wire: it
// fails with CallError::NotConnected, as the Swift and Go clients' calls
// do. Calls are not queued for a later connection.
//
// The client lives on its owner's thread and never blocks it: everything is
// signals and callbacks from the event loop. A callback is called exactly
// once, always from the event loop and never from inside call() itself. A
// client that is destroyed drops its pending callbacks without calling them.
#pragma once

#include "core/apierror.h"
#include "core/handshake.h"
#include "core/lineframer.h"

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <memory>

class QLocalSocket;
class QTimer;

namespace malachi {

// How a call ended without a result.
struct CallError {
    enum class Kind {
        None,
        NotConnected, // the client is not Ready; nothing was sent
        Timeout,      // no answer in time; a late answer is dropped
        Disconnected, // the connection ended before the answer
        Daemon,       // the daemon answered with an error (`error`)
        Protocol,     // the daemon answered with something that is not an answer of the protocol
    };
    Kind kind = Kind::None;
    ApiError error; // Daemon
    QString method;

    // A sentence for a log; never for the user verbatim.
    QString text() const;
};

// The outcome of a call: a result, or an error.
struct CallResult {
    bool ok = false;
    QJsonValue result; // the "result" member, usually an object
    CallError error;

    // The result as an object; empty when it is not one.
    QJsonObject object() const { return result.toObject(); }
};

class RpcClient : public QObject {
    Q_OBJECT

public:
    enum class State {
        Disconnected, // never connected, closed, or a Ready connection ended
        Connecting,   // dialling or in the handshake; no call is accepted
        Ready,        // authenticated; calls are sent
        Failed,       // connectToDaemon() did not get to Ready (failure())
    };
    Q_ENUM(State)

    // Why connectToDaemon() did not get to Ready.
    struct Failure {
        enum class Kind {
            None,
            Transport, // nothing listens, or the connection broke
            Handshake, // a daemon that cannot or must not be used (`handshake`)
        };
        Kind kind = Kind::None;
        HandshakeFailure handshake;
        QString text; // for a log or a status line; holds no key, nonce or proof
    };

    using Callback = std::function<void(const CallResult &)>;

    // The time a call may take, as the Swift client's.
    static constexpr int DefaultCallTimeoutMs = 30000;

    explicit RpcClient(QObject *parent = nullptr);
    ~RpcClient() override;

    // Bounds dialling and the handshake of each connection together;
    // tests shorten it.
    void setHandshakeTimeout(int milliseconds) { m_handshakeTimeoutMs = milliseconds; }
    int handshakeTimeout() const { return m_handshakeTimeoutMs; }

    // Dials the socket and authenticates the connection; its key file lies
    // beside it (paths::keyPath). The state becomes Connecting at once and
    // Ready or Failed later. A connection that exists is closed first.
    void connectToDaemon(const QString &socketPath);

    // Closes the connection; the state becomes Disconnected. Pending calls
    // fail with Disconnected.
    void close();

    State state() const { return m_state; }
    bool isReady() const { return m_state == State::Ready; }
    QString socketPath() const { return m_socketPath; }
    // State Failed: why. Cleared by the next connectToDaemon().
    Failure failure() const { return m_failure; }
    // State Disconnected: why the connection ended; empty after close().
    QString disconnectReason() const { return m_disconnectReason; }

    // Performs one request and returns its id, or 0 when nothing was sent
    // (the callback then gets NotConnected). timeoutMs <= 0 means
    // DefaultCallTimeoutMs. `callback` may be empty.
    qint64 call(const QString &method, const QJsonObject &params, Callback callback, int timeoutMs = 0);
    qint64 call(const QString &method, Callback callback) { return call(method, QJsonObject(), std::move(callback)); }
    // The same for a caller that may go before the answer comes: once
    // `context` is destroyed the callback is never called, by an answer, a
    // timeout, the end of the connection or the refusal of a call that was
    // not sent, and the call is forgotten. A null context is refused: the
    // callback is dropped and nothing is sent. The client itself as the
    // context is the call without one; a caller whose callback is to
    // outlive it uses that overload.
    qint64 call(const QObject *context, const QString &method, const QJsonObject &params, Callback callback,
                int timeoutMs = 0);

    // Calls sent and not yet answered.
    int pendingCalls() const { return int(m_pending.size()); }
    // Lines of the daemon that were not JSON-RPC and were skipped, as the
    // other clients skip them. An answer whose `error` is not an error
    // object counts too, and ends its call with CallError::Kind::Protocol.
    int malformedLines() const { return m_malformedLines; }

signals:
    // Every state transition, in order.
    void stateChanged(malachi::RpcClient::State state);
    // The connection is authenticated; calls are accepted from now on.
    void ready();
    // connectToDaemon() ended in Failed. It follows stateChanged(Failed),
    // at which failure() already answers; a slot of stateChanged that
    // dials again or closes ends the attempt, and failed() is not emitted
    // for it then.
    void failed(const malachi::RpcClient::Failure &failure);
    // A Ready connection ended, by close() (an empty reason) or not.
    void disconnected(const QString &reason);
    // A notification of the daemon, in the order it sent them, never
    // before ready().
    void notification(const QString &method, const QJsonObject &params);

private:
    struct Pending {
        QString method;
        Callback callback;
        QTimer *timer = nullptr;
        // Whose call it is; `bound` tells a call without a context from
        // one whose context is gone.
        QPointer<const QObject> context;
        const QObject *rawContext = nullptr; // compared only, never read
        bool bound = false;

        bool wanted() const { return callback && (!bound || context); }
    };

    void socketConnected();
    void socketReadyRead();
    void socketEnded(const QString &reason);
    void handshakeTimedOut();
    void consume(const QByteArray &bytes, quint64 generation);
    void dispatch(const QByteArray &line);
    void callTimedOut(qint64 id);
    void contextDestroyed(QObject *context);
    qint64 send(const QObject *context, bool bound, const QString &method, const QJsonObject &params, Callback callback,
                int timeoutMs);
    void finishHandshake(quint64 generation);
    void failConnect(const Failure &failure);
    using PendingCalls = QHash<qint64, Pending>;
    // Drops the socket and hands out the calls it leaves unanswered; no
    // state change.
    PendingCalls teardown();
    // Fails each of the calls with Disconnected. Touches no member.
    static void failPending(const PendingCalls &pending);
    // A Ready connection ended by itself.
    void endReady(const QString &reason);
    void setState(State state);

    QString m_socketPath;
    QLocalSocket *m_socket = nullptr;
    QTimer *m_handshakeTimer = nullptr;
    std::unique_ptr<ClientHandshake> m_handshake;
    LineFramer m_framer;
    State m_state = State::Disconnected;
    Failure m_failure;
    QString m_disconnectReason;
    int m_handshakeTimeoutMs = rpcauth::HandshakeTimeoutMs;
    // Raised whenever the connection is dropped, so that work on a
    // connection that a slot closed meanwhile stops.
    quint64 m_generation = 0;
    qint64 m_nextId = 1;
    PendingCalls m_pending;
    int m_malformedLines = 0;
};

} // namespace malachi

Q_DECLARE_METATYPE(malachi::RpcClient::Failure)
