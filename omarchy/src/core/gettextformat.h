// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// A small counterpart of windows/src/Malachi.Core/I18n/GettextFormat.cs: the
// msgids are Go printf patterns ("%d unread of %d", "Up to date · %s"), and
// this formats them and compares their directives. It knows what the
// catalogs use: %s, %d, %v, %q, %f (with a precision), %x, %c, a zero-padded
// width for %d, the argument indexes %2$s and %[2]s, and %%.
#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>

namespace malachi {

class GettextFormat {
public:
    // Formats the pattern with the arguments. Never fails: a directive
    // without its argument is written as "%!verb(MISSING)", as Go does, and
    // arguments the pattern does not use are left out.
    static QString format(const QString &pattern, const QVariantList &args);

    // The directives that consume an argument, as "index:verb" with the
    // 1-based argument index, sorted and each once; "NOVERB" for a pattern
    // that ends inside a directive. %% consumes nothing.
    static QStringList directives(const QString &pattern);

    // Whether two patterns consume the same arguments with the same verbs,
    // in any order (a translation may reorder with %2$s).
    static bool sameDirectives(const QString &a, const QString &b) { return directives(a) == directives(b); }
};

} // namespace malachi
