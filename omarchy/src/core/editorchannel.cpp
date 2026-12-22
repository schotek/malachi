// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/editorchannel.h"

#include <QMetaMethod>
#include <QTimer>

#include <cmath>

namespace malachi::editor {

EditorChannel::EditorChannel(QObject *parent) : QObject(parent) {}

QString EditorChannel::load(const QString &bodyHtml) {
    ++m_generation;
    m_ready = false;
    m_timers = 0;
    m_html = bodyHtml;
    m_text.clear();
    m_state = State();
    m_token = newToken();
    answerWaiters();
    answerRewrites(RewriteTarget());
    return m_token;
}

void EditorChannel::flush(std::function<void()> done) {
    if (!done)
        return;
    if (!m_ready || m_closed) {
        done();
        return;
    }
    m_waiters.append(std::move(done));
    const int generation = m_generation;
    const qsizetype waiting = m_waiters.size();
    emit evaluate(flushScript);
    // A page that does not answer must not hold a save or a send for good.
    QTimer::singleShot(FlushTimeoutMs, this, [this, generation, waiting] {
        if (generation == m_generation && m_waiters.size() >= waiting)
            answerWaiters();
    });
}

void EditorChannel::exec(const QString &command, const QString &argument) {
    if (!m_ready)
        return;
    const QString script = execScript(command, argument);
    if (!script.isEmpty())
        emit evaluate(script);
}

void EditorChannel::setBottomPadding(int px) {
    m_bottomPadding = px < 0 ? 0 : px;
    if (m_ready)
        emit evaluate(bottomPaddingScript(m_bottomPadding));
}

void EditorChannel::trimQuoteDisplay(const QString &attribution) {
    if (!m_ready || !m_readOnly)
        return;
    emit evaluate(trimQuoteScript(attribution));
}

void EditorChannel::focusStart() {
    if (m_ready)
        emit evaluate(focusStartScript);
}

void EditorChannel::rewriteTarget(const QString &attribution, std::function<void(RewriteTarget)> done) {
    if (!done)
        return;
    if (!m_ready) {
        done(RewriteTarget());
        return;
    }
    m_rewrites.append(std::move(done));
    emit evaluate(rewriteTargetScript(attribution));
}

void EditorChannel::applyRewrite(const QString &text, bool below) {
    if (m_ready)
        emit evaluate(rewriteApplyScript(text, below));
}

void EditorChannel::answerPaste(int id, const QString &html) {
    if (m_ready)
        emit evaluate(pastedScript(id, html));
}

void EditorChannel::rendererGone() {
    ++m_generation;
    m_ready = false;
    m_timers = 0;
    answerWaiters();
    answerRewrites(RewriteTarget());
}

void EditorChannel::close() {
    m_closed = true;
    rendererGone();
}

void EditorChannel::answerWaiters() {
    const auto waiters = std::move(m_waiters);
    m_waiters.clear();
    for (const auto &done : waiters)
        done();
}

void EditorChannel::answerRewrites(const RewriteTarget &target) {
    const auto waiting = std::move(m_rewrites);
    m_rewrites.clear();
    for (const auto &done : waiting)
        done(target);
}

bool EditorChannel::consoleMessage(const QString &sourceId, const QString &message) {
    if (m_closed)
        return false;
    const std::optional<QString> payload = transportPayload(m_token, sourceId, message);
    if (!payload) {
        ++m_foreign;
        return false;
    }
    const std::optional<BridgeMessage> decoded = decodeMessage(*payload);
    if (!decoded) {
        ++m_bad;
        return false;
    }
    handle(*decoded);
    return true;
}

void EditorChannel::startTimer(const BridgeMessage &message) {
    if (message.id <= 0 || !std::isfinite(message.ms) || message.ms < 0 || m_timers >= MaxTimers) {
        ++m_bad;
        return;
    }
    ++m_timers;
    const int generation = m_generation;
    const int id = message.id;
    QTimer::singleShot(int(std::min(message.ms, double(MaxTimerMs))), this, [this, generation, id] {
        if (generation != m_generation)
            return;
        --m_timers;
        emit evaluate(fireScript(id));
    });
}

void EditorChannel::handle(const BridgeMessage &message) {
    if (message.type == QLatin1String("timer")) {
        startTimer(message);
    } else if (message.type == QLatin1String("ready")) {
        m_ready = true;
        if (m_bottomPadding != 0)
            emit evaluate(bottomPaddingScript(m_bottomPadding));
        emit ready();
    } else if (message.type == QLatin1String("changed")) {
        m_html = message.html;
        m_text = message.text;
        answerWaiters();
        emit changed();
    } else if (message.type == QLatin1String("state")) {
        if (m_state != message.state) {
            m_state = message.state;
            emit stateChanged();
        }
    } else if (message.type == QLatin1String("rewrite")) {
        answerRewrites(RewriteTarget{message.selected, message.text});
    } else if (message.type == QLatin1String("paste")) {
        if (!m_ready)
            return;
        static const QMetaMethod pasteSignal = QMetaMethod::fromSignal(&EditorChannel::pasteRequested);
        if (isSignalConnected(pasteSignal))
            emit pasteRequested(message.id, message.text);
        else
            answerPaste(message.id, QString());
    } else if (message.type == QLatin1String("pasteImage")) {
        if (m_ready && !m_readOnly)
            emit pasteImageRequested();
    } else if (message.type == QLatin1String("height")) {
        if (const std::optional<double> css = validHeight(message.h))
            emit heightReported(*css);
    }
}

} // namespace malachi::editor
