// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of windows/src/Malachi.Core/I18n/PoFile.cs and PoEntry.cs. GTK: msgfmt
// reads the same files.
//
// po/ is the single source of the texts of every client. This client parses
// po/<lang>.po at run time. A file is hostile input like any other: parsing
// never throws, never loops and reports the first malformed line by number.
#pragma once

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>

#include <optional>

namespace malachi {

// One entry of a PO or POT file.
struct PoEntry {
    // gettext's EOT separator between the context and the msgid of a key.
    static constexpr char16_t ContextSeparator = u'\x04';

    bool hasContext = false;
    QString msgctxt;
    QString msgid; // empty for the header
    bool hasPlural = false;
    QString msgidPlural;
    QString msgstr; // empty when untranslated
    QMap<int, QString> msgstrPlural; // by msgstr[i] index
    QSet<QString> flags; // of the "#," comments: fuzzy, c-format, no-c-format, ...
    bool obsolete = false; // "#~"
    int line = 0; // the line the entry starts on, 1-based

    // The catalog key: the msgid, or msgctxt + U+0004 + msgid.
    QString key() const;
    bool isHeader() const { return msgid.isEmpty() && !hasContext; }
    bool fuzzy() const { return flags.contains(QStringLiteral("fuzzy")); }
    // Not flagged no-c-format (the strftime msgids are).
    bool isPrintfFormat() const { return !flags.contains(QStringLiteral("no-c-format")); }
};

// A parsed PO or POT file.
class PoFile {
public:
    // Files larger than this are refused unread.
    static constexpr qsizetype MaxBytes = 16 * 1024 * 1024;

    // Parses the text of a file. On a malformed line ok() is false, error()
    // is "<name>:<line>: <what>" and there are no entries.
    static PoFile parse(const QString &text, const QString &name = QStringLiteral("<po>"));
    // The same for the bytes of a file, which must be valid UTF-8.
    static PoFile parseBytes(const QByteArray &bytes, const QString &name = QStringLiteral("<po>"));
    // Reads and parses a file.
    static PoFile read(const QString &path);

    bool ok() const { return m_error.isEmpty(); }
    QString error() const { return m_error; }
    // Every entry in file order, the header included.
    const QList<PoEntry> &entries() const { return m_entries; }
    // The header's fields ("Language", "Plural-Forms", ...); empty without one.
    QHash<QString, QString> header() const;
    // The header's nplurals: nothing when it has no usable Plural-Forms, -1
    // for a number too large to be one.
    std::optional<int> nplurals() const { return m_nplurals; }
    // The header's plural expression ("(n != 1)"); empty when it has none.
    QString pluralExpression() const { return m_pluralExpression; }

    // The "Key: value" lines of a header msgstr.
    static QHash<QString, QString> parseHeader(const QString &msgstr);
    static std::optional<int> parseNPlurals(const QString &pluralForms);
    static QString parsePluralExpression(const QString &pluralForms);

private:
    QList<PoEntry> m_entries;
    std::optional<int> m_nplurals;
    QString m_pluralExpression;
    QString m_error;
};

} // namespace malachi
