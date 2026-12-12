// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure formatting of ui/internal/widget/format.go that the
// message list needs, and of ui/internal/widget/highlight.go (validRanges;
// highlightAttrs becomes highlightRanges, UTF-16 ranges for QML instead of
// Pango attributes). The widget code of that package is GTK's and is not
// ported.
//
// Names and addresses are attacker-controlled text: nothing here cleans
// them beyond what the Go does (trimming), and callers show every result
// as plain text.
//
// Where the Go reads the global catalogue (i18n.T/N/C) the functions take
// the Catalog, and where it formats a date through GLib
// (g_date_time_format) they take the QLocale whose month and day names are
// written; the format itself is the translated strftime msgid.
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"

#include <QDateTime>
#include <QList>
#include <QLocale>
#include <QString>

namespace malachi {
namespace listformat {

// The short form of an address for lists and avatars: the name if the
// backend parsed one, otherwise the bare address, both trimmed.
QString displayName(const Address &a);

// The long form: "Name <addr>", or just the address or just the name.
QString formatAddress(const Address &a);

// Joins the display names of a conversation's participants in the order
// given (newest first), each address once, compared case-insensitively;
// entries with neither name nor address are skipped.
QString formatParticipants(const Catalog &tr, const QList<Address> &list);

// The badge of a conversation row: the member count from two on, nothing
// below.
QString threadCountText(int n);

// Writes t's wall clock, in t's own zone, with a strftime format as GLib's
// g_date_time_format does, names from `locale`. Supported: %a %A %b %B %h
// (and %Ob %OB %Oh, the standalone month), %C %d %e %F %H %I %j %k %l %m
// %M %n %p %P %R %s %S %t %T %u %w %y %Y %z %Z %D and %%, with the flags
// '-' (no padding), '_' (pad with spaces), '0' (pad with zeros) and '^'
// (upper case); the E and O modifiers are otherwise ignored. A directive
// it does not know (%c, %x, %X, %G, %V, …) is copied through unchanged, and
// so is a '%' the format ends with. Empty for an invalid t.
QString strftime(const QDateTime &t, const QString &format, const QLocale &locale);

// A message date for the list, relative to now: the time for today, day
// and month for the current year, the full date otherwise. Days are
// compared, and t is shown, in the zone of `now` (the Go's time.Local).
// Empty for an invalid t.
QString formatDate(const Catalog &tr, const QLocale &locale, const QDateTime &t, const QDateTime &now);

// A wall-clock time, in t's zone.
QString formatTime(const Catalog &tr, const QLocale &locale, const QDateTime &t);

// A full date with time, in t's zone (quote headers, "draft saved").
QString formatDateTime(const Catalog &tr, const QLocale &locale, const QDateTime &t);

// A byte count in decimal units: B, kB, MB or GB, one decimal below 100
// ("41.1 kB", "7.2 MB", "123 kB"), with the translated decimal separator
// ("41,1 kB" in Czech).
QString formatSize(const Catalog &tr, qint64 n);

// The line over the attachment tiles of a message: how many there are and
// their total size ("2 attachments · 255 kB").
QString attachmentSummary(const Catalog &tr, int count, qint64 total);

// Caps the bold ranges of one label.
inline constexpr int MaxHighlights = 32;

// Keeps the ranges that can be applied to the UTF-8 text as they are:
// inside it, not empty, starting and ending on a character boundary, in
// order and not overlapping, at most MaxHighlights. The daemon promises
// all of that (docs/api.md, search.query); a range that breaks it is
// dropped rather than trusted. Ranges with the same start keep the order
// they came in (the Go's sort leaves that order open).
QList<MatchRange> validRanges(const QByteArray &utf8, const QList<MatchRange> &ranges);

// A range of a QString in UTF-16 code units.
struct Utf16Range {
    int start = 0;
    int length = 0;

    bool operator==(const Utf16Range &o) const { return start == o.start && length == o.length; }
    bool operator!=(const Utf16Range &o) const { return !(*this == o); }
};

// The ranges of text to show bold: `byteRanges` are byte offsets into the
// UTF-8 of text (api MatchRange), checked by validRanges and converted to
// UTF-16 offsets of the QString. Empty without any valid one, and for a
// text with a lone surrogate, which has no UTF-8 to count bytes of.
QList<Utf16Range> highlightRanges(const QString &text, const QList<MatchRange> &byteRanges);

} // namespace listformat
} // namespace malachi
