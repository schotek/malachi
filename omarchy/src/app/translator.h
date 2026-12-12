// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Following the Omarchy language file comes from the Omarchy app template
// (MIT, Copyright (c) David Heinemeier Hansson; see README.md).
#pragma once

#include "core/catalog.h"

#include <QFileSystemWatcher>
#include <QLocale>
#include <QProcessEnvironment>
#include <QReadWriteLock>
#include <QTimer>
#include <QTranslator>
#include <QVariantList>

// The window's texts, from the gettext catalogs every client shares (po/ of
// the repository, installed as <lang>.po files), and for the texts only this
// client has, from its own catalogs (omarchy/po, installed beside them as
// omarchy-locale/<lang>.po). Both are read for the same language and looked
// up as one; on a msgid in both the shared one wins. Keys are the msgids:
//
//   qsTr("Reply")              gettext            malachi::Catalog::t
//   qsTr("Inbox", "folder")    pgettext, context  malachi::Catalog::c
//   translator.n("%d message", "%d messages", n)  ngettext, formatted
//   translator.format(qsTr("Up to date · %s"), [time])
//
// qsTr() bindings are re-evaluated when the language changes; a binding that
// calls translator.n() or translator.format() reads translator.language to
// follow it too. A text no other client has is a msgid of omarchy/po/omarchy.pot
// and goes through the same calls.
//
// The language is the one picked under Omarchy's Setup > Region > Language
// (~/.config/omarchy/language), followed live; without that file, the
// environment's (LANGUAGE, LC_ALL, LC_MESSAGES, LANG).
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)

public:
    // Overrides the language, for tests and screenshots ("cs", "pt-BR").
    static constexpr char LanguageEnv[] = "MALACHI_OMARCHY_LANGUAGE";
    // A directory of <lang>.po files to use instead of the installed ones.
    static constexpr char LocaleDirEnv[] = "MALACHI_OMARCHY_LOCALE_DIR";
    // The same for this client's own catalogs (omarchy/po).
    static constexpr char OwnLocaleDirEnv[] = "MALACHI_OMARCHY_OWN_LOCALE_DIR";

    // Tests pass their own language file, catalog directories and
    // environment; the defaults are Omarchy's file, defaultLocaleDirectory(),
    // the process's environment and defaultOwnLocaleDirectory().
    explicit Translator(const QString &languageFile = {}, const QString &localeDirectory = {},
                        const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment(),
                        const QString &ownLocaleDirectory = {}, QObject *parent = nullptr);
    ~Translator() override;

    // The language of the catalog in use ("cs", "pt_BR"); "en" without one.
    QString language() const;
    malachi::Catalog catalog() const;

    bool isEmpty() const override;
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    Q_INVOKABLE QString t(const QString &msgid) const;
    Q_INVOKABLE QString c(const QString &context, const QString &msgid) const;
    // The plural form for n formatted with `args`, or with n alone when
    // there are none.
    Q_INVOKABLE QString n(const QString &singular, const QString &plural, qlonglong n,
                          const QVariantList &args = {}) const;
    // Formats a msgid's printf pattern ("%s", "%d") with the arguments.
    Q_INVOKABLE QString format(const QString &pattern, const QVariantList &args) const;
    // A GTK label without its mnemonic mark: "_Quit" is "Quit".
    Q_INVOKABLE static QString plain(const QString &label);

    // The Omarchy language code on the first line of the file; empty when
    // there is no file or it holds something else.
    static QString readLanguage(const QString &path);
    static QLocale formatLocale(const QString &language);
    // $MALACHI_OMARCHY_LOCALE_DIR, then share/malachi-omarchy/locale beside
    // the binary's directory, then the repository's po/ of a development
    // build: the first that has a catalog.
    static QString defaultLocaleDirectory(const QProcessEnvironment &environment);
    // $MALACHI_OMARCHY_OWN_LOCALE_DIR, then share/malachi-omarchy/omarchy-locale
    // beside the binary's directory, then the repository's omarchy/po of a
    // development build: the first that has a catalog.
    static QString defaultOwnLocaleDirectory(const QProcessEnvironment &environment);

signals:
    void changed();

private:
    void reload();
    QStringList preferences() const;

    QString m_languageFile;
    QString m_localeDirectory;
    QProcessEnvironment m_environment;
    QString m_ownLocaleDirectory;

    // translate() also runs on worker threads, while a language switch
    // replaces the catalog on the GUI thread.
    mutable QReadWriteLock m_lock;
    malachi::Catalog m_catalog;
    QStringList m_preferences;
    bool m_loaded = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
