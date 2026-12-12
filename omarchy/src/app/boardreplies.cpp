// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/boardreplies.h"

#include "app/boardbridge.h"
#include "app/composemanager.h"
#include "app/gohost.h"
#include "core/composeparams.h"
#include "core/composesession.h"
#include "core/rpcclient.h"

#include <QJsonDocument>
#include <QJsonObject>

using namespace malachi;

// --- a pane ------------------------------------------------------------------

BoardReplyPane::BoardReplyPane(BoardReplies *owner, int id, ComposeHost *host)
    : QObject(owner), m_id(id), m_host(host) {
    // The host goes with its pane.
    if (host)
        host->setParent(this);
}

BoardReplyPane::~BoardReplyPane() = default;

QObject *BoardReplyPane::hostObject() const { return m_host.data(); }

ComposeSession *BoardReplyPane::session() const { return m_host ? m_host->session() : nullptr; }

ComposeDraftController &BoardReplyPane::controller() const { return *m_host->session()->draftController(); }

bool BoardReplyPane::unsaved() const {
    const composerules::DraftState &d = controller().draft();
    return d.dirty || d.saving;
}

bool BoardReplyPane::sending() const { return controller().draft().sending; }

bool BoardReplyPane::lost() const { return controller().draft().lost; }

// --- the panes ---------------------------------------------------------------

BoardReplies::BoardReplies(BoardBridge *board, ComposeManager *compose, Hooks hooks, QObject *parent)
    : QObject(parent), m_board(board), m_compose(compose), m_hooks(std::move(hooks)) {
    if (board) {
        connect(board, &BoardBridge::pane, this, &BoardReplies::op);
        connect(board, &BoardBridge::replyFocus, this, [this](int pane) {
            m_focusPane = pane;
            emit focusPaneChanged();
        });
    }
}

BoardReplies::~BoardReplies() {
    // The application is going: nothing is reported any more, and what was
    // not saved by now is not.
    const QList<BoardReplyPane *> panes = m_panes.values();
    m_panes.clear();
    for (BoardReplyPane *p : panes) {
        p->markGone();
        if (p->host())
            p->controller().abandon();
        delete p;
    }
}

QObject *BoardReplies::pane(int id) const { return m_panes.value(id, nullptr); }

void BoardReplies::focusTaken(int pane) {
    if (m_focusPane != pane || pane == 0)
        return;
    m_focusPane = 0;
    emit focusPaneChanged();
}

void BoardReplies::act(const QString &name, const QVariantMap &args) {
    emit acted(name, args);
    if (m_board)
        m_board->action(name, args);
}

void BoardReplies::op(const QVariantMap &op) {
    const QString kind = op.value(QStringLiteral("op")).toString();
    const int id = op.value(QStringLiteral("pane")).toInt();
    if (kind == QLatin1String("open")) {
        open(id, op);
        return;
    }
    BoardReplyPane *p = m_panes.value(id, nullptr);
    if (!p || !p->host())
        return;
    if (kind == QLatin1String("settle")) {
        QPointer<BoardReplyPane> guard(p);
        p->controller().settle([this, guard, id](bool ok) {
            act(QStringLiteral("paneSettled"), {{QStringLiteral("pane"), id}, {QStringLiteral("ok"), ok}});
            if (guard)
                report(guard);
        });
    } else if (kind == QLatin1String("close")) {
        // Nothing is at stake: saved, or ended already.
        p->markGone();
        p->controller().cleanup();
        drop(id);
    } else if (kind == QLatin1String("abandon")) {
        p->markGone();
        p->controller().abandon();
        drop(id);
    } else if (kind == QLatin1String("discarded") || kind == QLatin1String("discardFailed")) {
        const std::function<void(const CallError &)> done = std::move(p->m_discardDone);
        p->m_discardDone = nullptr;
        if (!done)
            return;
        CallError error;
        if (kind == QLatin1String("discardFailed")) {
            const QJsonObject failure = QJsonObject::fromVariantMap(op.value(QStringLiteral("failure")).toMap());
            error = callErrorOfFailure(QJsonDocument(failure).toJson(QJsonDocument::Compact));
        }
        done(error);
    }
}

