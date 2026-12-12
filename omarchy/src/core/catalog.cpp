// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/catalog.h"

#include "core/gettextformat.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace malachi {

namespace {

QString normalize(const QString &tag) {
    return tag.trimmed().replace(u'_', u'-').toLower();
}

void addAll(QStringList *list, const QStringList &items) {
    for (const QString &item : items)
        if (!list->contains(item))
            list->append(item);
}

// A language tag as a file name is made of: letters, digits, '-' and '_'.
bool isTag(const QString &tag) {
    if (tag.isEmpty() || tag.size() > 35)
        return false;
    for (const QChar c : tag)
        if (!(c.unicode() < 128 && (c.isLetterOrNumber() || c == u'-' || c == u'_')))
            return false;
    return true;
}

// "cs_CZ.UTF-8@euro" is "cs-CZ"; nothing for C, POSIX and what is no tag.
QString localeTag(QString value) {
    value = value.trimmed();
    for (const QChar cut : {u'.', u'@'})
        if (const qsizetype at = value.indexOf(cut); at >= 0)
            value.truncate(at);
    if (value.isEmpty() || value == QLatin1StringView("C") || value == QLatin1StringView("POSIX") || !isTag(value))
        return {};
    return value.replace(u'_', u'-');
}

// A printf entry: flagged c-format, or not flagged no-c-format and with a
// directive in its msgids. Other strings are never formatted, so a
// translation may use '%' freely there ("100 %").
bool checksDirectives(const PoEntry &e) {
    return e.flags.contains(QStringLiteral("c-format"))
        || (e.isPrintfFormat()
            && (!GettextFormat::directives(e.msgid).isEmpty()
                || (e.hasPlural && !GettextFormat::directives(e.msgidPlural).isEmpty())));
}

// Whether the plural form `index` is used for one n only.
bool singleValue(const PluralExpression &expression, int nplurals, int index) {
    int count = 0;
    for (quint64 n = 0; n <= 1000 && count < 2; ++n) {
        const quint64 i = expression.evaluate(n);
        if (int(i < quint64(nplurals) ? i : 0) == index)
            ++count;
    }
    return count == 1;
}

// Every plural form consumes what one of the msgids consumes. As msgfmt -c
// allows, a form used for a single n ("jeden soubor" for 1 in Czech) may
// leave out the count when the count is all the msgids consume.
bool formsMatch(const PoEntry &e, const QStringList &forms, const PluralExpression &expression, int nplurals) {
    const QStringList one{QStringLiteral("1:d")};
    const bool countOnly = GettextFormat::directives(e.msgidPlural) == one && GettextFormat::directives(e.msgid) == one;
    for (int i = 0; i < forms.size(); ++i) {
        if (GettextFormat::sameDirectives(forms[i], e.msgid) || GettextFormat::sameDirectives(forms[i], e.msgidPlural))
            continue;
        if (countOnly && GettextFormat::directives(forms[i]).isEmpty() && singleValue(expression, nplurals, i))
            continue;
        return false;
    }
    return true;
}

} // namespace

