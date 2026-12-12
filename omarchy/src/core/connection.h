// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The application's connection to the daemon: the port of the connection
// handling of the GTK window (ui/internal/window: reconnect and
// showConnectionState of window.go, nextConnView and backendProtocol of
// connection.go, fetchSystemInfo, statusLineFor of status.go).
//
// It owns the daemon's supervisor and the RPC client and takes them through
// one attempt after another:
//
//   ensure a daemon (found answering, or started)  DaemonSupervisor
//   dial and authenticate                          RpcClient
//   system.info                                    the daemon's version
//   ready
//
// An attempt that does not get there is tried again every
// Timing::reconnectInterval while there is no connection, as the GTK client
// does; so is a connection that ended. Whether a daemon could be ensured
// does not decide the attempt: the socket is dialled either way, as there.
//
// What a window shows of it is ConnectionView: connecting, connected,
// unavailable, or a daemon of another protocol version. A mismatch is
// sticky: the retries go through Connecting, which keeps it, so a status
// line does not flicker with every attempt.
//
// No Qt Gui, no text for the user: a window makes the sentences.
#pragma once

#include "core/apitypes.h"
#include "core/daemonsupervisor.h"
#include "core/rpcclient.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <optional>

namespace malachi {

// connection.go connView and nextConnView: what a window knows of its
// daemon connection. Pure.
struct ConnectionView {
    enum class State { Disconnected, Connecting, Connected };
    // What a status line says of the connection.
    enum class Line { Connecting, Unavailable, Mismatch, Connected };

    State state = State::Connecting; // as a window starts
    // The protocol version of a daemon the handshake refused, 0 for none.
    int mismatch = 0;
    // system.info's answer; none until it arrived or when it failed.
    std::optional<SystemInfo> info;
    bool infoFailed = false;

    // The view once the client reported `state`; daemonProtocol is the
    // version of a daemon the attempt found to speak another protocol, 0
    // otherwise. What system.info said is forgotten with every change. A
    // mismatch is kept while the next attempt is underway (Connecting) and
    // replaced by how that attempt ends.
    static ConnectionView next(const ConnectionView &previous, State state, int daemonProtocol);

    // A daemon this client cannot use because of its protocol version, and
    // that version: one the handshake refused, or one whose system.info
    // names another version on a connection the handshake accepted. What a
    // daemon said before its connection went away does not count.
    bool backendProtocol(int *version = nullptr) const;

    Line line() const;

    bool operator==(const ConnectionView &o) const;
};

class Connection : public QObject {
    Q_OBJECT
    // "connecting", "connected", "unavailable" or "mismatch".
    Q_PROPERTY(QString status READ statusName NOTIFY changed)
    // status "mismatch": the daemon's protocol version.
    Q_PROPERTY(int daemonProtocol READ daemonProtocol NOTIFY changed)
    Q_PROPERTY(int clientProtocol READ clientProtocol CONSTANT)
    // status "unavailable": why, as a class (see reason()).
    Q_PROPERTY(QString reason READ reason NOTIFY changed)
    // The daemon's version and process id once system.info answered.
    Q_PROPERTY(QString daemonVersion READ daemonVersion NOTIFY changed)
    Q_PROPERTY(qint64 daemonPid READ daemonPid NOTIFY changed)
    // Connected to a daemon this client can use; calls are answered.
    Q_PROPERTY(bool ready READ isReady NOTIFY changed)

public:
    struct Timing {
        // window.go reconnectInterval: how often a dead socket is retried.
        int reconnectIntervalMs = 5000;
        // fetchSystemInfo's bound of system.info.
        int systemInfoTimeoutMs = 3000;
    };

