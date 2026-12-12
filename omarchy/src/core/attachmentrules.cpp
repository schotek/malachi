// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/attachmentrules.h"

#include "core/gettextformat.h"
#include "core/loadedmessage.h"
#include "core/paths.h"
#include "core/readerformat.h"

#include <QDir>
#include <QMimeDatabase>
#include <QSet>

namespace malachi::reading {

namespace {

// The media type without its parameters, lower case.
QString bareType(const QString &contentType) {
    QString ct = contentType.trimmed().toLower();
    const qsizetype semi = ct.indexOf(QLatin1Char(';'));
    if (semi >= 0)
        ct = ct.left(semi).trimmed();
    return ct;
}

const QSet<QString> &executableExtensions() {
    static const QSet<QString> set = {
        QStringLiteral("exe"),  QStringLiteral("com"),      QStringLiteral("bat"),     QStringLiteral("cmd"),
        QStringLiteral("msi"),  QStringLiteral("scr"),      QStringLiteral("pif"),     QStringLiteral("ps1"),
        QStringLiteral("vbs"),  QStringLiteral("vbe"),      QStringLiteral("js"),      QStringLiteral("jse"),
        QStringLiteral("wsf"),  QStringLiteral("wsh"),      QStringLiteral("hta"),     QStringLiteral("jar"),
        QStringLiteral("sh"),   QStringLiteral("bash"),     QStringLiteral("zsh"),     QStringLiteral("run"),
        QStringLiteral("bin"),  QStringLiteral("appimage"), QStringLiteral("desktop"), QStringLiteral("py"),
        QStringLiteral("pl"),   QStringLiteral("rb"),       QStringLiteral("php"),     QStringLiteral("lnk"),
        QStringLiteral("reg"),  QStringLiteral("dll"),      QStringLiteral("so"),
    };
    return set;
}

const QSet<QString> &executableTypes() {
    static const QSet<QString> set = {
        QStringLiteral("application/x-executable"),
        QStringLiteral("application/x-sharedlib"),
        QStringLiteral("application/x-shellscript"),
        QStringLiteral("application/x-desktop"),
        QStringLiteral("application/x-ms-dos-executable"),
        QStringLiteral("application/x-msdownload"),
        QStringLiteral("application/x-msi"),
        QStringLiteral("application/vnd.microsoft.portable-executable"),
        QStringLiteral("application/x-elf"),
        QStringLiteral("application/x-pie-executable"),
        QStringLiteral("application/java-archive"),
        QStringLiteral("application/x-java-archive"),
        QStringLiteral("application/vnd.appimage"),
        QStringLiteral("application/x-iso9660-appimage"),
        QStringLiteral("application/x-bat"),
        QStringLiteral("application/x-msdos-program"),
        QStringLiteral("application/x-perl"),
        QStringLiteral("application/javascript"),
        QStringLiteral("application/x-ms-shortcut"),
        QStringLiteral("application/hta"),
        QStringLiteral("text/x-shellscript"),
        QStringLiteral("text/x-python"),
        QStringLiteral("text/x-perl"),
        QStringLiteral("text/javascript"),
        QStringLiteral("text/x-msdos-batch"),
    };
    return set;
}

// filepath.Ext of Go without its dot: what follows the last dot of the
// last element; "" when it has none.
QString extension(const QString &path) {
    for (qsizetype i = path.size() - 1; i >= 0 && path.at(i) != QLatin1Char('/'); --i) {
        if (path.at(i) == QLatin1Char('.'))
            return path.mid(i + 1);
    }
    return QString();
}

} // namespace

QList<Attachment> tileAttachments(const Message &message) {
    const auto &sig = message.signatureSummary;
    QList<Attachment> out;
    out.reserve(message.attachments.size());
    for (const Attachment &a : message.attachments) {
        if (sig && !sig->partId.isEmpty() && a.partId == sig->partId)
            continue;
        out.append(a);
    }
    return out;
}

QList<Attachment> chipAttachments(const QList<Attachment> &attachments, const MessageBody *body,
                                  const QString &cardPartId) {
    const bool html = showsHtml(body);
    QList<Attachment> out;
    out.reserve(attachments.size());
    for (const Attachment &a : attachments) {
        if (!cardPartId.isEmpty() && a.partId == cardPartId)
            continue;
        if (html && !a.contentId.isEmpty() && !a.partId.isEmpty() && body->inlineParts.value(a.contentId) == a.partId)
            continue;
        out.append(a);
    }
    return out;
}

PartState partState(const Attachment &a, const MessageBody *body, const Catalog &catalog) {
    if (!body)
        return {PartAvailability::Waiting, QString()};
    switch (body->bodyState) {
    case BodyState::TooBig:
        return {PartAvailability::Unavailable, catalog.t(QStringLiteral("This message is too large to download."))};
    case BodyState::Failed:
        return {PartAvailability::Unavailable, catalog.t(QStringLiteral("This message could not be read."))};
    default:
        break;
    }
    if (a.size > MaxAttachmentDataBytes)
        return {PartAvailability::Unavailable,
                catalog.t(QStringLiteral("Attachments over %s cannot be opened or saved yet."),
                          {formatSize(MaxAttachmentDataBytes, catalog)})};
    if (a.remote || body->bodyState == BodyState::Pending)
        return {PartAvailability::Remote,
                catalog.t(QStringLiteral("On the server only; it is downloaded when you open it"))};
    if (body->bodyState == BodyState::Fetched)
        return {PartAvailability::Local, QString()};
    return {PartAvailability::Waiting, QString()};
}

bool anyRemote(const QList<Attachment> &attachments, const MessageBody *body) {
    const Catalog english;
    for (const Attachment &a : attachments) {
        if (partState(a, body, english).state == PartAvailability::Remote)
            return true;
    }
    return false;
}

bool executableAttachment(const QString &filename, const QString &contentType) {
    const QString ext = extension(filename.trimmed()).toLower();
    if (!ext.isEmpty() && executableExtensions().contains(ext))
        return true;
    return executableTypes().contains(bareType(contentType));
}

QString executableRefusal(const Catalog &catalog) {
    return catalog.t(
        QStringLiteral("Programs and scripts are not opened directly; save the file and decide yourself."));
}

bool attachedMessage(const Attachment &a) {
    return bareType(a.contentType) == QLatin1String("message/rfc822") ||
           a.filename.trimmed().toLower().endsWith(QLatin1String(".eml"));
}

QString attachedToText(const QString &subject, const Catalog &catalog) {
    return catalog.t(QStringLiteral("Attached to “%s”"), {subject});
}

QString chipName(const Attachment &a, const Catalog &catalog) {
    const QString n = a.filename.trimmed();
    return n.isEmpty() ? catalog.t(QStringLiteral("Attachment")) : n;
}

QString fileContentType(const QString &filename, const QString &contentType) {
    QString ct = bareType(contentType);
    if (ct.isEmpty() || ct == QLatin1String("application/octet-stream")) {
        // By the name alone: the content is never read for this.
        const QString name = baseName(filename.trimmed());
        if (!name.isEmpty() && name != QLatin1String(".") && name != QLatin1String("/") &&
            !name.contains(QChar(0))) {
            const QList<QMimeType> guesses = QMimeDatabase().mimeTypesForFileName(name);
            if (!guesses.isEmpty())
                ct = guesses.first().name();
        }
    }
    if (ct.isEmpty())
        ct = QStringLiteral("application/octet-stream");
    return ct;
}

QString iconKind(const Attachment &a) {
    if (attachedMessage(a))
        return QStringLiteral("message");
    if (executableAttachment(a.filename, a.contentType))
        return QStringLiteral("program");
    const QString ct = fileContentType(a.filename, a.contentType);
    if (executableTypes().contains(ct))
        return QStringLiteral("program");
    if (ct.startsWith(QLatin1String("image/")))
        return QStringLiteral("image");
    if (ct.startsWith(QLatin1String("audio/")))
        return QStringLiteral("audio");
    if (ct.startsWith(QLatin1String("video/")))
        return QStringLiteral("video");
    if (ct == QLatin1String("application/pdf"))
        return QStringLiteral("pdf");
    if (ct == QLatin1String("text/calendar"))
        return QStringLiteral("calendar");
    if (ct.contains(QLatin1String("spreadsheet")) || ct.contains(QLatin1String("ms-excel")) ||
        ct == QLatin1String("text/csv"))
        return QStringLiteral("spreadsheet");
    if (ct.contains(QLatin1String("presentation")) || ct.contains(QLatin1String("ms-powerpoint")))
        return QStringLiteral("presentation");
    if (ct.contains(QLatin1String("wordprocessing")) || ct.contains(QLatin1String("msword")) ||
        ct.contains(QLatin1String("opendocument.text")) || ct == QLatin1String("application/rtf"))
        return QStringLiteral("document");
    if (ct.startsWith(QLatin1String("text/")))
        return QStringLiteral("text");
    if (ct.contains(QLatin1String("zip")) || ct.contains(QLatin1String("compressed")) ||
        ct.contains(QLatin1String("-tar")) || ct.contains(QLatin1String("archive")))
        return QStringLiteral("archive");
    return QStringLiteral("file");
}

QString baseName(const QString &path) {
    if (path.isEmpty())
        return QStringLiteral(".");
    qsizetype end = path.size();
    while (end > 0 && path.at(end - 1) == QLatin1Char('/'))
        --end;
    if (end == 0)
        return QStringLiteral("/");
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'), end - 1);
    return path.mid(slash + 1, end - slash - 1);
}

QString fileName(const QString &servedName, const QString &listedName) {
    for (const QString &candidate : {servedName, listedName}) {
        const QString n = baseName(candidate.trimmed());
        if (!n.isEmpty() && n != QLatin1String(".") && n != QLatin1String("/"))
            return n;
    }
    return QStringLiteral("attachment");
}

QString visibleFileName(const QString &name) {
    qsizetype dots = 0;
    while (dots < name.size() && name.at(dots) == QLatin1Char('.'))
        ++dots;
    const QString rest = name.mid(dots).trimmed();
    return rest.isEmpty() ? QStringLiteral("attachment") : rest;
}

QString uniqueName(const QString &name, const std::function<bool(const QString &)> &taken) {
    if (!taken(name))
        return name;
    QString base = name;
    QString ext;
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        base = name.left(dot);
        ext = name.mid(dot);
    }
    for (int n = 2; n < 1000; ++n) {
        const QString candidate = QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(ext);
        if (!taken(candidate))
            return candidate;
    }
    return name;
}