Catalog Catalog::fromPo(const QString &language, const PoFile &po, const QString &name, QString *error) {
    auto fail = [&](const QString &what) {
        if (error)
            *error = name + QStringLiteral(": ") + what;
        return Catalog();
    };
    if (!po.ok())
        return fail(po.error());

    Catalog catalog;
    catalog.m_language = language;
    if (const auto nplurals = po.nplurals()) {
        if (*nplurals < 1 || *nplurals > MaxPlurals)
            return fail(QStringLiteral("header says nplurals=%1, which no language has").arg(*nplurals));
        const auto expression = PluralExpression::parse(po.pluralExpression());
        if (!expression)
            return fail(QStringLiteral("the header's plural expression cannot be read"));
        catalog.m_nplurals = *nplurals;
        catalog.m_expression = *expression;
    }

    QSet<QString> seen, seenPlurals;
    for (const PoEntry &e : po.entries()) {
        if (e.isHeader() || e.obsolete || e.fuzzy())
            continue;
        if (!e.hasPlural) {
            if (e.msgstr.isEmpty())
                continue;
            const QString key = e.key();
            if (seen.contains(key))
                return fail(QStringLiteral("duplicate entry '%1' (line %2)").arg(key).arg(e.line));
            seen.insert(key);
            if (checksDirectives(e) && !GettextFormat::sameDirectives(e.msgid, e.msgstr)) {
                catalog.m_rejected << key;
                continue;
            }
            catalog.m_strings.insert(key, e.msgstr);
            continue;
        }
        if (e.hasContext)
            return fail(QStringLiteral("plural entries with msgctxt are not supported ('%1', line %2)")
                            .arg(e.msgid).arg(e.line));
        QStringList forms;
        bool complete = e.msgstrPlural.size() == catalog.m_nplurals;
        for (int i = 0; complete && i < catalog.m_nplurals; ++i) {
            const QString form = e.msgstrPlural.value(i);
            complete = !form.isEmpty();
            forms << form;
        }
        // Partially translated: msgfmt would reject it; fall back.
        if (!complete)
            continue;
        if (seenPlurals.contains(e.msgid))
            return fail(QStringLiteral("duplicate plural entry '%1' (line %2)").arg(e.msgid).arg(e.line));
        seenPlurals.insert(e.msgid);
        if (checksDirectives(e) && !formsMatch(e, forms, catalog.m_expression, catalog.m_nplurals)) {
            catalog.m_rejected << e.msgid;
            continue;
        }
        catalog.m_plurals.insert(e.msgid, forms);
    }
    return catalog;
}

Catalog Catalog::load(const QString &directory, const QStringList &languages, QStringList *problems) {
    for (const QString &language : languages) {
        if (!isTag(language))
            continue;
        const QString path = QDir(directory).filePath(language + QStringLiteral(".po"));
        if (QFileInfo(path).isFile()) {
            QString error;
            const Catalog catalog = fromPo(language, PoFile::read(path), path, &error);
            if (error.isEmpty())
                return catalog;
            if (problems)
                problems->append(error);
        }
        if (baseLanguage(language) == QLatin1StringView("en"))
            return {};
    }
    return {};
}

QStringList Catalog::availableLanguages(const QString &directory) {
    QStringList languages;
    const QStringList files = QDir(directory).entryList({QStringLiteral("*.po")}, QDir::Files, QDir::Name);
    for (const QString &file : files) {
        const QString language = file.chopped(3);
        if (isTag(language))
            languages << language;
    }
    languages.sort();
    return languages;
}

QString Catalog::localeDirectory(const QString &overrideDirectory, const QString &applicationDirectory,
                                 const QString &sourceDirectory, const QString &installedName) {
    QStringList candidates;
    if (!overrideDirectory.isEmpty())
        candidates << overrideDirectory;
    if (!applicationDirectory.isEmpty())
        candidates << QDir::cleanPath(applicationDirectory + QStringLiteral("/../share/malachi-omarchy/") + installedName);
    if (!sourceDirectory.isEmpty())
        candidates << sourceDirectory;
    for (const QString &candidate : std::as_const(candidates))
        if (!availableLanguages(candidate).isEmpty())
            return candidate;
    return {};
}

QStringList Catalog::preferredLocalizations(const QStringList &available, const QStringList &preferences) {
    QStringList candidates;
    for (const QString &a : available)
        if (!a.isEmpty() && !candidates.contains(a))
            candidates << a;
    QString english = QStringLiteral("en");
    for (const QString &c : std::as_const(candidates))
        if (normalize(c) == QLatin1StringView("en")) {
            english = c;
            break;
        }
    if (!candidates.contains(english))
        candidates << english;

    QStringList result;
    for (const QString &preference : preferences) {
        const QString wanted = normalize(preference);
        if (wanted.isEmpty())
            continue;
        const QString language = baseLanguage(wanted);
        QStringList exact, bare, regions;
        for (const QString &c : std::as_const(candidates)) {
            if (normalize(c) == wanted)
                exact << c;
            if (normalize(c) == language)
                bare << c;
            if (baseLanguage(c) == language)
                regions << c;
        }
        addAll(&result, exact);
        addAll(&result, bare);
        addAll(&result, regions);
    }
    addAll(&result, {english});
    return result;
}

