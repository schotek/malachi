// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/pofile.h"

#include <QFile>
#include <QStringDecoder>

namespace malachi {

namespace {

enum class Field { None, Ctxt, Id, IdPlural, Str, StrPlural };

// \n, \r, \v, \f, the file, group and record separators, NEL, and the
// Unicode line and paragraph separators; \r\n is one break.
bool isLineBreak(QChar c) {
    switch (c.unicode()) {
    case 0x0A: case 0x0D: case 0x0B: case 0x0C: case 0x1C: case 0x1D: case 0x1E:
    case 0x85: case 0x2028: case 0x2029:
        return true;
    default:
        return false;
    }
}

bool isOctal(QChar c) { return c >= u'0' && c <= u'7'; }

int hexValue(QChar c) {
    const char16_t u = c.unicode();
    if (u >= u'0' && u <= u'9') return u - u'0';
    if (u >= u'a' && u <= u'f') return u - u'a' + 10;
    if (u >= u'A' && u <= u'F') return u - u'A' + 10;
    return -1;
}

// One gettext string token: the part between the outer quotes, unescaped.
bool unquote(QStringView token, QString *out, QString *error) {
    if (token.size() < 2 || token.front() != u'"' || token.back() != u'"') {
        *error = QStringLiteral("expected a quoted string, got ") + token.toString();
        return false;
    }
    const QStringView body = token.mid(1, token.size() - 2);
    qsizetype i = 0;
    while (i < body.size()) {
        const QChar c = body[i];
        if (c != u'\\') {
            out->append(c);
            ++i;
            continue;
        }
        if (++i >= body.size()) {
            *error = QStringLiteral("trailing backslash");
            return false;
        }
        const QChar e = body[i];
        switch (e.unicode()) {
        case u'n': out->append(u'\n'); ++i; continue;
        case u't': out->append(u'\t'); ++i; continue;
        case u'r': out->append(u'\r'); ++i; continue;
        case u'"': out->append(u'"'); ++i; continue;
        case u'\\': out->append(u'\\'); ++i; continue;
        case u'a': out->append(u'\a'); ++i; continue;
        case u'b': out->append(u'\b'); ++i; continue;
        case u'f': out->append(u'\f'); ++i; continue;
        case u'v': out->append(u'\v'); ++i; continue;
        default: break;
        }
        if (isOctal(e)) {
            qsizetype j = i;
            int value = 0;
            while (j < body.size() && j < i + 3 && isOctal(body[j]))
                value = value * 8 + (body[j++].unicode() - u'0');
            out->append(QChar(value));
            i = j;
        } else if (e == u'x') {
            qsizetype j = i + 1;
            int value = 0;
            while (j < body.size() && j < i + 3 && hexValue(body[j]) >= 0)
                value = value * 16 + hexValue(body[j++]);
            if (j == i + 1) {
                *error = QStringLiteral("bad \\x escape");
                return false;
            }
            out->append(QChar(value));
            i = j;
        } else {
            *error = QStringLiteral("unknown escape \\") + e;
            return false;
        }
    }
    return true;
}

// A keyword line: `keyword`, white space, and a quoted string to the end.
struct Keyword {
    Field field = Field::None;
    QStringView index; // the digits of msgstr[N]
    QStringView token;
};

bool matchKeyword(QStringView line, Keyword *out) {
    static const struct {
        QLatin1StringView word;
        Field field;
    } words[] = {
        {QLatin1StringView("msgctxt"), Field::Ctxt},
        {QLatin1StringView("msgid_plural"), Field::IdPlural},
        {QLatin1StringView("msgid"), Field::Id},
        {QLatin1StringView("msgstr["), Field::StrPlural},
        {QLatin1StringView("msgstr"), Field::Str},
    };
    for (const auto &w : words) {
        if (!line.startsWith(w.word))
            continue;
        qsizetype i = w.word.size();
        Keyword k;
        k.field = w.field;
        if (w.field == Field::StrPlural) {
            const qsizetype start = i;
            while (i < line.size() && line[i] >= u'0' && line[i] <= u'9')
                ++i;
            if (i == start || i >= line.size() || line[i] != u']')
                continue;
            k.index = line.mid(start, i - start);
            ++i;
        }
        const qsizetype space = i;
        while (i < line.size() && line[i].isSpace())
            ++i;
        if (i == space)
            continue;
        k.token = line.mid(i);
        if (k.token.size() < 2 || k.token.front() != u'"' || k.token.back() != u'"')
            continue;
        *out = k;
        return true;
    }
    return false;
}

class Parser {
public:
    // False on a malformed line, with the reason in error().
    bool line(QStringView raw, int number) {
        m_line = number;
        QStringView line = raw.trimmed();
        if (line.isEmpty()) {
            close();
            return true;
        }
        bool obsolete = false;
        QString rewritten;
        if (line.startsWith(QLatin1StringView("#~"))) {
            obsolete = true;
            line = line.mid(2).trimmed();
            if (line.isEmpty())
                return true;
            // A comment on an obsolete entry: msgmerge writes the previous
            // msgid as "#~| msgid" and flags as "#~, fuzzy".
            if (QStringView(u"|,.:#").contains(line.front())) {
                rewritten = u'#' + line.toString();
                line = rewritten;
            }
        }
        if (line.startsWith(u'#')) {
            // PO files separate entries with blank lines; a comment after a
            // msgstr starts the next entry too.
            if (m_open && (m_field == Field::Str || m_field == Field::StrPlural))
                close();
            PoEntry &e = target();
            if (obsolete)
                e.obsolete = true;
            if (line.startsWith(QLatin1StringView("#,"))) {
                for (const QStringView part : line.mid(2).split(u',')) {
                    const QStringView flag = part.trimmed();
                    if (!flag.isEmpty())
                        e.flags.insert(flag.toString());
                }
            }
            return true;
        }
        Keyword k;
        if (matchKeyword(line, &k)) {
            // A new entry without a separating blank line.
            if ((k.field == Field::Ctxt && m_field != Field::None)
                || (k.field == Field::Id && (m_field == Field::Str || m_field == Field::StrPlural)))
                close();
            if (k.field == Field::Id && m_open && m_field == Field::Id)
                return fail(QStringLiteral("duplicate msgid in one entry"));
            int index = 0;
            if (k.field == Field::StrPlural) {
                bool ok = false;
                index = k.index.size() <= 9 ? k.index.toInt(&ok) : 0;
                if (!ok)
                    return fail(QStringLiteral("bad plural index ") + k.index.toString());
            }
            QString value, problem;
            if (!unquote(k.token, &value, &problem))
                return fail(problem);
            PoEntry &e = target();
            if (obsolete)
                e.obsolete = true;
            m_field = k.field;
            m_index = index;
            append(e, value);
            return true;
        }
        if (line.size() >= 2 && line.front() == u'"' && line.back() == u'"') {
            if (!m_open || m_field == Field::None)
                return fail(QStringLiteral("continuation string without a keyword"));
            QString value, problem;
            if (!unquote(line, &value, &problem))
                return fail(problem);
            if (obsolete)
                m_current.obsolete = true;
            append(m_current, value);
            return true;
        }
        return fail(QStringLiteral("cannot parse ") + raw.toString());
    }

