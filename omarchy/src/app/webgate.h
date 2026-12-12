// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The one schedule of the browser views of the whole application (`webGate`
// in QML): the views of the timeline's and the chat's pools
// (qml/WebPool.qml), the reading pane's body and every message window's
// (qml/HtmlBody.qml) are made and let go through it, never on their own.
//
// Several views made or let go in the same frames now and then deadlock Qt
// WebEngine's compositor for good (README.md, "The sized view"); one owner
// keeping to one view at a time is not enough when four owners do so on
// their own schedules (a switch of the conversation's layout lets go of up
// to eight views of one pool while the other starts making its own). So
// every owner asks here, and the gate does one thing per tick of
// TickMs: it lets one view go, or it lets one view be made and then waits
// until that view loaded (done(), or LoadWaitMs passed) before it does
// anything else. A view to let go comes before one to make. A window whose
// views are let go is itself let go (deleteLater) only after them, in its
// own tick (retire).
//
// Who asks is any QObject with two invokable methods of no arguments,
// gateOn() (make your view now; call done() once it loaded, failed, or
// there is nothing to make) and gateOff() (let your view go now). A QML
// item's functions of those names are such methods. No rule of mail is
// here; the GTK client has one GLib main loop and a pool per layout and
// needs none of this.

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

class WebGate : public QObject {
    Q_OBJECT
    // Nothing waits and no view is being made.
    Q_PROPERTY(bool idle READ idle NOTIFY idleChanged)

public:
    static constexpr int TickMs = 16;
    static constexpr int LoadWaitMs = 5000;

    // What the gate did, in its order (tests): one entry per tick that did
    // something.
    enum class Op { On, Off, Retire };
    // Watches the gate (tests) while it exists, and no longer: declared
    // after what its function uses, it ends before that does, however long
    // the gate lives on (a test's locals end before the application whose
    // gate drains in its destructor). One at a time; a later one replaces
    // an earlier. It may outlive the gate.
    class Tracer {
    public:
        Tracer(WebGate *gate, std::function<void(Op, QObject *)> fn);
        ~Tracer();
        Q_DISABLE_COPY_MOVE(Tracer)

    private:
        friend class WebGate;
        QPointer<WebGate> m_gate;
        std::function<void(Op, QObject *)> m_fn;
    };

    explicit WebGate(QObject *parent = nullptr);
    ~WebGate() override;

    // who wants its view made (on) or let go (off). A request of who that
    // is still waiting is replaced, so only the last one counts.
    Q_INVOKABLE void want(QObject *who, bool on);
    // The view of who loaded (or could not be made): the next may be made.
    Q_INVOKABLE void done(QObject *who);
    // Forgets who: its waiting request goes, and if its view is being made
    // the gate waits for it no longer (who is going).
    Q_INVOKABLE void forget(QObject *who);
    // Whether a request of who waits.
    Q_INVOKABLE bool pending(QObject *who) const;
    // obj (a window whose views were asked to go) goes with deleteLater in a
    // tick of its own after every view asked to go before it.
    void retire(QObject *obj);

    bool idle() const;
    // Runs the gate (and the events it needs) until it is idle or timeoutMs
    // passed, then deletes what was retired: for the end of a run, when no
    // event loop runs any more. True when it became idle.
    bool drain(int timeoutMs);

signals:
    void idleChanged();

private:
    struct Request {
        QPointer<QObject> who;
        enum Kind { On, Off, Retire } kind = On;
    };
    void tick();
    void removeRequests(QObject *who);
    void kick();
    void traced(Op op, QObject *who);

    Tracer *m_tracer = nullptr;
    QList<Request> m_offs; // offs and retires, in order
    QList<Request> m_ons;
    QPointer<QObject> m_making;
    bool m_makingAlive = false; // m_making was set (it may have gone since)
    QElapsedTimer m_since;
    QElapsedTimer m_lastAct;
    QTimer m_timer;
    bool m_wasIdle = true;
};
