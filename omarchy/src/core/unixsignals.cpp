// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/unixsignals.h"

#include <QPointer>
#include <QSocketNotifier>

#include <cerrno>

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

namespace malachi {

namespace {

constexpr int Handled[] = {SIGTERM, SIGINT, SIGHUP};
constexpr int Count = int(sizeof(Handled) / sizeof(Handled[0]));

// The pipe of the one instance: [0] is read by the notifier, [1] written
// by the handler. -1 without an instance.
int pipeFds[2] = {-1, -1};
struct sigaction previous[Count];

// Async-signal-safe: one write() and nothing else. A full pipe drops the
// byte, which loses nothing: one that was written is still to be read.
void handler(int signal) {
    const int saved = errno;
    const unsigned char byte = static_cast<unsigned char>(signal);
    const ssize_t written = ::write(pipeFds[1], &byte, 1);
    (void)written;
    errno = saved;
}

} // namespace

UnixSignals::UnixSignals(QObject *parent) : QObject(parent) {
    if (pipeFds[0] != -1)
        return;
    if (::pipe2(pipeFds, O_CLOEXEC | O_NONBLOCK) != 0) {
        pipeFds[0] = pipeFds[1] = -1;
        return;
    }
    m_notifier = new QSocketNotifier(pipeFds[0], QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &UnixSignals::drain);

    struct sigaction action;
    ::sigemptyset(&action.sa_mask);
    // SA_ONSTACK: the Go archive's threads run goroutines on small stacks,
    // and a handler that may land on one of them must run on the thread's
    // signal stack instead (cgo's rule for handlers of non-Go code).
    action.sa_flags = SA_RESTART | SA_ONSTACK;
    action.sa_handler = handler;
    m_installed = true;
    for (int i = 0; i < Count; ++i) {
        if (::sigaction(Handled[i], &action, &previous[i]) != 0) {
            // Those already replaced go back.
            for (int j = 0; j < i; ++j)
                ::sigaction(Handled[j], &previous[j], nullptr);
            m_installed = false;
            break;
        }
    }
    if (!m_installed) {
        delete m_notifier;
        m_notifier = nullptr;
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        pipeFds[0] = pipeFds[1] = -1;
    }
}

UnixSignals::~UnixSignals() {
    if (!m_installed)
        return;
    // First the dispositions, so that no handler writes into a closed pipe.
    for (int i = 0; i < Count; ++i)
        ::sigaction(Handled[i], &previous[i], nullptr);
    delete m_notifier;
    ::close(pipeFds[0]);
    ::close(pipeFds[1]);
    pipeFds[0] = pipeFds[1] = -1;
}

void UnixSignals::drain() {
    unsigned char bytes[16];
    const QPointer<UnixSignals> self(this);
    for (;;) {
        const ssize_t n = ::read(pipeFds[0], bytes, sizeof(bytes));
        if (n <= 0)
            return;
        for (ssize_t i = 0; i < n; ++i) {
            emit received(int(bytes[i]));
            // A slot may have destroyed the object; the rest of the pipe
            // went with it.
            if (!self)
                return;
        }
    }
}

} // namespace malachi
