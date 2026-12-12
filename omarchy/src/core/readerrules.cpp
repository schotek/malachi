// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/readerrules.h"

#include "core/readerformat.h"

namespace malachi::reading {

QString subjectText(const QString &subject, const Catalog &catalog) {
    const QString s = subject.trimmed();
    return s.isEmpty() ? catalog.t(QStringLiteral("(No subject)")) : s;
}

QString bodyText(const MessageBody *body, const Catalog &catalog) {
    if (!body)
        return catalog.t(QStringLiteral("(Empty message)"));
    switch (body->bodyState) {
    case BodyState::Pending:
        return catalog.t(QStringLiteral("Downloading…"));
    case BodyState::TooBig:
        return catalog.t(QStringLiteral("This message is too large to download."));
    case BodyState::Failed:
        return catalog.t(QStringLiteral("This message could not be read."));
    default:
        break;
    }
    QString text = body->text;
    qsizetype end = text.size();
    while (end > 0) {
        const QChar c = text.at(end - 1);
        if (c != QLatin1Char(' ') && c != QLatin1Char('\t') && c != QLatin1Char('\r') && c != QLatin1Char('\n'))
            break;
        --end;
    }
    text.truncate(end);
    if (text.trimmed().isEmpty())
        return catalog.t(QStringLiteral("(Empty message)"));
    return text;
}

QString bodyErrorText(const CallError &error, const Catalog &catalog) {
    return rpcErrorText(catalog.t(QStringLiteral("Loading the message")), error, catalog);
}

QString withheldHint(const Catalog &catalog) {
    return catalog.t(QStringLiteral(
        "The formatted version of this message could not be shown safely; this is its plain text."));
}

QJsonObject shownSignature(const MessageSummary &s, const LoadedMessage *lm) {
    if (lm && lm->msg)
        return lm->msg->signatureSummary ? lm->msg->signatureSummary->toJson() : QJsonObject();
    if (!s.signature || !lm || lm->getting || !lm->getErr)
        return QJsonObject();
    return QJsonObject{{QStringLiteral("kind"), s.signature->kind}, {QStringLiteral("status"), s.signature->status}};
}

QString signatureFrom(const MessageSummary &s, const LoadedMessage *lm) {
    const QList<Address> &from = lm && lm->msg ? lm->msg->from : s.from;
    return from.isEmpty() ? QString() : from.first().address;
}

bool readsWithoutBody(const MessageSummary &summary) {
    return summary.issue && summary.issue->item == IssueItemKind::Event;
}

int loadableImages(const MessageBody *body) {
    if (!body || body->html.isEmpty() || body->remoteContent != QLatin1String(remotecontent::Block))
        return 0;
    return body->blocked.remoteImages;
}

RemoteBarState remoteBarStateFor(const LoadedMessage *lm) {
    RemoteBarState st;
    if (!lm)
        return st;
    if (lm->loadingImages) {
        st.visible = true;
        st.loading = true;
        return st;
    }
    const int n = loadableImages(lm->body.get());
    st.visible = n > 0;
    st.blocked = n;
    return st;
}

QString remoteBarText(const RemoteBarState &state, const Catalog &catalog) {
    if (state.loading)
        return catalog.t(QStringLiteral("Loading remote images…"));
    if (state.blocked > 0)
        return catalog.n(QStringLiteral("%d remote image was blocked"),
                         QStringLiteral("%d remote images were blocked"), state.blocked);
    return QString();
}

QString loadImagesLabel(const Catalog &catalog) {
    return catalog.t(QStringLiteral("Load _Images"));
}

QString trustSenderLabel(const Catalog &catalog) {
    return catalog.t(QStringLiteral("Always From This _Sender"));
}

QString trustSenderTooltip(const Catalog &catalog) {
    return catalog.t(QStringLiteral("Load remote images now and whenever this sender writes"));
}

int remotePictures(const MessageBody *body) {
    if (!showsHtml(body) || body->remotePictures < 0)
        return 0;
    return body->remotePictures;
}

PicturesBarState picturesBarStateFor(const LoadedMessage *lm) {
    PicturesBarState st;
    if (!lm)
        return st;
    if (lm->loadingPictures) {
        st.visible = true;
        st.loading = true;
        return st;
    }
    const int n = remotePictures(lm->body.get());
    st.visible = n > 0;
    st.remote = n;
    return st;
}

QString picturesBarText(const PicturesBarState &state, const Catalog &catalog) {
    if (state.loading)
        return catalog.t(QStringLiteral("Downloading pictures…"));
    if (state.remote > 0)
        return catalog.n(QStringLiteral("%d picture of this message is on the server only"),
                         QStringLiteral("%d pictures of this message are on the server only"), state.remote);
    return QString();
}

QString downloadPicturesLabel(const Catalog &catalog) {
    return catalog.t(QStringLiteral("_Download Pictures"));
}

bool recheckPictures(const LoadedMessage *lm, const QString &partId) {
    if (!lm || lm->picturesRechecked || lm->fetching || lm->loadingImages || lm->loadingPictures)
        return false;
    if (!showsHtml(lm->body) || lm->body->remotePictures > 0)
        return false;
    for (const QString &p : lm->body->inlineParts) {
        if (p == partId)
            return true;
    }
    return false;
}

bool reloadAfterDownload(const LoadedMessage *lm) {
    return lm && !lm->loadingPictures && !lm->fetching && remotePictures(lm->body.get()) > 0;
}

FoldedAddresses foldAddresses(const QList<Address> &list, bool expanded) {
    FoldedAddresses out;
    for (const Address &a : list) {
        if (!displayName(a).isEmpty())
            out.shown.append(a);
    }
    if (expanded || out.shown.size() <= AddressChipsFolded + 1)
        return out;
    out.more = int(out.shown.size()) - AddressChipsFolded;
    out.shown = out.shown.mid(0, AddressChipsFolded);
    return out;
}

QString addressKey(const QString &accountId, const QList<Address> &shown, int more) {
    QString key = accountId;
    for (const Address &a : shown) {
        key += QChar(0);
        key += a.name;
        key += QChar(1);
        key += a.address;
    }
    key += QChar(0);
    key += QString::number(more);
    return key;
}

QString moreAddressesText(int more, const Catalog &catalog) {
    return catalog.n(QStringLiteral("+%d more"), QStringLiteral("+%d more"), more);
}

bool fitsBody(int px, int room) {
    return px >= 0 && room > 0 && px <= room;
}

} // namespace malachi::reading
