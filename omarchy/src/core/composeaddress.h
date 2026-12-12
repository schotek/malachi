// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// What the user typed into a recipient row, read into addresses: the port
// of ui/internal/compose/address.go (ParseAddressList, splitAddressRanges,
// FormatAddressList).
//
// The Go code reads one mailbox with net/mail.ParseAddress. This file
// carries that parser too (parseMailbox), transcribed from Go's
// net/mail: addr-spec first, else a phrase and an angle-addr, with quoted
// strings, comments, domain literals and groups of one address. It does
// not decode RFC 2047 encoded words in a typed name: nobody types them,
// and a name that looks like one stays as typed.
//
// The daemon validates authoritatively; this is only immediate feedback.
// Positions are indexes of QString (UTF-16 code units), not bytes.
#pragma once

#include "core/apimessages.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace malachi::composeaddress {

// One mailbox, as net/mail.ParseAddress reads it. False when text is not
// exactly one mailbox.
bool parseMailbox(const QString &text, Address *out);

// A range [start, end) of a string.
struct Span {
    qsizetype start = 0;
    qsizetype end = 0;

    bool operator==(const Span &o) const { return start == o.start && end == o.end; }
};

// One range per entry, separators excluded, the last one running to the end
// of text: commas and semicolons outside quotes and angle brackets
// separate, and with lineBreaks CR, LF and tab as well (the paste rule of
// ui/internal/recipients).
QList<Span> splitAddressRanges(const QString &text, bool lineBreaks = false);

struct ParsedList {
    QList<Address> addresses;
    QStringList invalid;
};

// "Name <a@b>, c@d; e@f" as addresses; entries that do not parse come back
// in invalid, trimmed.
ParsedList parseAddressList(const QString &text);

// "Name <addr>" or "addr"; a name with a separator or a quote is quoted.
QString formatAddress(const Address &address);

// The inverse of parseAddressList for prefilled rows.
QString formatAddressList(const QList<Address> &addresses);

} // namespace malachi::composeaddress