    QList<PoEntry> finish() {
        close();
        return m_entries;
    }

    QString error() const { return m_error; }

private:
    bool fail(const QString &what) {
        m_error = QString::number(m_line) + QStringLiteral(": ") + what;
        return false;
    }

    PoEntry &target() {
        if (!m_open) {
            m_current = PoEntry();
            m_current.line = m_line;
            m_open = true;
        }
        return m_current;
    }

    void close() {
        if (m_open)
            m_entries.append(m_current);
        m_open = false;
        m_field = Field::None;
    }

    void append(PoEntry &e, const QString &value) {
        switch (m_field) {
        case Field::Ctxt:
            e.hasContext = true;
            e.msgctxt += value;
            break;
        case Field::Id:
            e.msgid += value;
            break;
        case Field::IdPlural:
            e.hasPlural = true;
            e.msgidPlural += value;
            break;
        case Field::Str:
            e.msgstr += value;
            break;
        case Field::StrPlural:
            e.msgstrPlural[m_index] += value;
            break;
        case Field::None:
            break;
        }
    }

    QList<PoEntry> m_entries;
    PoEntry m_current;
    bool m_open = false;
    Field m_field = Field::None; // which string the next continuation extends
    int m_index = 0;
    int m_line = 0;
    QString m_error;
};

} // namespace

QString PoEntry::key() const {
    return hasContext ? msgctxt + QChar(ContextSeparator) + msgid : msgid;
}

PoFile PoFile::parse(const QString &text, const QString &name) {
    PoFile file;
    Parser parser;
    int number = 0;
    qsizetype start = 0, i = 0;
    const QStringView view(text);
    auto feed = [&](QStringView line) {
        if (parser.line(line, ++number))
            return true;
        file.m_error = name + u':' + parser.error();
        return false;
    };
    while (i < view.size()) {
        const QChar c = view[i];
        if (!isLineBreak(c)) {
            ++i;
            continue;
        }
        if (!feed(view.mid(start, i - start)))
            return file;
        i += c == u'\r' && i + 1 < view.size() && view[i + 1] == u'\n' ? 2 : 1;
        start = i;
    }
    if (start < view.size() && !feed(view.mid(start)))
        return file;
    file.m_entries = parser.finish();
    for (const PoEntry &e : std::as_const(file.m_entries)) {
        if (e.isHeader()) {
            const QString forms = parseHeader(e.msgstr).value(QStringLiteral("Plural-Forms"));
            file.m_nplurals = parseNPlurals(forms);
            file.m_pluralExpression = parsePluralExpression(forms);
            break;
        }
    }
    return file;
}

PoFile PoFile::parseBytes(const QByteArray &bytes, const QString &name) {
    PoFile file;
    if (bytes.size() > MaxBytes) {
        file.m_error = name + QStringLiteral(": file too large");
        return file;
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = decoder(bytes);
    if (decoder.hasError()) {
        file.m_error = name + QStringLiteral(": not valid UTF-8");
        return file;
    }
    return parse(text, name);
}

PoFile PoFile::read(const QString &path) {
    PoFile failed;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        failed.m_error = path + QStringLiteral(": ") + file.errorString();
        return failed;
    }
    if (file.size() > MaxBytes) {
        failed.m_error = path + QStringLiteral(": file too large");
        return failed;
    }
    return parseBytes(file.read(MaxBytes + 1), path);
}

QHash<QString, QString> PoFile::header() const {
    for (const PoEntry &e : m_entries)
        if (e.isHeader())
            return parseHeader(e.msgstr);
    return {};
}

QHash<QString, QString> PoFile::parseHeader(const QString &msgstr) {
    QHash<QString, QString> result;
    for (const QStringView line : QStringView(msgstr).split(u'\n')) {
        const qsizetype colon = line.indexOf(u':');
        if (colon >= 0)
            result.insert(line.left(colon).trimmed().toString(), line.mid(colon + 1).trimmed().toString());
    }
    return result;
}

// The position after `word`, white space and '=', where `word` stands as a
// whole word ("plural" is not found inside "nplurals"); -1 without one.
static qsizetype findAssignment(QStringView text, QLatin1StringView word, qsizetype from = 0) {
    for (qsizetype at = text.indexOf(word, from); at >= 0; at = text.indexOf(word, at + 1)) {
        if (at > 0 && (text[at - 1].isLetterOrNumber() || text[at - 1] == u'_'))
            continue;
        qsizetype i = at + word.size();
        while (i < text.size() && text[i].isSpace())
            ++i;
        if (i < text.size() && text[i] == u'=')
            return i + 1;
    }
    return -1;
}

std::optional<int> PoFile::parseNPlurals(const QString &pluralForms) {
    const QStringView text(pluralForms);
    qsizetype i = findAssignment(text, QLatin1StringView("nplurals"));
    if (i < 0)
        return std::nullopt;
    while (i < text.size() && text[i].isSpace())
        ++i;
    const qsizetype start = i;
    while (i < text.size() && text[i] >= u'0' && text[i] <= u'9')
        ++i;
    if (i == start)
        return std::nullopt;
    // A number too large for int cannot be a count of forms.
    bool ok = false;
    const int n = i - start <= 9 ? text.mid(start, i - start).toInt(&ok) : 0;
    return ok ? n : -1;
}

QString PoFile::parsePluralExpression(const QString &pluralForms) {
    const QStringView text(pluralForms);
    const qsizetype start = findAssignment(text, QLatin1StringView("plural"));
    if (start < 0)
        return {};
    const qsizetype end = text.indexOf(u';', start);
    return text.mid(start, end < 0 ? -1 : end - start).trimmed().toString();
}

} // namespace malachi
