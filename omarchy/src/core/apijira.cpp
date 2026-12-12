// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apijira.h"

#include "core/apicompose.h"
#include "core/jsondecode.h"

#include <QJsonArray>

namespace malachi {

namespace {

// Ends a fromJson: hands out the value, or the reader's problem.
template <typename T> bool finish(const JsonReader &reader, const T &value, T *out, QString *problem) {
    if (!reader.ok()) {
        if (problem)
            *problem = reader.problem();
        return false;
    }
    if (out)
        *out = value;
    return true;
}

void putIfSet(QJsonObject &o, const char *key, const QString &value) {
    if (!value.isEmpty())
        o.insert(QLatin1String(key), value);
}

void putIfSet(QJsonObject &o, const char *key, bool value) {
    if (value)
        o.insert(QLatin1String(key), true);
}

void putIfSet(QJsonObject &o, const char *key, const QStringList &list) {
    if (list.isEmpty())
        return;
    QJsonArray a;
    for (const QString &s : list)
        a.append(s);
    o.insert(QLatin1String(key), a);
}

template <typename T> QJsonArray toArray(const QList<T> &items) {
    QJsonArray a;
    for (const T &item : items)
        a.append(item.toJson());
    return a;
}

const char *const jiraMembers[] = {"siteUrl",         "deployment",       "cloudId",
                                   "login",           "spaces",           "offlineDays",
                                   "onlyMine",        "hideEvents",       "disabledFolders",
                                   "closedStatuses",  "notificationMail", "notificationSenders",
                                   "botNames",        "metadataFilters",  "authorPrefixes"};

bool readJiraBlock(const QJsonValue &block, JiraConfig *out, QString *problem) {
    if (block.isUndefined() || block.isNull()) {
        if (problem)
            *problem = QStringLiteral("jira: missing");
        return false;
    }
    return JiraConfig::fromJson(block, out, problem, QStringLiteral("jira"));
}

} // namespace

IssueStatusCategory issueStatusCategoryFromName(const QString &name) {
    if (name == QLatin1String("todo"))
        return IssueStatusCategory::Todo;
    if (name == QLatin1String("inProgress"))
        return IssueStatusCategory::InProgress;
    if (name == QLatin1String("done"))
        return IssueStatusCategory::Done;
    return IssueStatusCategory::None;
}

// --- SpaceRef, StatusRef -----------------------------------------------------

QJsonObject SpaceRef::toJson() const {
    QJsonObject o{{QStringLiteral("id"), id}, {QStringLiteral("key"), key}};
    putIfSet(o, "name", name);
    return o;
}

bool SpaceRef::fromJson(const QJsonValue &value, SpaceRef *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SpaceRef v;
    v.id = r.string("id");
    v.key = r.string("key");
    v.name = r.string("name");
    return finish(r, v, out, problem);
}

QJsonObject StatusRef::toJson() const {
    QJsonObject o{{QStringLiteral("id"), id}};
    putIfSet(o, "name", name);
    return o;
}

bool StatusRef::fromJson(const QJsonValue &value, StatusRef *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    StatusRef v;
    v.id = r.string("id");
    v.name = r.string("name");
    return finish(r, v, out, problem);
}

// --- JiraConfig --------------------------------------------------------------

int JiraConfig::effectiveOfflineDays() const {
    return offlineDays == 0 ? DefaultJiraOfflineDays : offlineDays;
}

QString JiraConfig::effectiveNotificationMail() const {
    return notificationMail.isEmpty() ? QString::fromLatin1(notificationmail::Sync) : notificationMail;
}

bool JiraConfig::isFolderDisabled(VirtualFolder folder) const {
    if (folder == VirtualFolder::None || folder == VirtualFolder::Unknown)
        return false;
    for (const QString &name : disabledFolders)
        if (virtualFolderFromName(name) == folder)
            return true;
    return false;
}

QJsonObject JiraConfig::toJson() const {
    QJsonObject o = rest;
    o.insert(QStringLiteral("siteUrl"), siteUrl);
    o.insert(QStringLiteral("deployment"), deployment);
    putIfSet(o, "cloudId", cloudId);
    putIfSet(o, "login", login);
    o.insert(QStringLiteral("spaces"), toArray(spaces));
    if (offlineDays != 0)
        o.insert(QStringLiteral("offlineDays"), offlineDays);
    putIfSet(o, "onlyMine", onlyMine);
    putIfSet(o, "hideEvents", hideEvents);
    putIfSet(o, "disabledFolders", disabledFolders);
    if (!closedStatuses.isEmpty())
        o.insert(QStringLiteral("closedStatuses"), toArray(closedStatuses));
    putIfSet(o, "notificationMail", notificationMail);
    putIfSet(o, "notificationSenders", notificationSenders);
    putIfSet(o, "botNames", botNames);
    putIfSet(o, "metadataFilters", metadataFilters);
    putIfSet(o, "authorPrefixes", authorPrefixes);
    return o;
}

bool JiraConfig::fromJson(const QJsonValue &value, JiraConfig *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    JiraConfig v;
    v.siteUrl = r.string("siteUrl");
    v.deployment = r.string("deployment");
    v.cloudId = r.string("cloudId");
    v.login = r.string("login");
    v.spaces = r.list<SpaceRef>("spaces");
    v.offlineDays = r.integer("offlineDays");
    v.onlyMine = r.boolean("onlyMine");
    v.hideEvents = r.boolean("hideEvents");
    v.disabledFolders = r.strings("disabledFolders");
    v.closedStatuses = r.list<StatusRef>("closedStatuses");
    v.notificationMail = r.string("notificationMail");
    v.notificationSenders = r.strings("notificationSenders");
    v.botNames = r.strings("botNames");
    v.metadataFilters = r.strings("metadataFilters");
    v.authorPrefixes = r.strings("authorPrefixes");
    v.rest = r.object();
    for (const char *known : jiraMembers)
        v.rest.remove(QLatin1String(known));
    return finish(r, v, out, problem);
}

bool JiraConfig::operator==(const JiraConfig &o) const {
    return siteUrl == o.siteUrl && deployment == o.deployment && cloudId == o.cloudId && login == o.login &&
           spaces == o.spaces && offlineDays == o.offlineDays && onlyMine == o.onlyMine &&
           hideEvents == o.hideEvents && disabledFolders == o.disabledFolders &&
           closedStatuses == o.closedStatuses && notificationMail == o.notificationMail &&
           notificationSenders == o.notificationSenders && botNames == o.botNames &&
           metadataFilters == o.metadataFilters && authorPrefixes == o.authorPrefixes && rest == o.rest;
}

bool jiraConfigOf(const AccountConfig &config, JiraConfig *out, QString *problem) {
    return readJiraBlock(config.raw.value(QLatin1String("jira")), out, problem);
}

bool jiraConfigOf(const AccountInput &config, JiraConfig *out, QString *problem) {
    return readJiraBlock(config.rest.value(QLatin1String("jira")), out, problem);
}

void setJiraConfig(AccountInput *config, const JiraConfig &jira) {
    config->kind = QStringLiteral("jira");
    config->rest.insert(QStringLiteral("jira"), jira.toJson());
}

// --- account.detectSite ------------------------------------------------------

QJsonObject accountDetectSiteParams(const QString &url) {
    return QJsonObject{{QStringLiteral("url"), url}};
}

QJsonObject AccountDetectSiteResult::toJson() const {
    QJsonObject o{{QStringLiteral("kind"), kindName},
                  {QStringLiteral("siteUrl"), siteUrl},
                  {QStringLiteral("deployment"), deployment}};
    putIfSet(o, "cloudId", cloudId);
    putIfSet(o, "title", title);
    putIfSet(o, "version", version);
    return o;
}

bool AccountDetectSiteResult::fromJson(const QJsonValue &value, AccountDetectSiteResult *out, QString *problem,
                                       const QString &path) {
    JsonReader r(value, path);
    AccountDetectSiteResult v;
    v.kindName = r.string("kind");
    // Not an account's kind: an empty one is no kind, not imap.
    v.kind = v.kindName.isEmpty() ? AccountKind::Unknown : accountKindFromName(v.kindName);
    v.siteUrl = r.string("siteUrl");
    v.deployment = r.string("deployment");
    v.cloudId = r.string("cloudId");
    v.title = r.string("title");
    v.version = r.string("version");
    return finish(r, v, out, problem);
}

// --- account.listSpaces ------------------------------------------------------

QJsonObject accountListSpacesParams(const QString &accountId, const AccountInput &config,
                                    const Credentials &credentials, bool counts) {
    QJsonObject o{{QStringLiteral("config"), config.toJson()}, {QStringLiteral("credentials"), credentials.toJson()}};
    putIfSet(o, "accountId", accountId);
    putIfSet(o, "counts", counts);
    return o;
}

QJsonObject SiteUser::toJson() const {
    QJsonObject o{{QStringLiteral("name"), name}};
    putIfSet(o, "email", email);
    return o;
}

bool SiteUser::fromJson(const QJsonValue &value, SiteUser *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SiteUser v;
    v.name = r.string("name");
    v.email = r.string("email");
    return finish(r, v, out, problem);
}

QJsonObject Space::toJson() const {
    QJsonObject o{{QStringLiteral("id"), id},
                  {QStringLiteral("key"), key},
                  {QStringLiteral("name"), name},
                  {QStringLiteral("issues"), issues}};
    putIfSet(o, "serviceDesk", serviceDesk);
    return o;
}

bool Space::fromJson(const QJsonValue &value, Space *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Space v;
    v.id = r.string("id");
    v.key = r.string("key");
    v.name = r.string("name");
    v.serviceDesk = r.boolean("serviceDesk");
    v.issues = r.integer("issues");
    return finish(r, v, out, problem);
}

QJsonObject IssueStatus::toJson() const {
    return QJsonObject{{QStringLiteral("id"), id},
                       {QStringLiteral("name"), name},
                       {QStringLiteral("category"), categoryName}};
}

bool IssueStatus::fromJson(const QJsonValue &value, IssueStatus *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    IssueStatus v;
    v.id = r.string("id");
    v.name = r.string("name");
    v.categoryName = r.string("category");
    v.category = issueStatusCategoryFromName(v.categoryName);
    return finish(r, v, out, problem);
}

QJsonObject AccountListSpacesResult::toJson() const {
    return QJsonObject{{QStringLiteral("user"), user.toJson()},
                       {QStringLiteral("spaces"), toArray(spaces)},
                       {QStringLiteral("statuses"), toArray(statuses)}};
}

bool AccountListSpacesResult::fromJson(const QJsonValue &value, AccountListSpacesResult *out, QString *problem,
                                       const QString &path) {
    JsonReader r(value, path);
    AccountListSpacesResult v;
    r.nested("user", &v.user);
    v.spaces = r.list<Space>("spaces");
    v.statuses = r.list<IssueStatus>("statuses");
    return finish(r, v, out, problem);
}

// --- issue.transitions / issue.transition ------------------------------------

QJsonObject issueTransitionsParams(const QString &accountId, const QString &messageId) {
    return QJsonObject{{QStringLiteral("accountId"), accountId}, {QStringLiteral("messageId"), messageId}};
}

QJsonObject issueTransitionParams(const QString &accountId, const QString &messageId, const QString &transitionId) {
    return QJsonObject{{QStringLiteral("accountId"), accountId},
                       {QStringLiteral("messageId"), messageId},
                       {QStringLiteral("transitionId"), transitionId}};
}

QJsonObject IssueTransition::toJson() const {
    QJsonObject o{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("to"), to}};
    putIfSet(o, "toCategory", toCategoryName);
    putIfSet(o, "needsInput", needsInput);
    return o;
}

