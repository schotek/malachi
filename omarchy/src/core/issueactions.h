// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/issue_actions.go. Swift:
// macos/Sources/MalachiMail (IssueActionsController).
//
// The Change Status menu of a Jira issue without the widgets
// (core/jiratransitions.h has the texts and the items): load asks
// issue.transitions for the issue of a message and hands the menu its
// items, perform calls issue.transition for the chosen one, shows the
// toast and hands every view the refreshed issue (onIssue), so the card
// changes at once, before the daemon's refresh reaches the list and the
// pane through the usual notifications. Only an account with the
// transition capability gets either call.
//
// Stale replies: a menu opens, closes and opens again while the site is
// slow; only the newest load's reply reaches its callback (cancelLoad
// drops the running one's when the menu closes). A transition runs at
// most once per issue at a time (busy): the pill shows a spinner
// meanwhile (onBusy) and the menu refuses a second choice.
#pragma once

#include "core/apijira.h"
#include "core/catalog.h"
#include "core/jiratransitions.h"
#include "core/rpcclient.h"

#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>
#include <optional>

namespace malachi {
namespace jira {

// What the menu acts on: the issue of a message (any message of it; the
// message's thread is the issue).
struct IssueSubject {
    QString account;
    QString message;

    bool operator==(const IssueSubject &o) const { return account == o.account && message == o.message; }
};

// The subject of message s: its issue when it has one (and an id).
std::optional<IssueSubject> subjectOf(const MessageSummary &s);

// What issue.transitions answered, as the menu shows it: the issue as the
// daemon last synchronised it, and the items.
struct LoadedTransitions {
    IssueInfo issue;
    QList<TransitionItem> items;
};

// The toast of a failed issue.transition: the site's own reason when it
// refused the change, the usual sentence otherwise
// (reading::rpcErrorText with transitionAction, then transitionFailed).
QString transitionFailedText(const CallError &error, const Catalog &tr);
// The menu's only item when issue.transitions failed
// (reading::rpcErrorText with loadTransitionsAction).
QString loadFailedText(const CallError &error, const Catalog &tr);

// The controller of the Change Status menus of a window.
class IssueActions : public QObject {
    Q_OBJECT

public:
    // Bounds issue.transitions and issue.transition: the daemon asks the
    // site, and after a transition waits up to 30 s for its refresh of the
    // issue (docs/api.md §4.12).
    static constexpr int TimeoutMs = 45000;

    // The account of an id as the window knows it; none (unknown) offers
    // nothing.
    using AccountOf = std::function<std::optional<Account>(const QString &id)>;
    // A load's answer: the items, or the error (the menu's only item then
    // is loadFailedText).
    using LoadDone = std::function<void(const LoadedTransitions &loaded, const std::optional<CallError> &error)>;

    // client may be null (every call then fails as not connected); it must
    // outlive the controller or be deleted before it (QPointer).
    IssueActions(RpcClient *client, AccountOf account, QObject *parent = nullptr);

    // The catalog the items and toasts are in; English until set.
    void setCatalog(const Catalog &catalog) { m_catalog = catalog; }

    // Shows a sentence in the window.
    std::function<void(const QString &text)> toast;
    // Called when a transition starts (busy true) and when it ended either
    // way, with the issue's key as the daemon knows it.
    std::function<void(const QString &account, const QString &key, bool busy)> onBusy;
    // Called with the issue issue.transition returned: the views showing it
    // apply it to their cards.
    std::function<void(const QString &account, const IssueInfo &issue)> onIssue;

    // Whether the account offers the menu (jira::canTransition).
    bool canTransition(const QString &account) const;
    // Whether a transition runs on the issue key of account now.
    bool busy(const QString &account, const QString &key) const;

    // Asks issue.transitions for the issue of subject and gives done the
    // items, or the error, unless a newer load started or cancelLoad was
    // called meanwhile. False, and nothing is asked, when the account
    // cannot change statuses.
    bool load(const IssueSubject &subject, LoadDone done);
    // Drops the reply of the load that runs, if any (the menu closed).
    void cancelLoad() { ++m_loadGen; }

    // Performs item on the issue of subject (issue is what
    // issue.transitions returned with it: its key names the spinner).
    // Nothing happens for a disabled item, for an account without the
    // capability, or while a transition already runs on the issue. On
    // success the toast says the new status and onIssue carries the
    // refreshed issue; on failure the toast says why. Whether the call was
    // made.
    bool perform(const IssueSubject &subject, const TransitionItem &item, const IssueInfo &issue);

private:
    static QString runningKey(const QString &account, const QString &key);

    QPointer<RpcClient> m_client;
    AccountOf m_account;
    Catalog m_catalog;
    quint64 m_loadGen = 0;
    QSet<QString> m_running;
};

} // namespace jira
} // namespace malachi
