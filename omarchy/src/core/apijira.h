// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types of an issue-tracker account (kind "jira"), transcribed
// from docs/api.md §4.1 (JiraConfig, account.detectSite,
// account.listSpaces) and §4.12 (issue.transitions, issue.transition) and
// checked against backend/pkg/api/types.go (JiraConfig, SpaceRef,
// StatusRef, AccountDetectSite*, AccountListSpaces*, Space, IssueStatus,
// SiteUser, IssueTransition*) and issues_test.go. The comment draft
// (Draft.comment, DraftComment) and DraftCreateParams.messageAccountId are
// in core/apicompose.h, IssueInfo in core/apimessages.h.
//
// They read as every API type does (core/jsondecode.h): unknown members
// ignored, missing or null ones defaulted, a member of a wrong JSON type an
// error, the enumerations kept as sent (strings, with their known values as
// constants). As Go's encoding/json does, nothing is checked against the
// limits of JiraConfig (Max…) nor cleaned: the daemon validates what it
// is sent, and every string of a result is the site's — untrusted text a
// window shows as plain text only, cleaned where it is shown.
//
// A JiraConfig is the "jira" block of an account's configuration. The
// account types keep that block as sent (AccountConfig.raw,
// AccountInput.rest); jiraConfigOf reads it from either and setJiraConfig
// writes it into an AccountInput.
#pragma once

#include "core/apiaccounts.h"
#include "core/apimessages.h"
#include "core/apitypes.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

namespace malachi {

// api.JiraDeployment.
namespace jiradeployment {
inline constexpr char Cloud[] = "cloud";           // REST v3, ADF, login + API token (Basic)
inline constexpr char DataCenter[] = "datacenter"; // REST v2, wiki markup, personal access token (Bearer)
} // namespace jiradeployment

// api.NotificationMailMode; "" is Sync.
namespace notificationmail {
inline constexpr char Sync[] = "sync";
inline constexpr char Hide[] = "hide";
inline constexpr char Ignore[] = "ignore";
} // namespace notificationmail

// The names of api.VirtualFolder (the enumeration is VirtualFolder of
// core/apitypes.h), as JiraConfig.disabledFolders carries them.
namespace virtualfoldername {
inline constexpr char AssignedToMe[] = "assignedToMe";
inline constexpr char Watching[] = "watching";
inline constexpr char Open[] = "open";
} // namespace virtualfoldername

// The limits of JiraConfig (api.MaxJira…); the daemon answers
// invalidArgument past one. Exported so a client can check before it asks.
inline constexpr int MaxJiraSpaces = 200;
inline constexpr int MaxJiraStatuses = 64;
inline constexpr int MaxJiraListEntries = 32;  // notificationSenders, botNames, metadataFilters, authorPrefixes, each
inline constexpr int MaxJiraPatternBytes = 512; // one entry of those lists
inline constexpr int MaxJiraOfflineDays = 365;
inline constexpr int DefaultJiraOfflineDays = 30; // what offlineDays 0 means
// api.MaxIssueTransitions: at most this many in issue.transitions.
inline constexpr int MaxIssueTransitions = 100;

// api.IssueStatusCategory from its name; an unknown or empty one is None.
IssueStatusCategory issueStatusCategoryFromName(const QString &name);

// api.SpaceRef: a space (a Jira project) of the site. name is display
// text, left out when empty.
struct SpaceRef {
    QString id;
    QString key;
    QString name;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, SpaceRef *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const SpaceRef &o) const { return id == o.id && key == o.key && name == o.name; }
    bool operator!=(const SpaceRef &o) const { return !(*this == o); }
};

// api.StatusRef: a workflow status of the site. name is display text, left
// out when empty.
struct StatusRef {
    QString id;
    QString name;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, StatusRef *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const StatusRef &o) const { return id == o.id && name == o.name; }
    bool operator!=(const StatusRef &o) const { return !(*this == o); }
};

// api.JiraConfig. The zero value of every member is its default and, but
// for siteUrl, deployment and spaces, stays off the wire (omitempty).
// `rest` keeps the members this client does not know, written back.
struct JiraConfig {
    QString siteUrl;    // normalised, as account.detectSite returns it
    QString deployment; // a name of jiradeployment, as sent
    QString cloudId;    // cloud only
    QString login;      // cloud: the Atlassian account e-mail; empty for datacenter
    QList<SpaceRef> spaces;
    int offlineDays = 0; // 0 = DefaultJiraOfflineDays
    bool onlyMine = false;
    bool hideEvents = false;
    QStringList disabledFolders; // names of virtualfoldername, as sent; empty = all shown
    QList<StatusRef> closedStatuses; // empty = the statuses of the category done
    QString notificationMail;        // a name of notificationmail, as sent; "" = sync
    QStringList notificationSenders; // "addr@host" or "@host"
    QStringList botNames;
    QStringList metadataFilters; // RE2 patterns
    QStringList authorPrefixes;
    QJsonObject rest;

