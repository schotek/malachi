// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/daemonsupervisor.h"

#include <QLocalSocket>
#include <QLoggingCategory>

#include <memory>

#include <signal.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcDaemon, "malachi.daemon")

QString seconds(std::chrono::milliseconds duration) {
    return QStringLiteral("%1 s").arg(QString::number(double(duration.count()) / 1000.0, 'g', 4));
}

} // namespace

QString DaemonSupervisor::noDaemonReason() {
    return QStringLiteral("no malachid to start");
}

DaemonSupervisor::DaemonSupervisor(const QString &socket, const QString &daemonPath, QObject *parent)
    : QObject(parent), socket_(socket), daemonPath_(daemonPath),
      arguments_({QStringLiteral("--socket"), socket}), nextTry_(0), stopDeadline_(QDeadlineTimer::Forever) {
    startTimer_.setSingleShot(true);
    pollTimer_.setSingleShot(true);
    stopTimer_.setSingleShot(true);
    connect(&startTimer_, &QTimer::timeout, this, [this] {
        if (!awaiting_)
            return;
        // The child stays: it may just be slow, and the next ensure() waits
        // for it again. stop() and the destructor end it.
        finish(false, QStringLiteral("malachid did not open %1 within %2").arg(socket_, seconds(timing_.startTimeout)));
    });
    connect(&pollTimer_, &QTimer::timeout, this, &DaemonSupervisor::poll);
    connect(&stopTimer_, &QTimer::timeout, this, &DaemonSupervisor::stopTimedOut);
}

DaemonSupervisor::~DaemonSupervisor() {
    if (!process_)
        return;
    // No answer of the child reaches a half-destroyed object.
    process_->disconnect(this);
    if (process_->state() != QProcess::NotRunning) {
        if (!terminating_) {
            process_->terminate();
            stopDeadline_ = QDeadlineTimer(timing_.stopTimeout);
        }
        if (!process_->waitForFinished(int(qMax<qint64>(0, stopDeadline_.remainingTime())))) {
            process_->kill();
            process_->waitForFinished(-1);
        }
    }
    delete process_;
}

void DaemonSupervisor::setArguments(const QStringList &arguments) {
    arguments_ = arguments;
}

void DaemonSupervisor::setEnvironment(const QProcessEnvironment &environment) {
    environment_ = environment;
    ownEnvironment_ = true;
}

void DaemonSupervisor::setTiming(const Timing &timing) {
    timing_ = timing;
}

void DaemonSupervisor::ensure() {
    if (ensuring_)
        return;
    ensuring_ = true;
    // Never an answer from inside the call.
    QMetaObject::invokeMethod(this, &DaemonSupervisor::startRound, Qt::QueuedConnection);
}

void DaemonSupervisor::startRound() {
    if (!ensuring_)
        return;
    const quint64 generation = ++generation_;
    probe([this, generation](bool answers) {
        if (ensuring_ && generation == generation_)
            afterFirstProbe(answers);
    });
}

void DaemonSupervisor::afterFirstProbe(bool answers) {
    if (answers) {
        finish(true);
        return;
    }
    if (daemonPath_.isEmpty()) {
        finish(false, noDaemonReason());
        return;
    }
    if (stopping_) {
        finish(false, QStringLiteral("shutting down"));
        return;
    }
    if (process_) {
        if (!exited_) {
            // Started earlier and still running: it may just be slow.
            await();
            return;
        }
        noteExit();
    }
    if (!nextTry_.hasExpired()) {
        const qint64 wait = (nextTry_.remainingTime() + 500) / 1000;
        finish(false, QStringLiteral("malachid exited %1 times in a row; next start in %2 s").arg(failures_).arg(wait));
        return;
    }
    QString error;
    if (!spawn(&error)) {
        failures_++;
        nextTry_ = QDeadlineTimer(backoff());
        finish(false, error);
        return;
    }
    await();
}

bool DaemonSupervisor::spawn(QString *error) {
    auto *process = new QProcess(this);
    process->setProgram(daemonPath_);
    process->setArguments(arguments_);
    if (ownEnvironment_)
        process->setProcessEnvironment(environment_);
    // The daemon logs to stderr like the client; one terminal or journal
    // shows both. It reads nothing. No process group of its own: a Ctrl+C in
    // that terminal is meant to reach both, and the daemon shuts down
    // cleanly on SIGINT.
    process->setProcessChannelMode(QProcess::ForwardedChannels);
    process->setStandardInputFile(QProcess::nullDevice());
    // The daemon does not outlive a client that ended without stopping it
    // (a crash, SIGKILL): the kernel sends it SIGTERM when the client's
    // thread that started it is gone, and it shuts down as on stop(). The
    // lambda runs in the child between fork and exec and calls nothing
    // that is not async-signal-safe. A client that died before prctl()
    // took effect is seen by the changed parent.
    const pid_t parent = ::getpid();
    process->setChildProcessModifier([parent] {
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (::getppid() != parent)
            ::_exit(1);
    });
    // Counted once the program runs: a start that fails says so later.
    connect(process, &QProcess::started, this, [this, process] {
        if (process != process_)
            return;
        spawns_++;
        qCInfo(lcDaemon, "started malachid: pid %lld, path %s, socket %s", process->processId(),
               qPrintable(daemonPath_), qPrintable(socket_));
    });
    connect(process, &QProcess::finished, this, &DaemonSupervisor::processFinished);
    connect(process, &QProcess::errorOccurred, this, &DaemonSupervisor::processError);
    process_ = process;
    exited_ = false;
    exitText_.clear();
    terminating_ = false;
    process->start();
    if (process_ != process)
        // The start failed inside start() and processError() answered.
        return true;
    if (process->state() == QProcess::NotRunning) {
        *error = QStringLiteral("start %1: %2").arg(daemonPath_, process->errorString());
        process->disconnect(this);
        process->deleteLater();
        process_ = nullptr;
        return false;
    }
    return true;
}

