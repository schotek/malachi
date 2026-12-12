// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// SIGTERM, SIGINT and SIGHUP as a Qt signal, so that a client that is asked
// to end runs its ordinary shutdown (and stops the daemon it started)
// instead of dying on the spot.
//
// The handler only writes the signal's number into a pipe; a
// QSocketNotifier reads it on the thread of the object and emits
// received(). One instance per process; the previous dispositions are
// restored when it is destroyed.
#pragma once

#include <QObject>

class QSocketNotifier;

namespace malachi {

class UnixSignals : public QObject {
    Q_OBJECT

public:
    // Installs the handlers. Needs an event dispatcher on this thread (a
    // QCoreApplication). installed() is false when the pipe or a handler
    // could not be set up, or when another instance exists.
    explicit UnixSignals(QObject *parent = nullptr);
    ~UnixSignals() override;

    bool installed() const { return m_installed; }

signals:
    // One of the three signals arrived (its number), from the event loop.
    void received(int signal);

private:
    void drain();

    QSocketNotifier *m_notifier = nullptr;
    bool m_installed = false;
};

} // namespace malachi
