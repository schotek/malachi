// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apierror.h"

#include <cmath>

namespace malachi {

namespace {

struct Entry {
    ErrorCode code;
    const char *name;
};

const Entry Entries[] = {
    {ErrorCode::ParseError, "parseError"},
    {ErrorCode::InvalidRequest, "invalidRequest"},
    {ErrorCode::MethodNotFound, "methodNotFound"},
    {ErrorCode::InvalidParams, "invalidParams"},
    {ErrorCode::InternalError, "internalError"},
    {ErrorCode::NotImplemented, "notImplemented"},
    {ErrorCode::InvalidArgument, "invalidArgument"},
    {ErrorCode::Conflict, "conflict"},
    {ErrorCode::Cancelled, "cancelled"},
    {ErrorCode::Unavailable, "unavailable"},
    {ErrorCode::Unauthenticated, "unauthenticated"},
    {ErrorCode::ReadOnly, "readOnly"},
    {ErrorCode::InvitationsUnavailable, "invitationsUnavailable"},
    {ErrorCode::AccountNotFound, "accountNotFound"},
    {ErrorCode::FolderNotFound, "folderNotFound"},
    {ErrorCode::MessageNotFound, "messageNotFound"},
    {ErrorCode::ThreadNotFound, "threadNotFound"},
    {ErrorCode::DraftNotFound, "draftNotFound"},
    {ErrorCode::AttachmentNotFound, "attachmentNotFound"},
    {ErrorCode::CaseNotFound, "caseNotFound"},
    {ErrorCode::CalendarNotFound, "calendarNotFound"},
    {ErrorCode::EventNotFound, "eventNotFound"},
    {ErrorCode::CrmItemNotFound, "crmItemNotFound"},
    {ErrorCode::ContactNotFound, "contactNotFound"},
    {ErrorCode::AddressBookNotFound, "addressBookNotFound"},
    {ErrorCode::RuleNotFound, "ruleNotFound"},
    {ErrorCode::AssistantSessionNotFound, "assistantSessionNotFound"},
    {ErrorCode::EventProposalNotFound, "eventProposalNotFound"},
    {ErrorCode::TaskNotFound, "taskNotFound"},
    {ErrorCode::TaskListNotFound, "taskListNotFound"},
    {ErrorCode::TaskProposalNotFound, "taskProposalNotFound"},
    {ErrorCode::RemoteFolderNotFound, "remoteFolderNotFound"},
    {ErrorCode::SyncGroupNotFound, "syncGroupNotFound"},
    {ErrorCode::AuthRequired, "authRequired"},
    {ErrorCode::AuthFailed, "authFailed"},
    {ErrorCode::KeyringError, "keyringError"},
    {ErrorCode::OAuthClientMissing, "oauthClientMissing"},
    {ErrorCode::CalendarConsentRequired, "calendarConsentRequired"},
    {ErrorCode::CrmSignInUnsupported, "crmSignInUnsupported"},
    {ErrorCode::ContactsConsentRequired, "contactsConsentRequired"},
    {ErrorCode::AssistantConsentRequired, "assistantConsentRequired"},
    {ErrorCode::TasksConsentRequired, "tasksConsentRequired"},
    {ErrorCode::SyncGroupLocked, "syncGroupLocked"},
    {ErrorCode::SyncGroupWrongPassword, "syncGroupWrongPassword"},
    {ErrorCode::Offline, "offline"},
    {ErrorCode::NetworkError, "networkError"},
    {ErrorCode::ServerError, "serverError"},
    {ErrorCode::TLSError, "tlsError"},
    {ErrorCode::ServerTimeout, "serverTimeout"},
    {ErrorCode::MessageGone, "messageGone"},
    {ErrorCode::EventGone, "eventGone"},
    {ErrorCode::CrmDuplicate, "crmDuplicate"},
    {ErrorCode::ContactConflict, "contactConflict"},
    {ErrorCode::TaskConflict, "taskConflict"},
    {ErrorCode::RemoteAccessDenied, "remoteAccessDenied"},
    {ErrorCode::RemoteQuotaExceeded, "remoteQuotaExceeded"},
    {ErrorCode::SyncGroupFormatUnsupported, "syncGroupFormatUnsupported"},
    {ErrorCode::SyncGroupExists, "syncGroupExists"},
    {ErrorCode::SyncGroupCorrupt, "syncGroupCorrupt"},
    {ErrorCode::StorageError, "storageError"},
    {ErrorCode::MigrationFailed, "migrationFailed"},
    {ErrorCode::MalformedMessage, "malformedMessage"},
    {ErrorCode::SanitizeFailed, "sanitizeFailed"},
    {ErrorCode::AttachmentTooBig, "attachmentTooBig"},
    {ErrorCode::PartNotFound, "partNotFound"},
    {ErrorCode::PartNotDownloaded, "partNotDownloaded"},
    {ErrorCode::UnsubscribeFailed, "unsubscribeFailed"},
    {ErrorCode::QuoteNotFound, "quoteNotFound"},
    {ErrorCode::MalformedCalendar, "malformedCalendar"},
    {ErrorCode::RecurrenceUnsupported, "recurrenceUnsupported"},
    {ErrorCode::AddressBookReadOnly, "addressBookReadOnly"},
    {ErrorCode::RevocationFailed, "revocationFailed"},
    {ErrorCode::AssistantUnavailable, "assistantUnavailable"},
    {ErrorCode::AssistantSessionBusy, "assistantSessionBusy"},
    {ErrorCode::AssistantToolsUnsupported, "assistantToolsUnsupported"},
    {ErrorCode::TaskListReadOnly, "taskListReadOnly"},
};

} // namespace

QString errorCodeName(ErrorCode code) {
    for (const Entry &e : Entries) {
        if (e.code == code)
            return QString::fromLatin1(e.name);
    }
    return QStringLiteral("unknown(%1)").arg(static_cast<int>(code));
}

bool isKnownErrorCode(int code) {
    for (const Entry &e : Entries) {
        if (static_cast<int>(e.code) == code)
            return true;
    }
    return false;
}

const QList<ErrorCode> &allErrorCodes() {
    static const QList<ErrorCode> all = [] {
        QList<ErrorCode> list;
        for (const Entry &e : Entries)
            list.append(e.code);
        return list;
    }();
    return all;
}

QString ApiError::text() const {
    return QStringLiteral("%1 (%2): %3").arg(name()).arg(number()).arg(message);
}

bool ApiError::fromJson(const QJsonValue &value, ApiError *out) {
    if (!value.isObject())
        return false;
    const QJsonObject o = value.toObject();
    const QJsonValue code = o.value(QLatin1String("code"));
    if (!code.isDouble())
        return false;
    const double n = code.toDouble();
    if (std::floor(n) != n || n < -2147483648.0 || n > 2147483647.0)
        return false;
    const QJsonValue message = o.value(QLatin1String("message"));
    if (!message.isString() && !message.isNull() && !message.isUndefined())
        return false;
    if (out) {
        out->code = static_cast<ErrorCode>(static_cast<int>(n));
        out->message = message.toString();
        const QJsonValue data = o.value(QLatin1String("data"));
        out->data = data.isNull() ? QJsonValue(QJsonValue::Undefined) : data;
    }
    return true;
}

} // namespace malachi