QString saveAllSummary(int saved, int failed, const Catalog &catalog) {
    if (failed == 0)
        return catalog.n(QStringLiteral("Saved %d attachment"), QStringLiteral("Saved %d attachments"), saved);
    return catalog.t(QStringLiteral("%d of %d attachments could not be saved"), {failed, saved + failed});
}

bool partAfterDownload(const Attachment &a, const Message *downloaded, Attachment *out) {
    if (!downloaded) {
        if (out)
            *out = a;
        return true;
    }
    Attachment match;
    int n = 0;
    for (const Attachment &b : downloaded->attachments) {
        if (b.filename != a.filename || b.contentType != a.contentType)
            continue;
        if (b.partId == a.partId) {
            if (out)
                *out = b;
            return true;
        }
        match = b;
        ++n;
    }
    if (n == 1) {
        if (out)
            *out = match;
        return true;
    }
    return false;
}

QString openDirFor(const QString &runtimeDir, const QString &cacheDir, const QString &flatpakId) {
    QString base = paths::socketBase(runtimeDir, flatpakId);
    if (base.isEmpty())
        base = cacheDir;
    // filepath.Join: an empty base gives a relative path, which
    // purgeOpenDir refuses.
    if (base.isEmpty())
        return QStringLiteral("malachi/open");
    return QDir::cleanPath(base + QStringLiteral("/malachi/open"));
}

AttachmentTexts attachmentTexts(const Catalog &catalog) {
    AttachmentTexts t;
    t.moreActions = catalog.t(QStringLiteral("More Actions"));
    t.view = catalog.t(QStringLiteral("_View"));
    t.open = catalog.t(QStringLiteral("_Open"));
    t.saveAs = catalog.t(QStringLiteral("Save _As…"));
    t.saveAll = catalog.t(QStringLiteral("Save _All"));
    t.saveTitle = catalog.t(QStringLiteral("Save Attachment"));
    t.saveAllTitle = catalog.t(QStringLiteral("Save Attachments"));
    t.nestedUnavailable =
        catalog.t(QStringLiteral("Files inside an attached message cannot be opened or saved yet."));
    t.couldNotOpen = catalog.t(QStringLiteral("The attachment could not be opened"));
    return t;
}

} // namespace malachi::reading
