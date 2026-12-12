// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of windows/src/Malachi.Core/I18n/Catalogue.cs and L10n.cs; GTK:
// ui/internal/i18n (T, N, C) over gettext.
//
// One language's texts, keyed by the GTK msgids verbatim; an English lookup
// is the msgid itself, so English needs no file. The rules are the ones of
// the other clients: header, obsolete, fuzzy and untranslated entries are
// left out, a plural entry counts only with every form, a context entry is
// keyed msgctxt + U+0004 + msgid, and a translation whose printf directives
// differ from its msgid's is dropped (the English msgid shows instead), so a
// broken .po can never make a sentence lose or garble an argument. One
// difference: the plural form is picked by the header's own Plural-Forms
// expression (PluralExpression), not by a table of languages.
//
// A catalog is a value: cheap to copy, never changed after it is made, and
// safe to read from any thread.
#pragma once

#include "core/pluralexpression.h"
#include "core/pofile.h"

#include <QHash>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace malachi {

class Catalog {
public:
    // The most plural forms a header may declare.
    static constexpr int MaxPlurals = 8;

    // English: every lookup falls back to the msgid.
    Catalog() = default;

    // The catalog of a translation. On a header whose Plural-Forms cannot
    // be used, duplicate entries or a plural entry with a context, the
    // result is English and *error says why.
    static Catalog fromPo(const QString &language, const PoFile &po, const QString &name = QStringLiteral("<po>"),
                          QString *error = nullptr);

    // Loads the first of `languages` that has a usable <lang>.po in
    // `directory`; English, which needs no file, ends the search. What could
    // not be used is appended to *problems.
    static Catalog load(const QString &directory, const QStringList &languages, QStringList *problems = nullptr);

    // The languages with a <lang>.po in `directory`, sorted.
    static QStringList availableLanguages(const QString &directory);

    // The available languages in the order the preferences ask for them:
    // for each preference its exact match, then its bare language ("cs" for
    // "cs-CZ"), then other regions of it ("pt_BR" for "pt"). English is
    // always available and closes the list, so a user who prefers English,
    // or a language nobody translated, never gets another translation.
    static QStringList preferredLocalizations(const QStringList &available, const QStringList &preferences);

    // The languages the environment asks for, most preferred first, as
    // gettext reads it: LANGUAGE (a colon-separated list, ignored in the C
    // locale), then the first set of LC_ALL, LC_MESSAGES and LANG
    // ("cs_CZ.UTF-8" is "cs-CZ"). Empty when it names none.
    static QStringList environmentLanguages(const QProcessEnvironment &environment);

    // Where the catalogs are: the first of `overrideDirectory` (when not
    // empty), <applicationDirectory>/../share/malachi-omarchy/<installedName>
    // and `sourceDirectory` (the repository's po/ of a development build,
    // when not empty) that has any <lang>.po; empty when none has. The
    // shared catalogs are installed as "locale", this client's own
    // (omarchy/po) as "omarchy-locale".
    static QString localeDirectory(const QString &overrideDirectory, const QString &applicationDirectory,
                                   const QString &sourceDirectory,
                                   const QString &installedName = QStringLiteral("locale"));

    // "cs" for "cs", "cs-CZ", "cs_CZ" and "CS".
    static QString baseLanguage(const QString &language);

    QString language() const { return m_language; }
    bool isEmpty() const { return m_strings.isEmpty() && m_plurals.isEmpty(); }
    // The keys whose translations were dropped because their printf
    // directives differ from the msgid's.
    QStringList rejected() const { return m_rejected; }

    // The raw value of a key; a null string when there is none.
    QString lookup(const QString &key) const { return m_strings.value(key); }
    // The plural forms of a singular msgid in msgstr[i] order; empty when
    // there are none.
    QStringList pluralForms(const QString &singular) const { return m_plurals.value(singular); }
    // The index of the plural form for n: msgstr[i].
    int pluralIndex(qint64 n) const;

    // gettext: the translation of msgid, or msgid.
    QString t(const QString &msgid) const;
    // The same, formatted with the arguments (fmt.Sprintf(T(...), args...)).
    QString t(const QString &msgid, const QVariantList &args) const;
    // pgettext: the translation of msgid in a context, or msgid.
    QString c(const QString &context, const QString &msgid) const;
    // ngettext, formatted with n: the plural form for n. Without an entry
    // the English rule applies to the msgids: singular for 1 and -1.
    QString n(const QString &singular, const QString &plural, qint64 n) const;
    // The same formatted with `args` instead of n alone, for a msgid with
    // several directives ("%d unread of %d"); n only picks the form.
    QString n(const QString &singular, const QString &plural, qint64 n, const QVariantList &args) const;
    // The plural form for n, unformatted.
    QString nPattern(const QString &singular, const QString &plural, qint64 n) const;

    static QString contextKey(const QString &context, const QString &msgid);

    // This catalog with the entries of `other` it does not have: a key in
    // both keeps this catalog's text. The texts only this client has live
    // in a catalog of their own (omarchy/po), so that po/ stays the GTK
    // sources' template; the shared catalog is this one and wins. Plural
    // entries of `other` count only when it has as many forms, since this
    // catalog's expression picks them.
    Catalog withFallback(const Catalog &other) const;

private:
    QString m_language = QStringLiteral("en");
    QHash<QString, QString> m_strings;
    QHash<QString, QStringList> m_plurals; // singular msgid -> forms
    int m_nplurals = 2;
    PluralExpression m_expression = PluralExpression::germanic();
    QStringList m_rejected;
};

} // namespace malachi