void DaemonSupervisor::await() {
    if (!ensuring_ || !process_)
        return;
    awaiting_ = true;
    startTimer_.start(timing_.startTimeout);
    poll();
}

void DaemonSupervisor::poll() {
    if (!awaiting_)
        return;
    const quint64 generation = ++generation_;
    probe([this, generation](bool answers) {
        if (!awaiting_ || generation != generation_)
            return;
        if (answers) {
            failures_ = 0;
            nextTry_ = QDeadlineTimer(0);
            finish(true);
            return;
        }
        pollTimer_.start(timing_.pollInterval);
    });
}

void DaemonSupervisor::finish(bool ok, const QString &reason) {
    ensuring_ = false;
    awaiting_ = false;
    generation_++;
    startTimer_.stop();
    pollTimer_.stop();
    if (ok)
        emit ready();
    else
        emit failed(reason);
}

void DaemonSupervisor::noteExit() {
    if (process_) {
        process_->disconnect(this);
        process_->deleteLater();
        process_ = nullptr;
    }
    exited_ = false;
    failures_++;
    nextTry_ = QDeadlineTimer(backoff());
}

std::chrono::milliseconds DaemonSupervisor::backoff() const {
    if (failures_ <= 1)
        return std::chrono::milliseconds(0); // a single exit (a crash after hours of running) is retried at once
    std::chrono::milliseconds pause = timing_.backoffBase;
    for (int i = 2; i < failures_ && pause < timing_.maxBackoff; i++)
        pause *= 2;
    return qMin(pause, timing_.maxBackoff);
}

// Whether something accepts connections on the socket: connect and close.
// The daemon takes a connection that sends nothing as nothing.
void DaemonSupervisor::probe(const std::function<void(bool)> &done) {
    auto *socket = new QLocalSocket(this);
    auto *timeout = new QTimer(socket);
    timeout->setSingleShot(true);
    // The connection may be made or refused inside connectToServer().
    auto answered = std::make_shared<bool>(false);
    auto answer = [this, socket, answered, done](bool answers) {
        if (*answered)
            return;
        *answered = true;
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
        // Not from inside a signal of the socket being closed.
        QMetaObject::invokeMethod(this, [done, answers] { done(answers); }, Qt::QueuedConnection);
    };
    connect(socket, &QLocalSocket::connected, this, [answer] { answer(true); });
    connect(socket, &QLocalSocket::errorOccurred, this, [answer] { answer(false); });
    connect(timeout, &QTimer::timeout, this, [answer] { answer(false); });
    timeout->start(timing_.probeTimeout);
    socket->connectToServer(socket_, QIODevice::ReadWrite);
}

void DaemonSupervisor::processFinished(int exitCode, QProcess::ExitStatus status) {
    if (sender() != process_ || exited_)
        return;
    exited_ = true;
    if (status == QProcess::CrashExit)
        exitText_ = QStringLiteral("was ended by a signal");
    else if (exitCode != 0)
        exitText_ = QStringLiteral("exit status %1").arg(exitCode);
    else
        exitText_ = QStringLiteral("exited");
    const QString what = exitText_;

    if (terminating_) {
        terminating_ = false;
        stopTimer_.stop();
    }
    if (!stopping_)
        qCCritical(lcDaemon, "malachid exited: %s", qPrintable(what));
    if (awaiting_) {
        noteExit();
        finish(false, QStringLiteral("malachid %1 before opening its socket").arg(what));
    }
    if (stopping_)
        emit stopped();
    else
        emit daemonExited(what);
}

void DaemonSupervisor::processError(QProcess::ProcessError error) {
    if (sender() != process_ || error != QProcess::FailedToStart)
        return;
    // Never ran: no exit follows.
    const QString reason = QStringLiteral("start %1: %2").arg(daemonPath_, process_->errorString());
    process_->disconnect(this);
    process_->deleteLater();
    process_ = nullptr;
    exited_ = false;
    failures_++;
    nextTry_ = QDeadlineTimer(backoff());
    if (ensuring_)
        finish(false, reason);
}

void DaemonSupervisor::stop() {
    stopping_ = true;
    if (terminating_)
        return;
    if (!running()) {
        QMetaObject::invokeMethod(this, &DaemonSupervisor::stopped, Qt::QueuedConnection);
        return;
    }
    qCInfo(lcDaemon, "stopping malachid: pid %lld", process_->processId());
    terminating_ = true;
    stopDeadline_ = QDeadlineTimer(timing_.stopTimeout);
    stopTimer_.start(timing_.stopTimeout);
    process_->terminate();
}

void DaemonSupervisor::stopTimedOut() {
    if (!terminating_ || !running())
        return;
    qCWarning(lcDaemon, "malachid did not exit within %s; killing it", qPrintable(seconds(timing_.stopTimeout)));
    process_->kill();
}

bool DaemonSupervisor::running() const {
    return process_ && !exited_ && process_->state() != QProcess::NotRunning;
}

qint64 DaemonSupervisor::processId() const {
    return running() ? process_->processId() : 0;
}

} // namespace malachi
