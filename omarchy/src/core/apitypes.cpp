// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apitypes.h"

#include "core/jsondecode.h"

namespace malachi {

namespace {

// A count from the wire (messages, bytes on disk): a negative one is taken
// as none. Not for a member that may be negative by its meaning
// (savedBytes, a progress of -1).
int count(int value) {
    return value < 0 ? 0 : value;
}

qint64 count64(qint64 value) {
    return value < 0 ? 0 : value;
}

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

} // namespace

// --- system ----------------------------------------------------------------

bool SystemInfo::fromJson(const QJsonValue &value, SystemInfo *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SystemInfo v;
    v.version = r.string("version");
    v.protocolVersion = r.requiredInteger("protocolVersion");
    v.pid = r.integer64("pid");
    v.storePath = r.string("storePath");
    return finish(r, v, out, problem);
}

bool SystemStorage::fromJson(const QJsonValue &value, SystemStorage *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SystemStorage v;
    v.totalBytes = count64(r.integer64("totalBytes"));
    v.databaseBytes = count64(r.integer64("databaseBytes"));
    v.messageBytes = count64(r.integer64("messageBytes"));
    v.messageUncompressedBytes = count64(r.integer64("messageUncompressedBytes"));
    v.savedBytes = r.integer64("savedBytes");
    v.attachmentBytes = count64(r.integer64("attachmentBytes"));
    v.remoteAttachmentBytes = count64(r.integer64("remoteAttachmentBytes"));
    v.messages = count(r.integer("messages"));
    v.compressedMessages = count(r.integer("compressedMessages"));
    v.partialMessages = count(r.integer("partialMessages"));
    v.conversionName = r.string("conversion");
    if (v.conversionName == QLatin1String("idle"))
        v.conversion = StorageConversion::Idle;
    else if (v.conversionName == QLatin1String("running"))
        v.conversion = StorageConversion::Running;
    else if (v.conversionName == QLatin1String("noSpace"))
        v.conversion = StorageConversion::NoSpace;
    return finish(r, v, out, problem);
}

// --- sync ------------------------------------------------------------------

SyncStatus syncStatusFromName(const QString &name) {
    if (name == QLatin1String("idle"))
        return SyncStatus::Idle;
    if (name == QLatin1String("syncing"))
        return SyncStatus::Syncing;
    if (name == QLatin1String("offline"))
        return SyncStatus::Offline;
    if (name == QLatin1String("authRequired"))
        return SyncStatus::AuthRequired;
    if (name == QLatin1String("error"))
        return SyncStatus::Error;
    if (name == QLatin1String("disabled"))
        return SyncStatus::Disabled;
    return SyncStatus::Unknown;
}

bool SyncState::fromJson(const QJsonValue &value, SyncState *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SyncState v;
    v.accountId = r.string("accountId");
    v.statusName = r.string("status");
    v.status = syncStatusFromName(v.statusName);
    v.folderId = r.string("folderId");
    v.progress = r.integer("progress", -1);
    v.lastSync = r.time("lastSync");
    const QJsonValue error = r.objectValue("error");
    if (!error.isUndefined()) {
        ApiError e;
        if (ApiError::fromJson(error, &e))
            v.error = e;
        else
            r.fail(QStringLiteral("error"), QStringLiteral("not an error object"));
    }
    v.pendingOutbox = count(r.integer("pendingOutbox"));
    v.failedOutbox = count(r.integer("failedOutbox"));
    return finish(r, v, out, problem);
}

bool SyncStatusResult::fromJson(const QJsonValue &value, SyncStatusResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SyncStatusResult v;
    v.accounts = r.list<SyncState>("accounts");
    return finish(r, v, out, problem);
}

// --- accounts --------------------------------------------------------------

AccountKind accountKindFromName(const QString &name) {
    if (name.isEmpty() || name == QLatin1String("imap"))
        return AccountKind::Imap;
    if (name == QLatin1String("graph"))
        return AccountKind::Graph;
    if (name == QLatin1String("jira"))
        return AccountKind::Jira;
    if (name == QLatin1String("caldav"))
        return AccountKind::CalDav;
    if (name == QLatin1String("eway"))
        return AccountKind::Eway;
    if (name == QLatin1String("ai"))
        return AccountKind::Ai;
    if (name == QLatin1String("storage"))
        return AccountKind::Storage;
    return AccountKind::Unknown;
}

namespace capability {
const QStringList &mail() {
    static const QStringList all = {
        QString::fromLatin1(Compose), QString::fromLatin1(Reply), QString::fromLatin1(ReplyAll),
        QString::fromLatin1(Forward), QString::fromLatin1(Move),  QString::fromLatin1(Delete),
    };
    return all;
}
} // namespace capability

bool AccountConfig::fromJson(const QJsonValue &value, AccountConfig *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    AccountConfig v;
    v.name = r.string("name");
    v.email = r.string("email");
    v.displayName = r.string("displayName");
    v.kindName = r.string("kind");
    if (v.kindName.isEmpty())
        v.kindName = QStringLiteral("imap");
    v.kind = accountKindFromName(v.kindName);
    v.syncIntervalSeconds = r.integer("syncIntervalSeconds");
    v.raw = r.object();
    return finish(r, v, out, problem);
}

bool Account::can(const char *capability) const {
    const QString name = QString::fromLatin1(capability);
    return hasCapabilities ? capabilities.contains(name) : capability::mail().contains(name);
}

bool Account::showsInMail() const {
    switch (config.kind) {
    case AccountKind::CalDav:
    case AccountKind::Eway:
    case AccountKind::Ai:
    case AccountKind::Storage:
        return false;
    case AccountKind::Unknown:
    case AccountKind::Imap:
    case AccountKind::Graph:
    case AccountKind::Jira:
        break;
    }
    return true;
}

bool Account::fromJson(const QJsonValue &value, Account *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Account v;
    v.id = r.requiredString("id");
    r.nested("config", &v.config, true);
    v.enabled = r.boolean("enabled");
    r.nested("state", &v.state);
    v.capabilities = r.strings("capabilities", &v.hasCapabilities);
    return finish(r, v, out, problem);
}

bool AccountListResult::fromJson(const QJsonValue &value, AccountListResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    AccountListResult v;
    v.accounts = r.list<Account>("accounts");
    return finish(r, v, out, problem);
}

// --- folders ---------------------------------------------------------------

FolderRole folderRoleFromName(const QString &name) {
    if (name.isEmpty() || name == QLatin1String("none"))
        return FolderRole::None;
    if (name == QLatin1String("inbox"))
        return FolderRole::Inbox;
    if (name == QLatin1String("sent"))
        return FolderRole::Sent;
    if (name == QLatin1String("drafts"))
        return FolderRole::Drafts;
    if (name == QLatin1String("trash"))
        return FolderRole::Trash;
    if (name == QLatin1String("junk"))
        return FolderRole::Junk;
    if (name == QLatin1String("archive"))
        return FolderRole::Archive;
    if (name == QLatin1String("all"))
        return FolderRole::All;
    if (name == QLatin1String("outbox"))
        return FolderRole::Outbox;
    return FolderRole::Unknown;
}

VirtualFolder virtualFolderFromName(const QString &name) {
    if (name.isEmpty())
        return VirtualFolder::None;
    if (name == QLatin1String("assignedToMe"))
        return VirtualFolder::AssignedToMe;
    if (name == QLatin1String("watching"))
        return VirtualFolder::Watching;
    if (name == QLatin1String("open"))
        return VirtualFolder::Open;
    return VirtualFolder::Unknown;
}

bool Folder::fromJson(const QJsonValue &value, Folder *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Folder v;
    v.id = r.requiredString("id");
    v.accountId = r.requiredString("accountId");
    v.parentId = r.string("parentId");
    v.name = r.string("name");
    v.path = r.string("path");
    v.roleName = r.string("role");
    if (v.roleName.isEmpty())
        v.roleName = QStringLiteral("none");
    v.role = folderRoleFromName(v.roleName);
    v.subscribed = r.boolean("subscribed");
    v.selectable = r.boolean("selectable");
    v.synced = r.boolean("synced");
    v.unread = count(r.integer("unread"));
    v.total = count(r.integer("total"));
    v.virtualName = r.string("virtual");
    v.virtualFolder = virtualFolderFromName(v.virtualName);
    return finish(r, v, out, problem);
}

bool FolderListResult::fromJson(const QJsonValue &value, FolderListResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    FolderListResult v;
    v.folders = r.list<Folder>("folders");
    return finish(r, v, out, problem);
}

QJsonObject folderListParams(const QString &accountId, bool includeUnsubscribed) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    if (includeUnsubscribed)
        params.insert(QLatin1String("includeUnsubscribed"), true);
    return params;
}

