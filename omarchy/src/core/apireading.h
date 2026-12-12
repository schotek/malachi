// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types of reading a message, transcribed from docs/api.md (§4.3
// message.get, message.body, message.part, message.embedded,
// message.download; sender.add; config.get and config.set) and checked
// against backend/pkg/api/types.go. They follow core/apitypes.h and
// core/apimessages.h, whose Address and MessageSummary they use.
//
// Members of features this client does not show yet (the invitation card,
// the CRM records, the signature's notes) are kept as sent beside the
// members that are typed, so nothing the daemon said is lost.
//
// Every string here is a server's or a sender's: hostile input, shown as
// plain text only. The one exception is MessageBody.html, which is the
// sanitiser's output and goes to the locked web view and nowhere else.
#pragma once

#include "core/apimessages.h"

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>

#include <optional>

namespace malachi {

// api.MaxAttachmentDataBytes: the most message.part and attachment.get
// answer with; a bigger part is attachmentTooBig.
inline constexpr qint64 MaxAttachmentDataBytes = 16 << 20;
// api.LargeAttachmentMinBytes.
inline constexpr qint64 LargeAttachmentMinBytes = 100 << 10;

// api.RemoteContentPolicy names.
namespace remotecontent {
inline constexpr char Block[] = "block";
inline constexpr char KnownSenders[] = "knownSenders";
inline constexpr char Allow[] = "allow";
} // namespace remotecontent

// api.Attachment. filename is sanitised by the daemon and is still not
// trusted here: every use as a file name goes through
// core/attachmentrules.h.
struct Attachment {
    QString partId;
    QString filename;
    QString contentType;
    qint64 size = 0;
    bool isInline = false; // "inline": referenced from the HTML body via cid:
    QString contentId;
    bool remote = false; // on the server only; message.download fetches it

    static bool fromJson(const QJsonValue &value, Attachment *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.UnsubscribeOffer. method is "oneClick", "mailto" or "url", as sent.
struct UnsubscribeOffer {
    QString method;
    QString target;
    QString url;
    QDateTime unsubscribedAt; // invalid when absent

    static bool fromJson(const QJsonValue &value, UnsubscribeOffer *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.SignatureSigner: from the certificate or key, third-party data.
struct SignatureSigner {
    QString name;
    QString email;
    QString fingerprint;

    static bool fromJson(const QJsonValue &value, SignatureSigner *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.SignatureSummary. kind and status as sent; the notes stay as sent.
struct SignatureSummary {
    QString kind;
    QString status;
    std::optional<SignatureSigner> signer;
    QJsonArray notes;
    QString partId; // the detached signature's part, hidden among the attachments

    static bool fromJson(const QJsonValue &value, SignatureSummary *out, QString *problem = nullptr,
                         const QString &path = QString());
    // The summary as the API writes it (what the Go archive's signature
    // bridge reads: signaturebridge.h).
    QJsonObject toJson() const;
};

// api.CrmRecord; its items stay as sent.
struct CrmRecord {
    QString accountId;
    QString itemGuid;
    QDateTime savedAt;
    QDateTime checkedAt;
    bool isPrivate = false; // "private"
    bool automatic = false; // "auto"
    QJsonArray items;
    QString url;

    static bool fromJson(const QJsonValue &value, CrmRecord *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Message: a MessageSummary with the rest of the headers and the
// attachments. The summary's `invitation` and `signature` are the list's
// projections of the same members; the whole ones are invitationCard (as
// sent, with its part typed) and signatureSummary.
struct Message : MessageSummary {
    QList<Address> cc;
    QList<Address> bcc;
    QList<Address> replyTo;
    QString rfcMessageId; // display only
    QString inReplyTo;
    QStringList references;
    QList<Attachment> attachments;
    QMap<QString, QString> headers;
    std::optional<UnsubscribeOffer> unsubscribe;
    QJsonObject invitationCard;   // api.InvitationCard as sent; empty when absent
    QString invitationPartId;     // its partId: the calendar part the card shows
    QList<CrmRecord> crm;
    std::optional<SignatureSummary> signatureSummary;

    static bool fromJson(const QJsonValue &value, Message *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of message.get and of message.download.
struct MessageResult {
    Message message;

    static bool fromJson(const QJsonValue &value, MessageResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.BlockedContent: what the sanitiser took out.
struct BlockedContent {
    int remoteImages = 0;
    int remoteStyles = 0;
    int remoteFonts = 0;
    int scripts = 0;
    int forms = 0;
    int eventHandlers = 0;
    int dangerousUrls = 0;
    int embeddedFrames = 0;
    int trackingPixels = 0;

    static bool fromJson(const QJsonValue &value, BlockedContent *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Link.
struct Link {
    QString text;
    QString href;

    static bool fromJson(const QJsonValue &value, Link *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.BodyState.
enum class BodyState { Unknown, Fetched, Pending, TooBig, Failed };

// The result of message.body. html is the sanitiser's output: for the
// locked web view only.
struct MessageBody {
    QString messageId;
    BodyState bodyState = BodyState::Unknown;
    QString bodyStateName; // as sent
    bool hasHtml = false;
    QString html;
    bool htmlWithheld = false;
    QString text;
    BlockedContent blocked;
    QList<Link> links;
    QHash<QString, QString> inlineParts; // content id -> part id
    int remotePictures = 0;
    QString remoteContent; // the policy that was applied
    QString sanitizerVersion;
    bool quotedTrimmed = false;
    bool quotedFolded = false;
    QString quotedText;

    static bool fromJson(const QJsonValue &value, MessageBody *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of message.part. data is decoded from the wire's base64; a
// member that is not base64 is an error.
struct MessagePart {
    QString partId;
    QString contentType;
    QString filename;
    qint64 size = 0;
    QByteArray data;

    static bool fromJson(const QJsonValue &value, MessagePart *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of message.embedded: an attached message, read-only.
struct MessageEmbedded {
    QString partId;
    Message message;
    MessageBody body;

    static bool fromJson(const QJsonValue &value, MessageEmbedded *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Preferences (config.get). `raw` is the object as sent, which
// config.set echoes with one member changed, so members this client does
// not know survive.
struct Preferences {
    int syncIntervalSeconds = 0;
    QString remoteContent;
    int offlineDays = 0;
    QJsonObject raw;

    static bool fromJson(const QJsonValue &value, Preferences *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of config.get and of config.set.
struct ConfigResult {
    Preferences preferences;

    static bool fromJson(const QJsonValue &value, ConfigResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- params ------------------------------------------------------------------

// message.get and message.download.
QJsonObject messageParams(const QString &accountId, const QString &messageId);
// message.body. `remoteContent` is a name of remotecontent or empty (the
// user's preference); members that are empty or false are left out.
QJsonObject messageBodyParams(const QString &accountId, const QString &messageId, const QString &remoteContent,
                              bool trimQuoted, bool foldQuoted);
QJsonObject messagePartParams(const QString &accountId, const QString &messageId, const QString &partId);
QJsonObject messageEmbeddedParams(const QString &accountId, const QString &messageId, const QString &partId,
                                  const QString &remoteContent = QString());
QJsonObject senderAddParams(const QString &address);
// config.set: the preferences as config.get sent them with remoteContent
// replaced.
QJsonObject configSetRemoteContentParams(const Preferences &preferences, const QString &remoteContent);

} // namespace malachi