    // offlineDays with 0 resolved to DefaultJiraOfflineDays (any other
    // value as it is).
    int effectiveOfflineDays() const;
    // notificationMail with "" resolved to notificationmail::Sync.
    QString effectiveNotificationMail() const;
    // Whether disabledFolders names `folder`.
    bool isFolderDisabled(VirtualFolder folder) const;

    // Spaces are always written, as an array ([] when empty: the daemon
    // reads null and [] alike).
    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, JiraConfig *out, QString *problem = nullptr,
                         const QString &path = QString());
    bool operator==(const JiraConfig &o) const;
    bool operator!=(const JiraConfig &o) const { return !(*this == o); }
};

// The "jira" block of an account's configuration. False when there is
// none (or it is null), or it cannot be read (problem says why).
bool jiraConfigOf(const AccountConfig &config, JiraConfig *out, QString *problem = nullptr);
bool jiraConfigOf(const AccountInput &config, JiraConfig *out, QString *problem = nullptr);
// Writes `jira` as the "jira" block of `config` and sets its kind to
// "jira".
void setJiraConfig(AccountInput *config, const JiraConfig &jira);

// --- account.detectSite ------------------------------------------------------

// account.detectSite: what the user typed, a host or a full URL.
QJsonObject accountDetectSiteParams(const QString &url);

// api.AccountDetectSiteResult. title and version are the site's untrusted
// display text.
struct AccountDetectSiteResult {
    AccountKind kind = AccountKind::Unknown;
    QString kindName; // as sent
    QString siteUrl;
    QString deployment; // a name of jiradeployment, as sent
    QString cloudId;
    QString title;
    QString version;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, AccountDetectSiteResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- account.listSpaces ------------------------------------------------------

// account.listSpaces. accountId empty (a new account) and counts false are
// left out; with an accountId and no password the daemon uses the stored
// token of that account.
QJsonObject accountListSpacesParams(const QString &accountId, const AccountInput &config,
                                    const Credentials &credentials, bool counts = false);

// api.SiteUser: who the token signs in as. Untrusted display text; email
// empty when the site does not reveal it.
struct SiteUser {
    QString name;
    QString email;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, SiteUser *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Space. key and name are untrusted display text. issues is the
// estimate of issues updated within the window, -1 when not counted (0
// when the member is missing, as in Go).
struct Space {
    QString id;
    QString key;
    QString name;
    bool serviceDesk = false; // internal comments exist
    int issues = 0;

    // The space as JiraConfig.spaces names it.
    SpaceRef ref() const { return SpaceRef{id, key, name}; }

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, Space *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.IssueStatus: a workflow status of the site. name is untrusted display
// text; category is an open enumeration (categoryName as sent).
struct IssueStatus {
    QString id;
    QString name;
    IssueStatusCategory category = IssueStatusCategory::None;
    QString categoryName;

    // The status as JiraConfig.closedStatuses names it.
    StatusRef ref() const { return StatusRef{id, name}; }

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, IssueStatus *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.AccountListSpacesResult: spaces by name (at most 1000), the site's
// statuses.
struct AccountListSpacesResult {
    SiteUser user;
    QList<Space> spaces;
    QList<IssueStatus> statuses;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, AccountListSpacesResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- issue.transitions / issue.transition ------------------------------------

// issue.transitions: the issue named by any message of it.
QJsonObject issueTransitionsParams(const QString &accountId, const QString &messageId);
// issue.transition: transitionId is IssueTransition.id of one without
// needsInput.
QJsonObject issueTransitionParams(const QString &accountId, const QString &messageId, const QString &transitionId);

// api.IssueTransition. name and to are untrusted display text from the
// site. needsInput: the transition needs a screen or fields on the site
// and cannot be performed here; a client lists it disabled.
struct IssueTransition {
    QString id;
    QString name;
    QString to;
    IssueStatusCategory toCategory = IssueStatusCategory::None;
    QString toCategoryName; // as sent; "" when the site does not say
    bool needsInput = false;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, IssueTransition *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of issue.transitions: the issue as last synchronised and the
// transitions in the site's order.
struct IssueTransitionsResult {
    IssueInfo issue;
    QList<IssueTransition> transitions;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, IssueTransitionsResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of issue.transition: the issue after the refresh (or as last
// synchronised when it did not finish in time).
struct IssueTransitionResult {
    IssueInfo issue;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, IssueTransitionResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

} // namespace malachi
