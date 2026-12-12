// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/issue_actions.go.

#include "core/issueactions.h"

#include "core/apimethods.h"
#include "core/readerformat.h"

#include <QLoggingCategory>

namespace malachi {
namespace jira {

namespace {

Q_LOGGING_CATEGORY(lcIssue, "malachi.jira.issue")

// An answer that is not the result it should be: as a protocol error.
CallError undecodable(const char *method, const QString &problem) {
    CallError e;
    e.kind = CallError::Kind::Protocol;
    e.method = QLatin1String(method);
    qCWarning(lcIssue) << method << "result:" << problem;
    return e;
}

} // namespace

std::optional<IssueSubject> subjectOf(const MessageSummary &s) {
    if (!s.issue || s.id.isEmpty())
        return std::nullopt;
    return IssueSubject{s.accountId, s.id};
}

QString transitionFailedText(const CallError &error, const Catalog &tr) {
    const QString fallback = reading::rpcErrorText(transitionAction(tr), error, tr);
    if (error.kind == CallError::Kind::Daemon)
        return transitionFailed(error.error.code, error.error.message, fallback, tr);
    return fallback;
}

QString loadFailedText(const CallError &error, const Catalog &tr) {
    return reading::rpcErrorText(loadTransitionsAction(tr), error, tr);
}

IssueActions::IssueActions(RpcClient *client, AccountOf account, QObject *parent)
    : QObject(parent), m_client(client), m_account(std::move(account)) {}

bool IssueActions::canTransition(const QString &account) const {
    if (!m_account)
        return false;
    const std::optional<Account> a = m_account(account);
    return a && jira::canTransition(*a);
}

QString IssueActions::runningKey(const QString &account, const QString &key) {
    // An account id and a key never hold U+0000 in a JSON string the daemon
    // makes; it only separates the two here.
    return account + QChar(0) + key;
}

bool IssueActions::busy(const QString &account, const QString &key) const {
    return m_running.contains(runningKey(account, key));
}

bool IssueActions::load(const IssueSubject &subject, LoadDone done) {
    if (!canTransition(subject.account))
        return false;
    const quint64 gen = ++m_loadGen;
    const auto answer = [this, gen, done = std::move(done)](const LoadedTransitions &loaded,
                                                            const std::optional<CallError> &error) {
        if (gen != m_loadGen)
            return;
        if (error)
            qCWarning(lcIssue) << "issue.transitions:" << error->text();
        if (done)
            done(loaded, error);
    };
    if (!m_client) {
        CallError e;
        e.kind = CallError::Kind::NotConnected;
        e.method = QLatin1String(method::IssueTransitions);
        // Asynchronous like an answer, so the menu sees one order of events.
        QMetaObject::invokeMethod(this, [answer, e] { answer(LoadedTransitions(), e); }, Qt::QueuedConnection);
        return true;
    }
    m_client->call(this, QLatin1String(method::IssueTransitions),
                   issueTransitionsParams(subject.account, subject.message),
                   [this, answer](const CallResult &r) {
                       if (!r.ok) {
                           answer(LoadedTransitions(), r.error);
                           return;
                       }
                       IssueTransitionsResult res;
                       QString problem;
                       if (!IssueTransitionsResult::fromJson(r.result, &res, &problem)) {
                           answer(LoadedTransitions(), undecodable(method::IssueTransitions, problem));
                           return;
                       }
                       answer(LoadedTransitions{res.issue, transitions(res, m_catalog)}, std::nullopt);
                   },
                   TimeoutMs);
    return true;
}

bool IssueActions::perform(const IssueSubject &subject, const TransitionItem &item, const IssueInfo &issue) {
    if (!item.enabled || item.id.isEmpty() || !canTransition(subject.account))
        return false;
    const QString key = runningKey(subject.account, issue.key);
    if (m_running.contains(key))
        return false;
    m_running.insert(key);
    if (onBusy)
        onBusy(subject.account, issue.key, true);
    const QString account = subject.account;
    const QString issueKey = issue.key;
    const auto finish = [this, key, account, issueKey, item](const std::optional<IssueInfo> &refreshed,
                                                             const std::optional<CallError> &error) {
        m_running.remove(key);
        if (error) {
            qCWarning(lcIssue) << "issue.transition:" << error->text();
            if (toast)
                toast(transitionFailedText(*error, m_catalog));
        } else {
            if (onIssue)
                onIssue(account, *refreshed);
            if (toast)
                toast(statusChanged(item, *refreshed, m_catalog));
        }
        if (onBusy)
            onBusy(account, issueKey, false);
    };
    if (!m_client) {
        CallError e;
        e.kind = CallError::Kind::NotConnected;
        e.method = QLatin1String(method::IssueTransition);
        QMetaObject::invokeMethod(this, [finish, e] { finish(std::nullopt, e); }, Qt::QueuedConnection);
        return true;
    }
    m_client->call(this, QLatin1String(method::IssueTransition),
                   issueTransitionParams(subject.account, subject.message, item.id),
                   [finish](const CallResult &r) {
                       if (!r.ok) {
                           finish(std::nullopt, r.error);
                           return;
                       }
                       IssueTransitionResult res;
                       QString problem;
                       if (!IssueTransitionResult::fromJson(r.result, &res, &problem)) {
                           finish(std::nullopt, undecodable(method::IssueTransition, problem));
                           return;
                       }
                       finish(res.issue, std::nullopt);
                   },
                   TimeoutMs);
    return true;
}

} // namespace jira
} // namespace malachi