// makeBoardReply of board_reply_editor.go: the compose pane, inline and
// owned by the board, over the draft as draft.get returned it
// (compose.FromBoardParams: an Edit of it, in the case's account).
void BoardReplies::open(int id, const QVariantMap &op) {
    if (id <= 0 || m_panes.contains(id) || !m_compose)
        return;
    Draft draft;
    const QJsonObject json = QJsonObject::fromVariantMap(op.value(QStringLiteral("draft")).toMap());
    if (!Draft::fromJson(json, &draft)) {
        qWarning("malachi.board: the draft of an inline reply could not be read");
        return;
    }
    const QString accountId = op.value(QStringLiteral("account")).toString();
    if (!accountId.isEmpty())
        draft.accountId = accountId;

    ComposeHost *host = m_compose->makeInline(nullptr);
    auto *p = new BoardReplyPane(this, id, host);
    ComposeSession *s = host->session();
    ComposeDraftController *c = s->draftController();
    QPointer<BoardReplyPane> guard(p);

    // Discard asks in the main window (the pane has no question of its
    // own); its yes goes on as the window's would.
    connect(s, &ComposeSession::discardQuestion, p,
            [this, guard](const QString &heading, const QString &body, const QString &label) {
                const auto proceed = [guard] {
                    if (guard && guard->session())
                        guard->session()->answerDiscard(true);
                };
                if (m_hooks.ask)
                    m_hooks.ask(heading, body, label, proceed);
                else
                    proceed();
            });
    // Sent, or discarded (the board dropped the link); a close of its own
    // otherwise.
    connect(s, &ComposeSession::ended, p, [this, guard](ComposeSession::EndKind kind, const QString &text) {
        if (!guard)
            return;
        const QString name = kind == ComposeSession::EndSent        ? QStringLiteral("sent")
                             : kind == ComposeSession::EndDiscarded ? QStringLiteral("discarded")
                                                                    : QStringLiteral("closed");
        ended(guard, name, kind == ComposeSession::EndSent ? text : QString());
    });
    // What it holds: after every status line and every change of Send.
    connect(s, &ComposeSession::draftTouched, p, [this, guard] {
        if (guard)
            report(guard);
    });
    c->onSendFailed = [this, guard, id] {
        act(QStringLiteral("paneSendFailed"), {{QStringLiteral("pane"), id}});
        if (guard)
            report(guard);
    };
    c->onLost = [this, guard] {
        if (guard)
            ended(guard, QStringLiteral("lost"), QString());
    };
    // Discard goes through the board: it drops the case's link and deletes
    // the draft (Controller.DiscardStoredDraft); its answer is the op
    // "discarded" or "discardFailed".
    c->discardStored = [this, guard, id](const QString &, const QString &,
                                         std::function<void(const CallError &)> done) {
        if (!guard)
            return;
        guard->m_discardDone = std::move(done);
        act(QStringLiteral("paneDiscard"), {{QStringLiteral("pane"), id}});
    };

    m_panes.insert(id, p);
    ComposeParams params;
    params.kind = ComposeKind::Edit;
    params.accountId = draft.accountId;
    params.draft = draft;
    s->open(params);
    ++m_revision;
    emit panesChanged();
    report(p);
}

void BoardReplies::report(BoardReplyPane *p) {
    if (!p || p->closed() || !p->host() || !m_panes.contains(p->paneId()))
        return;
    const bool unsaved = p->unsaved();
    const bool sending = p->sending();
    const bool lost = p->lost();
    const int state = (unsaved ? 1 : 0) | (sending ? 2 : 0) | (lost ? 4 : 0);
    if (m_reported.value(p->paneId(), -1) == state)
        return;
    m_reported.insert(p->paneId(), state);
    act(QStringLiteral("paneState"), {{QStringLiteral("pane"), p->paneId()},
                                      {QStringLiteral("unsaved"), unsaved},
                                      {QStringLiteral("sending"), sending},
                                      {QStringLiteral("lost"), lost}});
}

void BoardReplies::ended(BoardReplyPane *p, const QString &kind, const QString &text) {
    if (!p || p->closed())
        return;
    const int id = p->paneId();
    p->markGone();
    act(QStringLiteral("paneEnded"),
        {{QStringLiteral("pane"), id}, {QStringLiteral("kind"), kind}, {QStringLiteral("text"), text}});
    if (p->host())
        p->controller().cleanup();
    drop(id);
}

void BoardReplies::drop(int id) {
    BoardReplyPane *p = m_panes.take(id);
    m_reported.remove(id);
    if (m_focusPane == id) {
        m_focusPane = 0;
        emit focusPaneChanged();
    }
    if (!p)
        return;
    ++m_revision;
    emit panesChanged();
    // Its session may still be on the stack (its closeForm).
    p->deleteLater();
}
