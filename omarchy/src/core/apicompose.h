// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types of writing mail, transcribed from docs/api.md (§4.5 drafts
// and sending: draft.save, draft.list, draft.get, draft.delete,
// draft.create, draft.open, draft.markdown, message.send, outbox.retry;
// attachment.import, attachment.remove, attachment.get; contact.search)
// and checked against backend/pkg/api/types.go. They follow
// core/apitypes.h, core/apimessages.h and core/apireading.h, whose
// Address, IssueInfo, Attachment and BlockedContent they use.
// notify.draftsChanged is DraftsChangedNotification of core/apimessages.h.
//
// Every string of a result is a server's or a sender's: hostile input,
// shown as plain text only. The exceptions are Draft.htmlBody of a result
// and DraftMarkdownResult.html, which are the sanitiser's output and go to
// the compose editor's web view and nowhere else.
#pragma once

#include "core/apireading.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>

#include <optional>

namespace malachi {

// The limits draft.save and attachment.* enforce (api.MaxDraft…), so a
// client can check before it asks. MaxAttachmentDataBytes is in
// core/apireading.h, MaxForwardMessages in core/apimessages.h.
inline constexpr qint64 MaxDraftBodyBytes = 1 << 20;
inline constexpr int MaxDraftSubjectBytes = 1024;
inline constexpr int MaxDraftRecipients = 500;
inline constexpr int MaxDraftAttachments = 100;
inline constexpr qint64 MaxAttachmentBytes = 25 << 20;
inline constexpr qint64 MaxDraftAttachmentBytes = 25 << 20;
inline constexpr int MaxDraftAttributionBytes = 2048;
inline constexpr int MaxDraftAttributionLines = 16;
inline constexpr int DefaultContactLimit = 10;
inline constexpr int MaxContactLimit = 50;
inline constexpr int MaxContactQueryBytes = 256;

// api.ComposeMode: how draft.create pre-fills a draft. A name this client
// does not know is Unknown.
enum class ComposeMode { Unknown, New, Reply, ReplyAll, Forward };

ComposeMode composeModeFromName(const QString &name);
// "new", "reply", "replyAll", "forward"; empty for Unknown.
QString composeModeName(ComposeMode mode);

// api.CommentVisibility names.
namespace commentvisibility {
inline constexpr char Public[] = "public";
inline constexpr char Internal[] = "internal";
} // namespace commentvisibility

// api.QuoteForm names (DraftCreateResult.quoted).
namespace quoteform {
inline constexpr char Html[] = "html";
inline constexpr char Text[] = "text";
inline constexpr char None[] = "none";
} // namespace quoteform

// api.ContactSource names; an open enumeration, kept as sent.
namespace contactsource {
inline constexpr char Sent[] = "sent";
inline constexpr char AddressBook[] = "addressBook";
inline constexpr char Contacts[] = "contacts";
} // namespace contactsource

// api.ContactSearchScope names.
namespace contactscope {
inline constexpr char Account[] = "account";
inline constexpr char All[] = "all";
} // namespace contactscope

// An api.Address as the wire carries it: the name is left out when empty.
QJsonObject addressToJson(const Address &address);
QJsonArray addressesToJson(const QList<Address> &addresses);

// api.IssueInfo as the Go client's struct writes it: key, summary and
// status always, every other member when set; statusCategory is the name
// as sent.
QJsonObject issueInfoToJson(const IssueInfo &issue);

// api.DraftAttachment: a file in the daemon's attachment store. In
// draft.save only the id is read.
struct DraftAttachment {
    QString id;
    QString filename;
    QString contentType;
    qint64 size = 0;
    bool isInline = false; // "inline": referenced from the body as cid:<contentId>
    QString contentId;

    bool operator==(const DraftAttachment &o) const {
        return id == o.id && filename == o.filename && contentType == o.contentType && size == o.size &&
               isInline == o.isInline && contentId == o.contentId;
    }
    bool operator!=(const DraftAttachment &o) const { return !(*this == o); }

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, DraftAttachment *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.DraftComment: where a comment draft goes and who may read it.
// visibility is as sent: "" is public.
struct DraftComment {
    IssueInfo issue;
    QString visibility;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, DraftComment *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Draft: a message being composed. The daemon is the authority for
// every derived member.
struct Draft {
    QString id; // empty on the first save
    QString accountId;
    int version = 0;
    QList<Address> to;
    QList<Address> cc;
    QList<Address> bcc;
    QString subject;
    QString textBody;
    QString htmlBody; // in a result the sanitiser's output: for the editor only
    QString inReplyTo;
    QString forwarding;
    QList<DraftAttachment> attachments;
    QString replaces;
    std::optional<DraftComment> comment;
    bool local = false;
    QDateTime updatedAt; // the daemon's; invalid when absent, never sent

