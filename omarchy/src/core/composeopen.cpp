// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composeopen.h"

#include "core/jiratexts.h"
#include "core/readerformat.h"
#include "core/readerrules.h"
#include "core/withdownload.h"

namespace malachi::composeopen {

namespace {

QString T(const char *msgid) {
    return QString::fromUtf8(msgid);
}

// prefill.go displayNames
QString displayNames(const QList<Address> &list) {
    QStringList names;
    names.reserve(list.size());
    for (const Address &a : list)
        names.append(reading::displayName(a));
    return names.join(QStringLiteral(", "));
}

// prefill.go formatAll
QString formatAll(const QList<Address> &list) {
    QStringList parts;
    parts.reserve(list.size());
    for (const Address &a : list)
        parts.append(reading::formatAddress(a));
    return parts.join(QStringLiteral(", "));
}

// client.ErrDisconnected: no live connection, or one lost under the call.
bool disconnected(const CallError &error) {
    return error.kind == CallError::Kind::NotConnected || error.kind == CallError::Kind::Disconnected;
}

bool daemonCode(const CallError &error, ErrorCode code) {
    return error.kind == CallError::Kind::Daemon && error.error.code == code;
}

} // namespace

QString attribution(ComposeKind kind, const ComposeSource &src, const Catalog &tr) {
    QString s;
    switch (kind) {
    case ComposeKind::Reply:
    case ComposeKind::ReplyAll: {
        const QString names = displayNames(src.from);
        if (!src.date.isValid()) {
            // TRANSLATORS: quote header without a date; %s is the sender.
            s = tr.t(T("%s wrote:"), {names});
        } else {
            // TRANSLATORS: quote header; %s are the date and the sender.
            s = tr.t(T("On %s, %s wrote:"), {reading::formatDateTime(src.date, tr), names});
        }
        break;
    }
    case ComposeKind::Forward: {
        QStringList lines{tr.t(T("---------- Forwarded message ----------")), tr.t(T("From: %s"), {formatAll(src.from)})};
        if (src.date.isValid())
            lines.append(tr.t(T("Date: %s"), {reading::formatDateTime(src.date, tr)}));
        lines.append(tr.t(T("Subject: %s"), {src.subject}));
        if (!src.to.isEmpty())
            lines.append(tr.t(T("To: %s"), {formatAll(src.to)}));
        s = lines.join(QLatin1Char('\n'));
        break;
    }
    case ComposeKind::New:
    case ComposeKind::Edit:
        return QString();
    }
    // The daemon's cap; a message to hundreds of people has a To: line that
    // would break it. A lone surrogate becomes U+FFFD (strings.ToValidUTF8).
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar ch = s.at(i);
        if (ch.isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate())
            ++i;
        else if (ch.isSurrogate())
            s[i] = QChar(0xFFFD);
    }
    const QByteArray utf8 = s.toUtf8();
    if (utf8.size() > MaxDraftAttributionBytes) {
        const QByteArray ellipsis = QString(QChar(0x2026)).toUtf8();
        qsizetype cut = MaxDraftAttributionBytes - ellipsis.size();
        // Back to the start of a character: no byte of the cut is a
        // continuation byte left without its lead.
        while (cut > 0 && (uchar(utf8.at(cut)) & 0xC0) == 0x80)
            --cut;
        s = QString::fromUtf8(utf8.left(cut)) + QChar(0x2026);
    }
    return s;
}

ComposeSource composeSource(const QString &id, const MessageSummary &s, const reading::LoadedPtr &lm) {
    ComposeSource src;
    src.id = id;
    src.from = s.from;
    src.to = s.to;
    src.subject = s.subject;
    src.date = s.date;
    if (!lm)
        return src;
    if (const reading::MessagePtr m = lm->msg) {
        src.from = m->from;
        src.replyTo = m->replyTo;
        src.to = m->to;
        src.cc = m->cc;
        src.subject = m->subject;
        src.date = m->date;
    }
    if (lm->body && lm->body->bodyState == BodyState::Fetched)
        src.text = lm->body->text;
    return src;
}

bool forwardNeedsDownload(const reading::LoadedPtr &lm) {
    if (!lm || !lm->msg)
        return true;
    if (lm->body && lm->body->bodyState == BodyState::Pending)
        return true;
    for (const Attachment &a : lm->msg->attachments) {
        if (a.remote)
            return true;
    }
    return false;
}

bool replyNeedsDownload(const reading::LoadedPtr &lm) {
    return lm && reading::remotePictures(lm->body.get()) > 0;
}

bool askForwardWithout(const CallError &error) {
    if (!reading::failed(error) || disconnected(error) || reading::methodUnsupported(error))
        return false;
    if (daemonCode(error, ErrorCode::AttachmentTooBig))
        return false;
    return true;
}

QString composeWhat(ComposeKind kind, const Catalog &tr) {
    if (kind == ComposeKind::Forward)
        return tr.t(T("Preparing the forwarded message"));
    return tr.t(T("Preparing the reply"));
}

QString composeFallbackText(const QString &what, const CallError &error, const Catalog &tr) {
    if (disconnected(error) || daemonCode(error, ErrorCode::NotImplemented))
        return QString();
    return reading::rpcErrorText(what, error, tr);
}

bool draftOpenUnsupported(const CallError &error) {
    return daemonCode(error, ErrorCode::MethodNotFound) || daemonCode(error, ErrorCode::NotImplemented);
}

QString draftOpenErrorText(const CallError &error, const Catalog &tr) {
    if (daemonCode(error, ErrorCode::Unavailable))
        return tr.t(T("The draft has not been downloaded yet; try again in a moment"));
    return reading::rpcErrorText(tr.t(T("Opening the draft")), error, tr);
}

QString skippedText(int n, const Catalog &tr) {
    return tr.n(T("%d attachment of the draft could not be opened"), T("%d attachments of the draft could not be opened"), n,
                {n});
}

QString queuedText(bool comment, const Catalog &tr) {
    if (comment)
        return jira::commentQueued(tr);
    return tr.t(T("Message queued for sending"));
}

QString sendFailedText(const CallError &error, const Catalog &tr) {
    return reading::rpcErrorText(tr.t(T("Sending")), error, tr);
}

} // namespace malachi::composeopen