// --- notifications ---------------------------------------------------------

bool SyncStateNotification::fromJson(const QJsonValue &value, SyncStateNotification *out, QString *problem,
                                     const QString &path) {
    JsonReader r(value, path);
    SyncStateNotification v;
    r.nested("state", &v.state, true);
    return finish(r, v, out, problem);
}

bool AuthRequiredNotification::fromJson(const QJsonValue &value, AuthRequiredNotification *out, QString *problem,
                                        const QString &path) {
    JsonReader r(value, path);
    AuthRequiredNotification v;
    v.accountId = r.requiredString("accountId");
    v.reason = static_cast<ErrorCode>(r.integer("reason", static_cast<int>(ErrorCode::AuthRequired)));
    v.message = r.string("message");
    v.authUrl = r.string("authUrl");
    return finish(r, v, out, problem);
}

bool NewMessageNotification::fromJson(const QJsonValue &value, NewMessageNotification *out, QString *problem,
                                      const QString &path) {
    JsonReader r(value, path);
    NewMessageNotification v;
    v.accountId = r.requiredString("accountId");
    v.folderId = r.requiredString("folderId");
    v.message = r.objectValue("message").toObject();
    return finish(r, v, out, problem);
}

bool MessagesChangedNotification::fromJson(const QJsonValue &value, MessagesChangedNotification *out, QString *problem,
                                           const QString &path) {
    JsonReader r(value, path);
    MessagesChangedNotification v;
    v.accountId = r.requiredString("accountId");
    v.folderIds = r.strings("folderIds");
    return finish(r, v, out, problem);
}

} // namespace malachi
