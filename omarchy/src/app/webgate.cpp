// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/webgate.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEvent>
#include <QMetaObject>

WebGate::WebGate(QObject *parent) : QObject(parent) {
    m_timer.setInterval(TickMs);
    // A coarse timer fires up to 5 % early, and a late tick may be followed
    // at once by the next: the gate keeps its own clock of its last act.
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &WebGate::tick);
}

WebGate::~WebGate() {
    if (m_tracer)
        m_tracer->m_gate.clear();
    // What waited to be retired still goes, later (its views were let go or
    // are being let go with the application).
    for (const Request &r : std::as_const(m_offs)) {
        if (r.kind == Request::Retire && r.who)
            r.who->deleteLater();
    }
}

WebGate::Tracer::Tracer(WebGate *gate, std::function<void(Op, QObject *)> fn) : m_gate(gate), m_fn(std::move(fn)) {
    if (!m_gate)
        return;
    if (m_gate->m_tracer)
        m_gate->m_tracer->m_gate.clear();
    m_gate->m_tracer = this;
}

WebGate::Tracer::~Tracer() {
    if (m_gate && m_gate->m_tracer == this)
        m_gate->m_tracer = nullptr;
}

void WebGate::traced(Op op, QObject *who) {
    if (m_tracer && m_tracer->m_fn)
        m_tracer->m_fn(op, who);
}

void WebGate::removeRequests(QObject *who) {
    const auto mine = [who](const Request &r) { return r.who == who && r.kind != Request::Retire; };
    m_offs.removeIf(mine);
    m_ons.removeIf(mine);
}

void WebGate::want(QObject *who, bool on) {
    if (!who)
        return;
    removeRequests(who);
    if (on)
        m_ons.append({who, Request::On});
    else
        m_offs.append({who, Request::Off});
    kick();
}

void WebGate::done(QObject *who) {
    if (m_makingAlive && m_making == who) {
        m_making.clear();
        m_makingAlive = false;
        kick();
    }
}

void WebGate::forget(QObject *who) {
    if (!who)
        return;
    removeRequests(who);
    done(who);
    kick();
}

bool WebGate::pending(QObject *who) const {
    for (const QList<Request> *list : {&m_offs, &m_ons}) {
        for (const Request &r : *list) {
            if (r.who == who && r.kind != Request::Retire)
                return true;
        }
    }
    return false;
}

void WebGate::retire(QObject *obj) {
    if (!obj)
        return;
    m_offs.append({obj, Request::Retire});
    kick();
}

bool WebGate::idle() const {
    return m_offs.isEmpty() && m_ons.isEmpty() && !m_makingAlive;
}

void WebGate::kick() {
    if (!m_timer.isActive() && !(m_offs.isEmpty() && m_ons.isEmpty()))
        m_timer.start();
    const bool now = idle();
    if (now != m_wasIdle) {
        m_wasIdle = now;
        emit idleChanged();
    }
}

void WebGate::tick() {
    // A view being made: nothing else until it loaded, went, or took too
    // long.
    if (m_makingAlive) {
        if (m_making && m_since.elapsed() < LoadWaitMs)
            return;
        m_making.clear();
        m_makingAlive = false;
    }
    // At least a tick since the last act.
    if (m_lastAct.isValid() && m_lastAct.elapsed() < TickMs)
        return;
    // Requests of objects that went meanwhile are dropped without a tick.
    const auto gone = [](const Request &r) { return !r.who; };
    m_offs.removeIf(gone);
    m_ons.removeIf(gone);
    if (!m_offs.isEmpty()) {
        const Request r = m_offs.takeFirst();
        m_lastAct.start();
        if (r.kind == Request::Retire) {
            traced(Op::Retire, r.who);
            r.who->deleteLater();
        } else {
            traced(Op::Off, r.who);
            QMetaObject::invokeMethod(r.who, "gateOff");
        }
        kick();
        return;
    }
    if (!m_ons.isEmpty()) {
        const Request r = m_ons.takeFirst();
        m_lastAct.start();
        m_making = r.who;
        m_makingAlive = true;
        m_since.start();
        traced(Op::On, r.who);
        // gateOn may call done() at once (nothing to make).
        QMetaObject::invokeMethod(r.who, "gateOn");
        kick();
        return;
    }
    m_timer.stop();
    kick();
}

bool WebGate::drain(int timeoutMs) {
    QDeadlineTimer deadline(timeoutMs);
    while (!idle() && !deadline.hasExpired()) {
        // The gate's own timer runs while it is not idle, so this wakes.
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return idle();
}
