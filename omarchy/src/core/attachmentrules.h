// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure parts of ui/internal/window/attachments.go, download.go
// and embedded.go, signature.TileAttachments and widget.FileContentType:
// which parts of a message are shown as attachments, whether one can be
// opened, what is never opened, and the names files are written under.
//
// Attachment names and types are the sender's: everything here treats
// them as hostile, and nothing returned is ever markup.
#pragma once

#include "core/apireading.h"
#include "core/catalog.h"

#include <QList>
#include <QString>

#include <functional>

namespace malachi::reading {

// The time message.part of an attachment may take, and message.download.
inline constexpr int PartTimeoutMs = 60000;
inline constexpr int DownloadTimeoutMs = 5 * 60000;
// Files written for opening are swept when older than this.
inline constexpr qint64 OpenMaxAgeMs = 60 * 60 * 1000;

// The attachments without the part of a detached signature, which the
// signature's badge stands for.
QList<Attachment> tileAttachments(const Message &message);

// The attachments that get a tile: not the calendar part an invitation
// card shows (`cardPartId`, "" when no card is shown), and not a picture
// the HTML on display shows through its cid:.
QList<Attachment> chipAttachments(const QList<Attachment> &attachments, const MessageBody *body,
                                  const QString &cardPartId = QString());

enum class PartAvailability {
    Waiting,     // no body yet: nothing to decide
    Local,       // on this computer
    Remote,      // on the server only; downloaded when opened
    Unavailable, // cannot be opened or saved (`why`)
};

struct PartState {
    PartAvailability state = PartAvailability::Waiting;
    QString why;
};

PartState partState(const Attachment &attachment, const MessageBody *body, const Catalog &catalog);
// Whether a download of the message comes before the parts.
bool anyRemote(const QList<Attachment> &attachments, const MessageBody *body);

// Whether the file is a program or a script by its name or type: such a
// file is never opened, only saved.
bool executableAttachment(const QString &filename, const QString &contentType);
// What is said instead of opening one.
QString executableRefusal(const Catalog &catalog);

// Whether the part is an attached message (message/rfc822 or *.eml).
bool attachedMessage(const Attachment &attachment);
// The subtitle of an attached message's window: "Attached to “<subject>”".
QString attachedToText(const QString &subject, const Catalog &catalog);

// The name on a tile: the trimmed file name, or "Attachment".
QString chipName(const Attachment &attachment, const Catalog &catalog);

// The content type an icon is chosen by: the claimed one without its
// parameters, or a guess from the file name when the sender said nothing
// useful (GTK: gio's guess; here QMimeDatabase's by name).
QString fileContentType(const QString &filename, const QString &contentType);
// A coarse kind of that type for an icon: "image", "audio", "video",
// "pdf", "text", "archive", "message", "calendar", "document",
// "spreadsheet", "presentation", "program" or "file". Never shown as
// text.
QString iconKind(const Attachment &attachment);

// filepath.Base of Go on Unix: the last element of a path; "." for an
// empty one, "/" for slashes only.
QString baseName(const QString &path);

// The name a fetched part is written under: what message.part reported,
// else the listed name, else "attachment"; never a path.
QString fileName(const QString &servedName, const QString &listedName);

// A file name for a folder of the user's: `name` without its leading dots
// (".profile" is "profile"), so that nothing a message names is written
// as a hidden file; "attachment" when nothing is left.
QString visibleFileName(const QString &name);

// `name`, or name with " (2)", " (3)", … before the extension until
// `taken` says no. Gives up after 1000 tries and returns name.
QString uniqueName(const QString &name, const std::function<bool(const QString &)> &taken);

// The toast after Save All.
QString saveAllSummary(int saved, int failed, const Catalog &catalog);

// After a download the part is found again by number while it is the same
// file, else by name and type when exactly one matches; false otherwise.
// A null message (no download happened) gives the attachment itself.
bool partAfterDownload(const Attachment &attachment, const Message *downloaded, Attachment *out);

// The directory files are written to for opening:
// <runtime dir or cache dir>/malachi/open (api.SocketBase's runtime dir).
QString openDirFor(const QString &runtimeDir, const QString &cacheDir, const QString &flatpakId);

// The other texts of the tiles.
struct AttachmentTexts {
    QString moreActions;       // "More Actions"
    QString view;              // "_View"
    QString open;              // "_Open"
    QString saveAs;            // "Save _As…"
    QString saveAll;           // "Save _All"
    QString saveTitle;         // "Save Attachment"
    QString saveAllTitle;      // "Save Attachments"
    QString nestedUnavailable; // files inside an attached message
    QString couldNotOpen;      // "The attachment could not be opened"
};
AttachmentTexts attachmentTexts(const Catalog &catalog);

} // namespace malachi::reading
