// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/transitions.go. Swift:
// macos/Sources/MalachiCore/Jira (IssueTransitions.swift).
//
// The status of an issue is changed from the Change Status menu (the
// status pill of the issue card, More Actions, the Message menu) on an
// account with the transition capability: the menu lists what
// issue.transitions returned, in the site's order, the transitions that
// need fields in Jira disabled with a hint, and choosing one calls
// issue.transition (core/issueactions.h). The daemon refreshes the issue
// right after, so the event row and the new status arrive through the
// usual notifications; the client applies the result's issue to the card
// at once all the same.
//
// Every name and status is the site's: cleaned (jira::clean) and shown as
// plain text only.
#pragma once

#include "core/apierror.h"
#include "core/apijira.h"
#include "core/apitypes.h"
#include "core/catalog.h"

#include <QList>
#include <QString>

namespace malachi {
namespace jira {

// One entry of the Change Status menu.
struct TransitionItem {
    // Goes to issue.transition.
    QString id;
    // The transition's name, as the site's own status menu shows it; target
    // the status it leads to (empty when the site did not say).
    QString title;
    QString target;
    // target when it differs from title ("Start Progress" → "In Progress"),
    // empty otherwise.
    QString subtitle;
    // False for a transition that needs fields in Jira (needsInput): the
    // item is listed disabled, with hint saying why (empty when enabled).
    bool enabled = false;
    QString hint;

    bool operator==(const TransitionItem &o) const {
        return id == o.id && title == o.title && target == o.target && subtitle == o.subtitle && enabled == o.enabled
               && hint == o.hint;
    }
    bool operator!=(const TransitionItem &o) const { return !(*this == o); }
};

// An account whose issues offer the Change Status menu (the transition
// capability).
bool canTransition(const Account &account);

// The items of the Change Status menu from the result of
// issue.transitions: the site's order, every string cleaned, a transition
// without an id skipped, one without a name shown by its target, at most
// MaxIssueTransitions. A transition that leads to the status the issue
// already has is left out: a workflow with global transitions offers one
// for every status, the current one included.
QList<TransitionItem> transitions(const IssueTransitionsResult &result, const Catalog &tr);

// The title of the menu.
QString changeStatusLabel(const Catalog &tr);
// Why a transition is listed disabled.
QString needsInputHint(const Catalog &tr);
// The menu's only item while issue.transitions runs.
QString transitionsLoading(const Catalog &tr);
// The menu's only item when the site offers no status change on the issue.
QString noTransitions(const Catalog &tr);
// What failed when issue.transitions did, in the progressive form
// reading::rpcErrorText takes ("Loading the status changes failed: …").
QString loadTransitionsAction(const Catalog &tr);
// What failed when issue.transition did ("Changing the status timed out").
QString transitionAction(const Catalog &tr);

// The toast after issue.transition: the status the chosen transition leads
// to (the change was made even when the daemon's refresh did not finish in
// time, and issue then still shows the old status), else the refreshed
// issue's status, else the transition's name.
QString statusChanged(const TransitionItem &chosen, const IssueInfo &issue, const Catalog &tr);

// The toast of a failed issue.transition: the site's own reason when it
// refused the change (a serverError whose message the daemon took from
// the site; cleaned again here), else fallback, the client's usual
// sentence for the error (rpcErrorText with transitionAction).
QString transitionFailed(ErrorCode code, const QString &message, const QString &fallback, const Catalog &tr);

} // namespace jira
} // namespace malachi
