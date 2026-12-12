// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/translator.h"

#include "core/gettextformat.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

Translator::Translator(const QString &languageFile, const QString &localeDirectory,
                       const QProcessEnvironment &environment, const QString &ownLocaleDirectory, QObject *parent)
    : QTranslator(parent),
      m_languageFile(languageFile.isEmpty() ? QDir::homePath() + "/.config/omarchy/language" : languageFile),
      m_localeDirectory(localeDirectory.isEmpty() ? defaultLocaleDirectory(environment) : localeDirectory),
      m_environment(environment),
      m_ownLocaleDirectory(ownLocaleDirectory.isEmpty() ? defaultOwnLocaleDirectory(environment) : ownLocaleDirectory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Translator::reload);
    reload();
}

// Unregistered before the catalog and its lock go, since a worker thread can
// still be translating through QCoreApplication while the app shuts down;
// one outliving the application (a test's) has nothing to unregister from.
Translator::~Translator() {
    if (QCoreApplication::instance())
        QCoreApplication::removeTranslator(this);
}

QString Translator::language() const {
    QReadLocker locker(&m_lock);
    return m_catalog.language();
}

malachi::Catalog Translator::catalog() const {
    QReadLocker locker(&m_lock);
    return m_catalog;
}

bool Translator::isEmpty() const {
    QReadLocker locker(&m_lock);
    return m_catalog.isEmpty();
}

// qsTr(text) is gettext and qsTr(text, context) is pgettext. A null string
// tells Qt there is no translation, so it shows the English msgid.
QString Translator::translate(const char *, const char *sourceText, const char *disambiguation, int) const {
    const QString msgid = QString::fromUtf8(sourceText);
    QReadLocker locker(&m_lock);
    if (disambiguation && *disambiguation)
        return m_catalog.lookup(malachi::Catalog::contextKey(QString::fromUtf8(disambiguation), msgid));
    return m_catalog.lookup(msgid);
}

QString Translator::t(const QString &msgid) const {
    return catalog().t(msgid);
}

QString Translator::c(const QString &context, const QString &msgid) const {
    return catalog().c(context, msgid);
}

QString Translator::n(const QString &singular, const QString &plural, qlonglong n, const QVariantList &args) const {
    const malachi::Catalog catalog = this->catalog();
    return args.isEmpty() ? catalog.n(singular, plural, n) : catalog.n(singular, plural, n, args);
}

QString Translator::format(const QString &pattern, const QVariantList &args) const {
    return malachi::GettextFormat::format(pattern, args);
}

// GTK marks the mnemonic with one underscore and writes a real one as two.
QString Translator::plain(const QString &label) {
    QString out;
    out.reserve(label.size());
    for (qsizetype i = 0; i < label.size(); ++i) {
        if (label[i] == u'_') {
            if (i + 1 < label.size() && label[i + 1] == u'_')
                out += label[++i];
            continue;
        }
        out += label[i];
    }
    return out;
}

// One registry code on the first line ("cs", "pt-BR"); anything else, or no
// file, is no choice.
QString Translator::readLanguage(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QString code = QString::fromUtf8(file.readLine(64)).trimmed();
    static const QRegularExpression valid("^[a-z]{2,3}(-[A-Za-z]{2})?$");
    return valid.match(code).hasMatch() ? code : QString();
}

// The locale Omarchy formats this language with, from its registry, so the
// app's numbers and dates match the desktop's; without Omarchy, Qt's own
// locale for the code.
QLocale Translator::formatLocale(const QString &language) {
    const QString code = QString(language).replace(u'_', u'-');
    QFile registry(qEnvironmentVariable("OMARCHY_PATH") + "/default/i18n/locales.json");
    if (registry.open(QIODevice::ReadOnly)) {
        const QString name = QJsonDocument::fromJson(registry.readAll()).object()
                                 .value(code).toObject().value("formatLocale").toString();
        if (!name.isEmpty())
            return QLocale(name);
    }
    return QLocale(code);
}