    // The draft as draft.save takes it: empty optional members left out,
    // as the Go client's struct sends them.
    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue &value, Draft *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of draft.save: what the daemon stored, which is what will be
// sent.
struct DraftSaveResult {
    QString draftId;
    int version = 0;
    QString textBody;
    QString htmlBody;
    BlockedContent blocked;
    QList<DraftAttachment> attachments;

    static bool fromJson(const QJsonValue &value, DraftSaveResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of draft.list: the newest first, with whole bodies.
struct DraftListResult {
    QList<Draft> drafts;
    PageInfo page;

    static bool fromJson(const QJsonValue &value, DraftListResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of draft.get.
struct DraftGetResult {
    Draft draft;

    static bool fromJson(const QJsonValue &value, DraftGetResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// draft.create: an unsaved template of a new message, a reply or a
// forward. Members that are empty are left out.
struct DraftCreateParams {
    QString accountId;
    ComposeMode mode = ComposeMode::New;
    QString messageId;        // required unless the mode is New or messageIds is set
    QString mailto;           // New only
    QString attribution;      // the client's line above the quote; plain text
    QString messageAccountId; // Forward only: the account of the message when it differs
    QStringList messageIds;   // Forward only: 2 to MaxForwardMessages messages, each attached whole

    QJsonObject toJson() const;
};

// The result of draft.create. The draft has no id and version 0; nothing
// is stored until the first draft.save. quoted is a name of quoteform, as
// sent.
struct DraftCreateResult {
    Draft draft;
    QString quoted;
    BlockedContent blocked;
    QList<Attachment> skipped; // parts of the original that were not imported

    static bool fromJson(const QJsonValue &value, DraftCreateResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of draft.open: a message of the Drafts folder as a draft.
struct DraftOpenResult {
    Draft draft;
    BlockedContent blocked;
    QList<Attachment> skipped;

    static bool fromJson(const QJsonValue &value, DraftOpenResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of draft.markdown. html is the sanitiser's output: for the
// editor only.
struct DraftMarkdownResult {
    bool markdown = false;
    QString html;

    static bool fromJson(const QJsonValue &value, DraftMarkdownResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of message.send: the message is queued, not delivered.
struct MessageSendResult {
    QString outboxId;

    static bool fromJson(const QJsonValue &value, MessageSendResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of attachment.import.
struct AttachmentImportResult {
    DraftAttachment attachment;

    static bool fromJson(const QJsonValue &value, AttachmentImportResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of attachment.get. data is decoded from the wire's base64; a
// member that is not base64 is an error.
struct AttachmentGetResult {
    QString attachmentId;
    QString filename;
    QString contentType;
    qint64 size = 0;
    QByteArray data;

    static bool fromJson(const QJsonValue &value, AttachmentGetResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Contact: one recipient suggestion. name and book are untrusted
// display text; source is a name of contactsource, as sent.
struct Contact {
    QString name;
    QString address;
    QString source;
    QString book;
    QString contactId;

    bool operator==(const Contact &o) const {
        return name == o.name && address == o.address && source == o.source && book == o.book &&
               contactId == o.contactId;
    }
    bool operator!=(const Contact &o) const { return !(*this == o); }

    static bool fromJson(const QJsonValue &value, Contact *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of contact.search: ranked, the best first.
struct ContactSearchResult {
    QList<Contact> contacts;

    static bool fromJson(const QJsonValue &value, ContactSearchResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- params ------------------------------------------------------------------

QJsonObject draftSaveParams(const Draft &draft);
QJsonObject draftListParams(const QString &accountId, const QString &cursor = QString(), int limit = 0);
// draft.get and draft.delete.
QJsonObject draftParams(const QString &accountId, const QString &draftId);
QJsonObject draftOpenParams(const QString &accountId, const QString &messageId);
QJsonObject draftMarkdownParams(const QString &text);
QJsonObject messageSendParams(const QString &accountId, const QString &draftId, int version);
QJsonObject outboxRetryParams(const QString &accountId, const QString &messageId);
// attachment.import of a file: `path` must be absolute. `filename`
// overrides the file's own name when not empty.
QJsonObject attachmentImportPathParams(const QString &accountId, const QString &path, bool isInline = false,
                                       const QString &filename = QString());
// attachment.import of pasted or dragged content, at most
// MaxAttachmentDataBytes; `filename` is required.
QJsonObject attachmentImportDataParams(const QString &accountId, const QByteArray &data, const QString &filename,
                                       bool isInline = false);
// attachment.remove and attachment.get.
QJsonObject attachmentParams(const QString &accountId, const QString &attachmentId);
// contact.search. `limit` 0 and an empty `scope` are left out (the
// daemon's defaults).
QJsonObject contactSearchParams(const QString &accountId, const QString &query, int limit = 0,
                                const QString &scope = QString());

} // namespace malachi