bool IssueTransition::fromJson(const QJsonValue &value, IssueTransition *out, QString *problem,
                               const QString &path) {
    JsonReader r(value, path);
    IssueTransition v;
    v.id = r.string("id");
    v.name = r.string("name");
    v.to = r.string("to");
    v.toCategoryName = r.string("toCategory");
    v.toCategory = issueStatusCategoryFromName(v.toCategoryName);
    v.needsInput = r.boolean("needsInput");
    return finish(r, v, out, problem);
}

QJsonObject IssueTransitionsResult::toJson() const {
    return QJsonObject{{QStringLiteral("issue"), issueInfoToJson(issue)},
                       {QStringLiteral("transitions"), toArray(transitions)}};
}

bool IssueTransitionsResult::fromJson(const QJsonValue &value, IssueTransitionsResult *out, QString *problem,
                                      const QString &path) {
    JsonReader r(value, path);
    IssueTransitionsResult v;
    r.nested("issue", &v.issue);
    v.transitions = r.list<IssueTransition>("transitions");
    return finish(r, v, out, problem);
}

QJsonObject IssueTransitionResult::toJson() const {
    return QJsonObject{{QStringLiteral("issue"), issueInfoToJson(issue)}};
}

bool IssueTransitionResult::fromJson(const QJsonValue &value, IssueTransitionResult *out, QString *problem,
                                     const QString &path) {
    JsonReader r(value, path);
    IssueTransitionResult v;
    r.nested("issue", &v.issue);
    return finish(r, v, out, problem);
}

} // namespace malachi