QString Translator::defaultLocaleDirectory(const QProcessEnvironment &environment) {
#ifdef MALACHI_OMARCHY_SOURCE_PO_DIR
    const QString source = QStringLiteral(MALACHI_OMARCHY_SOURCE_PO_DIR);
#else
    const QString source;
#endif
    const QString application = QCoreApplication::instance() ? QCoreApplication::applicationDirPath() : QString();
    return malachi::Catalog::localeDirectory(environment.value(LocaleDirEnv), application, source);
}

QString Translator::defaultOwnLocaleDirectory(const QProcessEnvironment &environment) {
#ifdef MALACHI_OMARCHY_SOURCE_OWN_PO_DIR
    const QString source = QStringLiteral(MALACHI_OMARCHY_SOURCE_OWN_PO_DIR);
#else
    const QString source;
#endif
    const QString application = QCoreApplication::instance() ? QCoreApplication::applicationDirPath() : QString();
    return malachi::Catalog::localeDirectory(environment.value(OwnLocaleDirEnv), application, source,
                                             QStringLiteral("omarchy-locale"));
}

// The override, else Omarchy's pick, else the environment's languages.
QStringList Translator::preferences() const {
    const QString forced = m_environment.value(LanguageEnv).trimmed();
    if (!forced.isEmpty())
        return {forced};
    const QString picked = readLanguage(m_languageFile);
    if (!picked.isEmpty())
        return {picked};
    return malachi::Catalog::environmentLanguages(m_environment);
}

void Translator::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // omarchy-language replaces the file, which drops it from the watch, and a
    // first pick creates it, and maybe its directory; watch the nearest
    // existing directory too and re-arm every time.
    QString directory = QFileInfo(m_languageFile).absolutePath();
    while (!QFileInfo::exists(directory) && directory != "/")
        directory = QFileInfo(directory).absolutePath();
    m_watcher.addPath(directory);
    if (QFileInfo::exists(m_languageFile))
        m_watcher.addPath(m_languageFile);

    // The catalogs do not change while the app runs, so only other
    // preferences need a reload.
    const QStringList preferences = this->preferences();
    if (m_loaded && preferences == m_preferences)
        return;

    QStringList problems;
    malachi::Catalog catalog = m_localeDirectory.isEmpty() ? malachi::Catalog()
        : malachi::Catalog::load(m_localeDirectory,
                                 malachi::Catalog::preferredLocalizations(
                                     malachi::Catalog::availableLanguages(m_localeDirectory), preferences),
                                 &problems);
    // This client's own texts in the language the shared catalog settled
    // on, never in another: a window half in one language and half in the
    // next would be worse than English. The shared texts win.
    if (!catalog.isEmpty() && !m_ownLocaleDirectory.isEmpty())
        catalog = catalog.withFallback(malachi::Catalog::load(m_ownLocaleDirectory, {catalog.language()}, &problems));
    for (const QString &problem : std::as_const(problems))
        qWarning("catalog not loaded: %s", qPrintable(problem));
    if (!catalog.rejected().isEmpty())
        qWarning("catalog %s: %lld translations dropped, their printf directives differ from the msgid",
                 qPrintable(catalog.language()), qlonglong(catalog.rejected().size()));
    {
        QWriteLocker locker(&m_lock);
        m_catalog = catalog;
    }
    m_preferences = preferences;
    m_loaded = true;

    // Dates, numbers, and Qt's own day and month names follow the language
    // too, and right-to-left languages mirror the window. English that was
    // asked for with a region ("en-GB") keeps its region's formats.
    const QString wanted = preferences.value(0);
    const bool same = malachi::Catalog::baseLanguage(wanted) == malachi::Catalog::baseLanguage(catalog.language());
    const QLocale locale = formatLocale(same && !wanted.isEmpty() ? wanted : catalog.language());
    QLocale::setDefault(locale);
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        QGuiApplication::setLayoutDirection(locale.textDirection());
    emit changed();
}
