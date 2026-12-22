// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The numeric error enumeration of the contract (docs/api.md §2,
// backend/pkg/api/errors.go) and the JSON-RPC error object. Codes are
// stable: never renumbered, only appended. tst_apierror reads errors.go and
// the table of docs/api.md and fails when a code is missing here.
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

namespace malachi {

// api.ErrorCode. A code this client does not know keeps its number: an
// ErrorCode is only ever compared and named, never switched on blindly.
enum class ErrorCode : int {
    // JSON-RPC 2.0 reserved
    ParseError = -32700,
    InvalidRequest = -32600,
    MethodNotFound = -32601,
    InvalidParams = -32602,
    InternalError = -32603,
    // general
    NotImplemented = 1000,
    InvalidArgument = 1001,
    Conflict = 1002,
    Cancelled = 1003,
    Unavailable = 1004,
    Unauthenticated = 1005,
    ReadOnly = 1006,
    InvitationsUnavailable = 1007,
    // not found
    AccountNotFound = 1100,
    FolderNotFound = 1101,
    MessageNotFound = 1102,
    ThreadNotFound = 1103,
    DraftNotFound = 1104,
    AttachmentNotFound = 1105,
    CaseNotFound = 1106,
    CalendarNotFound = 1107,
    EventNotFound = 1108,
    CrmItemNotFound = 1109,
    ContactNotFound = 1110,
    AddressBookNotFound = 1111,
    RuleNotFound = 1112,
    AssistantSessionNotFound = 1113,
    EventProposalNotFound = 1114,
    TaskNotFound = 1115,
    TaskListNotFound = 1116,
    TaskProposalNotFound = 1117,
    RemoteFolderNotFound = 1118,
    SyncGroupNotFound = 1119,
    // authentication
    AuthRequired = 1200,
    AuthFailed = 1201,
    KeyringError = 1202,
    OAuthClientMissing = 1203,
    CalendarConsentRequired = 1204,
    CrmSignInUnsupported = 1205,
    ContactsConsentRequired = 1206,
    AssistantConsentRequired = 1207,
    TasksConsentRequired = 1208,
    SyncGroupLocked = 1209,
    SyncGroupWrongPassword = 1210,
    // network and remote servers
    Offline = 1300,
    NetworkError = 1301,
    ServerError = 1302,
    TLSError = 1303,
    ServerTimeout = 1304,
    MessageGone = 1305,
    EventGone = 1306,
    CrmDuplicate = 1307,
    ContactConflict = 1308,
    TaskConflict = 1309,
    RemoteAccessDenied = 1310,
    RemoteQuotaExceeded = 1311,
    SyncGroupFormatUnsupported = 1312,
    SyncGroupExists = 1313,
    SyncGroupCorrupt = 1314,
    // local storage
    StorageError = 1400,
    MigrationFailed = 1401,
    // content
    MalformedMessage = 1500,
    SanitizeFailed = 1501,
    AttachmentTooBig = 1502,
    PartNotFound = 1503,
    PartNotDownloaded = 1504,
    UnsubscribeFailed = 1505,
    QuoteNotFound = 1506,
    MalformedCalendar = 1507,
    RecurrenceUnsupported = 1508,
    AddressBookReadOnly = 1509,
    RevocationFailed = 1510,
    AssistantUnavailable = 1511,
    AssistantSessionBusy = 1512,
    AssistantToolsUnsupported = 1513,
    TaskListReadOnly = 1514,
};

// The stable symbolic name of a code ("accountNotFound"); "unknown(N)" for
// a code this client does not know (api.ErrorCode.String).
QString errorCodeName(ErrorCode code);
inline QString errorCodeName(int code) { return errorCodeName(static_cast<ErrorCode>(code)); }
// Whether the code is one of the enumeration.
bool isKnownErrorCode(int code);
// Every code of the enumeration, in the order of the table of §2.
const QList<ErrorCode> &allErrorCodes();

// The JSON-RPC error object (api.Error): the code, a message that is
// human-readable, not stable and never shown verbatim, and optional
// method-specific detail kept as JSON. The same shape appears inside
// results (SyncState.error).
struct ApiError {
    ErrorCode code = ErrorCode::InternalError;
    QString message;
    QJsonValue data; // Undefined when the daemon sent none

    int number() const { return static_cast<int>(code); }
    QString name() const { return errorCodeName(code); }
    // "accountNotFound (1100): account acc_1 not found", as api.Error.Error.
    QString text() const;

    // Decodes an error object. False when \`value\` is not an object or
    // its code is not an integer; a missing message is empty.
    static bool fromJson(const QJsonValue &value, ApiError *out);

    bool operator==(const ApiError &o) const { return code == o.code && message == o.message && data == o.data; }
};

} // namespace malachi
