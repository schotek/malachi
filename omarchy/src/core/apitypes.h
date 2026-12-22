// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types the connection and the sidebar need, transcribed from
// docs/api.md (§2 SyncState, §4.0 system, §4.1 account, §4.2 folder, §4.7
// sync, §5 notifications) and checked against backend/pkg/api/types.go.
// The types of the other services follow the same pattern in files of
// their own: a plain struct per wire shape, with
//
//   static bool fromJson(const QJsonValue &value, T *out,
//                        QString *problem = nullptr,
//                        const QString &path = QString());
//
// reading through a JsonReader (core/jsondecode.h, which states the rules:
// unknown members ignored, missing ones defaulted, a wrong JSON type an
// error, an unknown enumeration string kept and reported as Unknown).
//
// Every string here is the daemon's or a server's: a window shows it as
// plain text only.
#pragma once

#include "core/apierror.h"

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {

// --- system ----------------------------------------------------------------

// The result of system.info.
struct SystemInfo {
    QString version;
    int protocolVersion = 0;
    qint64 pid = 0;
    QString storePath;

    static bool fromJson(const QJsonValue &value, SystemInfo *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.StorageConversion.
enum class StorageConversion { Unknown, Idle, Running, NoSpace };

// The result of system.storage. Byte counts are file lengths.
struct SystemStorage {
    qint64 totalBytes = 0;
    qint64 databaseBytes = 0;
    qint64 messageBytes = 0;
    qint64 messageUncompressedBytes = 0;
    qint64 savedBytes = 0;
    qint64 attachmentBytes = 0;
    qint64 remoteAttachmentBytes = 0;
    int messages = 0;
    int compressedMessages = 0;
    int partialMessages = 0;
    StorageConversion conversion = StorageConversion::Unknown;
    QString conversionName; // as sent

    static bool fromJson(const QJsonValue &value, SystemStorage *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- sync ------------------------------------------------------------------

// api.SyncStatus.
enum class SyncStatus { Unknown, Idle, Syncing, Offline, AuthRequired, Error, Disabled };

SyncStatus syncStatusFromName(const QString &name);

// The state of one account's sync (docs/api.md, SyncState).
struct SyncState {
    QString accountId;
    SyncStatus status = SyncStatus::Unknown;
    QString statusName;            // as sent
    QString folderId;              // only while syncing a specific folder
    int progress = -1;             // 0–100, -1 when unknown
    QDateTime lastSync;            // invalid before the first successful pass
    std::optional<ApiError> error; // the last failure
    int pendingOutbox = 0;
    int failedOutbox = 0;

    static bool fromJson(const QJsonValue &value, SyncState *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of sync.status.
struct SyncStatusResult {
    QList<SyncState> accounts;

    static bool fromJson(const QJsonValue &value, SyncStatusResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- accounts --------------------------------------------------------------

// api.AccountKind. An empty kind on the wire is Imap.
enum class AccountKind { Unknown, Imap, Graph, Jira, CalDav, Eway, Ai, Storage };

AccountKind accountKindFromName(const QString &name);

// api.AccountCapability names (Account.capabilities).
namespace capability {
inline constexpr char Compose[] = "compose";
inline constexpr char Reply[] = "reply";
inline constexpr char ReplyAll[] = "replyAll";
inline constexpr char Forward[] = "forward";
inline constexpr char Comment[] = "comment";
inline constexpr char Move[] = "move";
inline constexpr char Delete[] = "delete";
inline constexpr char Transition[] = "transition";
inline constexpr char Calendar[] = "calendar";
inline constexpr char Crm[] = "crm";
inline constexpr char Assistant[] = "assistant";

// api.MailCapabilities: what a mail account can do, and what is assumed of
// an account without a capabilities member (a daemon from before them).
const QStringList &mail();
} // namespace capability

// api.AccountConfig: the members every kind has. The blocks of a kind
// (imap, smtp, oauth2, graph, jira, caldav, eway, ai, calendar) are not
// typed yet and stay in `raw`, the whole config object as sent.
struct AccountConfig {
    QString name;                           // display name of the account
    QString email;                          // primary address
    QString displayName;
    AccountKind kind = AccountKind::Imap;
    QString kindName;                       // as sent; "imap" for an empty kind
    int syncIntervalSeconds = 0;            // 0 = default
    QJsonObject raw;

    static bool fromJson(const QJsonValue &value, AccountConfig *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Account: what account.list returns.
struct Account {
    QString id;
    AccountConfig config;
    bool enabled = false;
    SyncState state;
    // What a client may offer for the account's messages. Without the
    // member (hasCapabilities false) the account has capability::mail().
    QStringList capabilities;
    bool hasCapabilities = false;

    // api.Account.Can.
    bool can(const char *capability) const;
    // capabilities.InMail of the Go client (ui/internal/capabilities):
    // whether Mail shows the account once it is enabled. Every kind but a
    // calendar-only one (caldav), a CRM one (eway) and an AI provider
    // (ai), which have no mail and no folders; a kind this client does not
    // know is shown, as there.
    bool showsInMail() const;

    static bool fromJson(const QJsonValue &value, Account *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of account.list.
struct AccountListResult {
    QList<Account> accounts;

    static bool fromJson(const QJsonValue &value, AccountListResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- folders ---------------------------------------------------------------

// api.FolderRole.
enum class FolderRole { Unknown, None, Inbox, Sent, Drafts, Trash, Junk, Archive, All, Outbox };

FolderRole folderRoleFromName(const QString &name);

// api.VirtualFolder: a fixed view of an issue-tracker account.
enum class VirtualFolder { None, AssignedToMe, Watching, Open, Unknown };

VirtualFolder virtualFolderFromName(const QString &name);

// api.Folder.
struct Folder {
    QString id;
    QString accountId;
    QString parentId;
    QString name;            // leaf display name
    QString path;            // full display path, "/"-separated
    FolderRole role = FolderRole::None;
    QString roleName;        // as sent; "none" when absent
    bool subscribed = false;
    bool selectable = false; // false for \Noselect containers
    bool synced = false;     // false for a folder that is listed but never downloaded
    int unread = 0;
    int total = 0;
    VirtualFolder virtualFolder = VirtualFolder::None;
    QString virtualName;     // as sent

    static bool fromJson(const QJsonValue &value, Folder *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of folder.list.
struct FolderListResult {
    QList<Folder> folders;

    static bool fromJson(const QJsonValue &value, FolderListResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The params of folder.list.
QJsonObject folderListParams(const QString &accountId, bool includeUnsubscribed = false);

// --- notifications (docs/api.md §5) ----------------------------------------
// notify.accountsChanged carries no payload: a client runs account.list
// again.

// notify.syncState.
struct SyncStateNotification {
    SyncState state;

    static bool fromJson(const QJsonValue &value, SyncStateNotification *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// notify.authRequired.
struct AuthRequiredNotification {
    QString accountId;
    ErrorCode reason = ErrorCode::AuthRequired; // authRequired, authFailed or keyringError
    QString message;
    QString authUrl; // the daemon's own OAuth2 sign-in, to open in the browser

    static bool fromJson(const QJsonValue &value, AuthRequiredNotification *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// notify.newMessage. The message is a MessageSummary, not typed yet: it
// stays as sent. A sidebar needs the folder only, to count it again.
struct NewMessageNotification {
    QString accountId;
    QString folderId;
    QJsonObject message;

    static bool fromJson(const QJsonValue &value, NewMessageNotification *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// notify.messagesChanged: messages of the account's folders changed
// without arriving or being deleted. No folder ids = any folder.
struct MessagesChangedNotification {
    QString accountId;
    QStringList folderIds;

    static bool fromJson(const QJsonValue &value, MessagesChangedNotification *out, QString *problem = nullptr,
                         const QString &path = QString());
};

} // namespace malachi
