// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/daemon/daemon.go (Supervisor); the asynchronous shape
// follows macos/Sources/MalachiCore/Daemon/DaemonSupervisor.swift.
//
// Starts and stops the malachid process on the client's behalf: nothing
// else on the desktop does. It is process management only: it knows where
// the daemon's executable is, which socket to hand it and whether it is
// still alive. It never speaks the protocol (the RPC client does that) and
// never reads what the daemon prints.
//
// A daemon that already answers on the socket (one started by another
// client, by hand or left behind by a crash) is used as it is and never
// stopped: the supervisor only ever signals the process it started itself.
//
// The daemon it started does not outlive the client: stop() and the
// destructor end it, and when the client dies without either, the kernel
// sends the daemon SIGTERM (PR_SET_PDEATHSIG). The supervisor therefore
// belongs to a thread that lives as long as the client does.
//
// Everything runs on the thread of the object, over its event loop; no call
// blocks, except the destructor, which does not leave a child behind.
#pragma once

#include <QDeadlineTimer>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <chrono>
#include <functional>

namespace malachi {

class DaemonSupervisor : public QObject {
    Q_OBJECT

public:
    // The waits of the supervisor; a test shortens them.
    struct Timing {
        // Bounds the wait for the socket after a spawn. The first start runs
        // the store's migrations, well under a second; the margin is for a
        // cold disk.
        std::chrono::milliseconds startTimeout{15000};
        // Bounds the wait for a graceful exit after SIGTERM. The daemon
        // gives its syncers 10 s to log out, then closes the store.
        std::chrono::milliseconds stopTimeout{15000};
        // How often the socket is tried while waiting.
        std::chrono::milliseconds pollInterval{100};
        // How long one try of the socket may take.
        std::chrono::milliseconds probeTimeout{500};
        // The pause between restarts of a daemon that keeps exiting: the
        // first exit is retried at once, then the pause doubles from
        // backoffBase with every further exit in a row, up to maxBackoff.
        std::chrono::milliseconds backoffBase{1000};
        std::chrono::milliseconds maxBackoff{60000};
    };

    // The reason of failed() when nothing answers and there is no
    // executable to start.
    static QString noDaemonReason();

    // A supervisor of the daemon at daemonPath listening on socket, or one
    // that never spawns when daemonPath is empty (see DaemonLocator). The
    // daemon is started as `daemonPath --socket socket` with the client's
    // environment, so it listens exactly where the client dials and keeps
    // its default store and configuration.
    explicit DaemonSupervisor(const QString &socket, const QString &daemonPath, QObject *parent = nullptr);
    ~DaemonSupervisor() override;

    QString socket() const { return socket_; }
    QString daemonPath() const { return daemonPath_; }

    // Replaces the arguments of the daemon. For tests, which keep the
    // daemon's files in a directory of their own.
    void setArguments(const QStringList &arguments);
    QStringList arguments() const { return arguments_; }
    // Replaces the environment of the daemon (the client's by default).
    void setEnvironment(const QProcessEnvironment &environment);
    void setTiming(const Timing &timing);
    Timing timing() const { return timing_; }

    // Asks for a daemon answering on the socket: ready() once one does,
    // failed() otherwise, always after ensure() has returned. When none
    // answers, the daemon is started and its socket waited for. A daemon
    // that exits before answering counts as a failure and the next start is
    // delayed with an exponential backoff, during which failed() comes at
    // once. A call made while another is being answered shares its answer.
    void ensure();

    // Ends the daemon this supervisor started, if any: SIGTERM, then
    // SIGKILL when it has not exited within Timing::stopTimeout; stopped()
    // follows when it is gone (at once without one). A daemon the
    // supervisor did not start is left alone. Nothing is started afterwards.
    void stop();

    // Whether a process started by this supervisor is alive.
    bool running() const;
    // The same: the daemon in use is this supervisor's own child, which
    // stop() ends. False with a daemon found answering.
    bool ownsDaemon() const { return running(); }
    // The process id of the running child, 0 without one.
    qint64 processId() const;
    // How many times a daemon was started.
    int spawnCount() const { return spawns_; }

signals:
    void ready();
    void failed(const QString &reason);
    void stopped();
    // The supervisor's own daemon exited without stop(). Nothing is
    // restarted by itself: the next ensure() does that.
    void daemonExited(const QString &what);

private:
    void startRound();
    void afterFirstProbe(bool answers);
    bool spawn(QString *error);
    void await();
    void poll();
    void finish(bool ok, const QString &reason = QString());
    void noteExit();
    std::chrono::milliseconds backoff() const;
    void probe(const std::function<void(bool)> &done);
    void processFinished(int exitCode, QProcess::ExitStatus status);
    void processError(QProcess::ProcessError error);
    void stopTimedOut();

    const QString socket_;
    const QString daemonPath_;
    QStringList arguments_;
    QProcessEnvironment environment_;
    bool ownEnvironment_ = false;
    Timing timing_;

    QProcess *process_ = nullptr; // the child, until its exit is noted
    bool exited_ = false;         // process_ has exited
    QString exitText_;
    bool ensuring_ = false; // an ensure() is being answered
    bool awaiting_ = false; // ... and waits for the child's socket
    bool stopping_ = false;
    bool terminating_ = false; // SIGTERM was sent, the exit is waited for
    int failures_ = 0;         // exits in a row without the socket ever answering
    QDeadlineTimer nextTry_;   // no start before this
    QDeadlineTimer stopDeadline_;
    int spawns_ = 0;
    quint64 generation_ = 0; // of the wait; an answer of an older probe is dropped

    QTimer startTimer_;
    QTimer pollTimer_;
    QTimer stopTimer_;
};

} // namespace malachi