QStringList Catalog::environmentLanguages(const QProcessEnvironment &environment) {
    QString locale;
    for (const char *name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        locale = environment.value(QLatin1StringView(name));
        if (!locale.isEmpty())
            break;
    }
    const QString tag = localeTag(locale);
    QStringList languages;
    // As gettext: LANGUAGE counts only outside the C locale.
    if (!tag.isEmpty()) {
        for (const QString &part : environment.value(QStringLiteral("LANGUAGE")).split(u':', Qt::SkipEmptyParts)) {
            const QString language = localeTag(part);
            if (!language.isEmpty() && !languages.contains(language))
                languages << language;
        }
        if (!languages.contains(tag))
            languages << tag;
    }
    return languages;
}

QString Catalog::baseLanguage(const QString &language) {
    qsizetype cut = language.size();
    for (qsizetype i = 0; i < language.size(); ++i)
        if (language[i] == u'-' || language[i] == u'_') {
            cut = i;
            break;
        }
    return language.left(cut).toLower();
}

int Catalog::pluralIndex(qint64 n) const {
    // abs(n) without the overflow of the smallest value.
    const quint64 m = n < 0 ? quint64(-(n + 1)) + 1 : quint64(n);
    const quint64 index = m_expression.evaluate(m);
    // As gettext: an index the header does not have is the first form.
    return index < quint64(m_nplurals) ? int(index) : 0;
}

QString Catalog::t(const QString &msgid) const {
    const auto it = m_strings.constFind(msgid);
    return it == m_strings.constEnd() ? msgid : *it;
}

QString Catalog::t(const QString &msgid, const QVariantList &args) const {
    return GettextFormat::format(t(msgid), args);
}

QString Catalog::c(const QString &context, const QString &msgid) const {
    const auto it = m_strings.constFind(contextKey(context, msgid));
    return it == m_strings.constEnd() ? msgid : *it;
}

QString Catalog::nPattern(const QString &singular, const QString &plural, qint64 n) const {
    const auto it = m_plurals.constFind(singular);
    if (it != m_plurals.constEnd()) {
        const int index = pluralIndex(n);
        if (index < it->size())
            return it->at(index);
    }
    return n == 1 || n == -1 ? singular : plural;
}

QString Catalog::n(const QString &singular, const QString &plural, qint64 n) const {
    return GettextFormat::format(nPattern(singular, plural, n), {QVariant(n)});
}

QString Catalog::n(const QString &singular, const QString &plural, qint64 n, const QVariantList &args) const {
    return GettextFormat::format(nPattern(singular, plural, n), args);
}

QString Catalog::contextKey(const QString &context, const QString &msgid) {
    return context + QChar(PoEntry::ContextSeparator) + msgid;
}

Catalog Catalog::withFallback(const Catalog &other) const {
    Catalog merged = *this;
    for (auto it = other.m_strings.cbegin(); it != other.m_strings.cend(); ++it)
        if (!merged.m_strings.contains(it.key()))
            merged.m_strings.insert(it.key(), it.value());
    if (other.m_nplurals == m_nplurals)
        for (auto it = other.m_plurals.cbegin(); it != other.m_plurals.cend(); ++it)
            if (!merged.m_plurals.contains(it.key()))
                merged.m_plurals.insert(it.key(), it.value());
    for (const QString &key : other.m_rejected)
        if (!merged.m_rejected.contains(key))
            merged.m_rejected << key;
    return merged;
}

} // namespace malachi