    // The reasons of status "unavailable".
    static constexpr char ReasonNoDaemon[] = "noDaemon";         // nothing answers and there is nothing to start
    static constexpr char ReasonDaemonFailed[] = "daemonFailed"; // the daemon could not be started or keeps exiting
    static constexpr char ReasonTransport[] = "transport";       // nothing answers, or the connection broke
    static constexpr char ReasonLost[] = "lost";                 // a connection that was used ended
    // The socket's path is longer than the system accepts
    // (paths::MaxSocketPathBytes). Nothing is started or dialled and
    // nothing is retried: only another MALACHI_SOCKET (or runtime
    // directory) and a new start change it.
    static constexpr char ReasonSocketPath[] = "socketPathTooLong";
    // A daemon the handshake refused is named by HandshakeFailure::name():
    // "keyUnavailable", "daemonUnproven", "rejected", "malformed", "timedOut".

    // A connection to the daemon listening on `socket`; daemonPath is the
    // executable to start when nothing answers there, empty to never start
    // one. Nothing happens before start().
    explicit Connection(const QString &socket, const QString &daemonPath, QObject *parent = nullptr);
    ~Connection() override;

    // The connection of this process: the socket of core/paths (so
    // MALACHI_SOCKET is honoured) and the daemon of DaemonLocator
    // (MALACHI_DAEMON, beside the binary, $PATH). Needs a QCoreApplication.
    static Connection *forProcess(QObject *parent = nullptr);

    void setTiming(const Timing &timing);
    Timing timing() const { return m_timing; }

    RpcClient *client() { return &m_client; }
    DaemonSupervisor *supervisor() { return &m_supervisor; }
    QString socket() const { return m_supervisor.socket(); }

    // Begins the first attempt and the retries. With a socket path that
    // is too long there is no attempt: the view becomes unavailable with
    // ReasonSocketPath and stays so.
    void start();

    // Ends everything: no more attempts, the connection is closed and the
    // daemon this connection started, if any, is stopped (SIGTERM, then
    // SIGKILL after the supervisor's stop timeout); stopped() follows when
    // it is gone. A daemon that was found running is left alone.
    void shutdown();
    // shutdown(), then the event loop is run until stopped() or for
    // waitMs; waitMs < 0 means the supervisor's stop timeout and a margin.
    // False when the wait ran out. For the end of main().
    bool shutdownAndWait(int waitMs = -1);

    ConnectionView view() const { return m_view; }
    QString statusName() const;
    int daemonProtocol() const;
    int clientProtocol() const { return ProtocolVersion; }
    QString reason() const { return m_view.line() == ConnectionView::Line::Unavailable ? m_reason : QString(); }
    QString daemonVersion() const { return m_view.info ? m_view.info->version : QString(); }
    qint64 daemonPid() const { return m_view.info ? m_view.info->pid : 0; }
    bool isReady() const { return m_ready; }
    // How many attempts were begun.
    int attempts() const { return m_attempts; }

signals:
    // Anything a property reads changed.
    void changed();
    // A connection is usable: authenticated, and system.info answered with
    // this client's protocol version or not at all.
    void ready();
    // The usable connection ended. Calls in flight have failed.
    void lost();
    // A notification of the daemon on the usable connection.
    void notification(const QString &method, const QJsonObject &params);
    // shutdown() is complete.
    void stopped();

private:
    void attempt();
    void ensured(const QString &failure);
    void clientReady();
    void clientFailed(const RpcClient::Failure &failure);
    void clientDisconnected(const QString &reason);
    void systemInfoAnswered(const CallResult &result, quint64 generation);
    void setView(const ConnectionView &view, const QString &reason);
    void setReady(bool ready);
    void logRefusal(const RpcClient::Failure &failure);

    DaemonSupervisor m_supervisor;
    RpcClient m_client;
    Timing m_timing;
    QTimer m_retry;

    ConnectionView m_view;
    QString m_reason;
    bool m_started = false;
    bool m_stopping = false;
    bool m_ensuring = false;   // the supervisor is asked for a daemon
    QString m_ensureFailure;   // why it had none, for the reason of the dial's failure
    bool m_ready = false;
    int m_attempts = 0;
    quint64 m_generation = 0; // of the connection system.info was asked on
    QSet<QString> m_warned;   // refusals already logged as warnings
};

} // namespace malachi
