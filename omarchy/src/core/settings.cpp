// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/settings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <limits>
#include <utility>

namespace malachi {

namespace {

// String: any text of one line (a gschema "s"), MaxListEntryBytes at
// most.
enum class Kind { Bool, Int, Choice, List, String };

struct Spec {
    const char *key;
    Kind kind;
    QVariant fallback;
    int min;
    int max;
    QStringList choices;
    void (Settings::*notify)();
    // The schema gives the key a range (the window's size has none: its
    // bounds are this store's own).
    bool schemaRange = false;
    // A key of this client alone, not of the gschema.
    bool omarchyOnly = false;
};

const QList<Spec> &specs() {
    static const QList<Spec> all = {
        {Settings::KeyGroupByConversation, Kind::Bool, false, 0, 0, {}, &Settings::groupByConversationChanged},
        {Settings::KeySearchScope,
         Kind::Choice,
         QString::fromLatin1(Settings::SearchFolder),
         0,
         0,
         {QString::fromLatin1(Settings::SearchFolder), QString::fromLatin1(Settings::SearchAccount),
          QString::fromLatin1(Settings::SearchAll)},
         &Settings::searchScopeChanged},
        {Settings::KeyConfirmDelete, Kind::Bool, true, 0, 0, {}, &Settings::confirmDeleteChanged},
        {Settings::KeyUnifiedInbox, Kind::Bool, true, 0, 0, {}, &Settings::unifiedInboxChanged},
        {Settings::KeyShowAvatars, Kind::Bool, true, 0, 0, {}, &Settings::showAvatarsChanged},
        {Settings::KeyShowPreviewLine, Kind::Bool, true, 0, 0, {}, &Settings::showPreviewLineChanged},
        {Settings::KeyMarkReadDelay, Kind::Int, 2, 0, Settings::MarkReadDelayMax, {}, &Settings::markReadDelayChanged,
         true},
        {Settings::KeyCollapsedAccounts, Kind::List, QStringList(), 0, 0, {}, &Settings::collapsedAccountsChanged},
        {Settings::KeyCollapsedFolders, Kind::List, QStringList(), 0, 0, {}, &Settings::collapsedFoldersChanged},
        {Settings::KeyFavouriteFolders, Kind::List, QStringList(), 0, 0, {}, &Settings::favouriteFoldersChanged},
        {Settings::KeyDesktopNotifications, Kind::Bool, true, 0, 0, {}, &Settings::desktopNotificationsChanged},
        {Settings::KeyNotificationSound, Kind::Bool, false, 0, 0, {}, &Settings::notificationSoundChanged},
        {Settings::KeyRunInBackground, Kind::Bool, false, 0, 0, {}, &Settings::runInBackgroundChanged},
        {Settings::KeyMessageListDensity,
         Kind::Choice,
         QString::fromLatin1(Settings::DensityComfortable),
         0,
         0,
         {QString::fromLatin1(Settings::DensityComfortable), QString::fromLatin1(Settings::DensityCompact)},
         &Settings::messageListDensityChanged},
        {Settings::KeyContactsSuggestScope,
         Kind::Choice,
         QString::fromLatin1(Settings::SuggestAccount),
         0,
         0,
         {QString::fromLatin1(Settings::SuggestAccount), QString::fromLatin1(Settings::SuggestAll)},
         &Settings::contactsSuggestScopeChanged},
        {Settings::KeyWindowWidth, Kind::Int, 1200, Settings::WindowSizeMin, Settings::WindowSizeMax, {},
         &Settings::windowWidthChanged},
        {Settings::KeyWindowHeight, Kind::Int, 760, Settings::WindowSizeMin, Settings::WindowSizeMax, {},
         &Settings::windowHeightChanged},
        {Settings::KeyConversationChatLayout, Kind::Bool, false, 0, 0, {}, &Settings::conversationChatLayoutChanged},
        {Settings::KeyBoardChatLayout, Kind::Bool, false, 0, 0, {}, &Settings::boardChatLayoutChanged, false, true},
        {Settings::KeyConversationChatHtml, Kind::Bool, false, 0, 0, {}, &Settings::conversationChatHtmlChanged},
        {Settings::KeyConversationChatTruncateMine, Kind::Bool, false, 0, 0, {},
         &Settings::conversationChatTruncateMineChanged},
        {Settings::KeyConversationChatTruncateOthers, Kind::Bool, false, 0, 0, {},
         &Settings::conversationChatTruncateOthersChanged},
        {Settings::KeyMessageWindowWidth, Kind::Int, 1000, Settings::MessageWindowMinWidth, Settings::WindowSizeMax,
         {}, &Settings::messageWindowWidthChanged},
        {Settings::KeyMessageWindowHeight, Kind::Int, 780, Settings::MessageWindowMinHeight, Settings::WindowSizeMax,
         {}, &Settings::messageWindowHeightChanged},
        {Settings::KeyCalendarView,
         Kind::Choice,
         QString::fromLatin1(Settings::CalendarWeek),
         0,
         0,
         {QString::fromLatin1(Settings::CalendarDay), QString::fromLatin1(Settings::CalendarWeek),
          QString::fromLatin1(Settings::CalendarMonth), QString::fromLatin1(Settings::CalendarAgenda)},
         &Settings::calendarViewChanged},
        {Settings::KeyAccountServicesDismissed, Kind::List, QStringList(), 0, 0, {},
         &Settings::accountServicesDismissedChanged},
        {Settings::KeyBoardDefaultStyle,
         Kind::Choice,
         QString::fromLatin1(Settings::BoardLast),
         0,
         0,
         {QString::fromLatin1(Settings::BoardLast), QString::fromLatin1(Settings::BoardList),
          QString::fromLatin1(Settings::BoardColumns), QString::fromLatin1(Settings::BoardToday)},
         &Settings::boardDefaultStyleChanged},
        {Settings::KeyBoardLastStyle,
         Kind::Choice,
         QString::fromLatin1(Settings::BoardList),
         0,
         0,
         {QString::fromLatin1(Settings::BoardList), QString::fromLatin1(Settings::BoardColumns),
          QString::fromLatin1(Settings::BoardToday)},
         &Settings::boardLastStyleChanged},
        {Settings::KeyBoardAccountFilter, Kind::String, QString(), 0, 0, {}, &Settings::boardAccountFilterChanged},
        {Settings::KeyBoardStartMode,
         Kind::Choice,
         QString::fromLatin1(Settings::StartMail),
         0,
         0,
         {QString::fromLatin1(Settings::StartMail), QString::fromLatin1(Settings::StartBoard),
          QString::fromLatin1(Settings::StartLast), QString::fromLatin1(Settings::StartCalendar)},
         &Settings::boardStartModeChanged},
        {Settings::KeyBoardLastMode, Kind::String, QString::fromLatin1(Settings::StartMail), 0, 0, {},
         &Settings::boardLastModeChanged},
        {Settings::KeyAssistantMenu, Kind::Bool, true, 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyAssistantTarget,
         Kind::Choice,
         QString::fromLatin1(Settings::AssistantApp),
         0,
         0,
         {QString::fromLatin1(Settings::AssistantDesktop), QString::fromLatin1(Settings::AssistantCode),
          QString::fromLatin1(Settings::AssistantApp)},
         &Settings::assistantChanged},
        {Settings::KeyAssistantModel,
         Kind::Choice,
         QString::fromLatin1(Settings::ModelSonnet),
         0,
         0,
         {QString::fromLatin1(Settings::ModelSonnet), QString::fromLatin1(Settings::ModelHaiku),
          QString::fromLatin1(Settings::ModelOpus)},
         &Settings::assistantChanged},
        {Settings::KeyAssistantClaudePath, Kind::String, QString(), 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyAssistantConsent, Kind::Bool, false, 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyAssistantProvider, Kind::String, QStringLiteral("claude"), 0, 0, {},
         &Settings::assistantChanged},
        {Settings::KeyBoardTriageConsent, Kind::Bool, false, 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyBoardTriageModel,
         Kind::Choice,
         QString::fromLatin1(Settings::ModelSonnet),
         0,
         0,
         {QString::fromLatin1(Settings::ModelSonnet), QString::fromLatin1(Settings::ModelHaiku),
          QString::fromLatin1(Settings::ModelOpus)},
         &Settings::assistantChanged},
        {Settings::KeyAssistantCodexPath, Kind::String, QString(), 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyAssistantChatGPTModel, Kind::String, QString(), 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyAssistantChatGPTConsentVersion, Kind::Int, 0, 0, std::numeric_limits<int>::max(), {},
         &Settings::assistantChanged, true},
        {Settings::KeyBoardChatGPTModel, Kind::String, QString(), 0, 0, {}, &Settings::assistantChanged},
        {Settings::KeyBoardChatGPTConsentVersion, Kind::Int, 0, 0, std::numeric_limits<int>::max(), {},
         &Settings::assistantChanged, true},
        {Settings::KeyActionDisplay,
         Kind::Choice,
         QString::fromLatin1(Settings::ActionDisplayText),
         0,
         0,
         {QString::fromLatin1(Settings::ActionDisplayText), QString::fromLatin1(Settings::ActionDisplayIcons)},
         &Settings::actionDisplayChanged,
         false,
         true},
        {Settings::KeyUniformMessageFont, Kind::Bool, false, 0, 0, {}, &Settings::uniformMessageFontChanged, false, true},
        {Settings::KeyPaneSidebarWidth, Kind::Int, 0, 0, Settings::WindowSizeMax, {}, &Settings::paneWidthsChanged,
         false, true},
        {Settings::KeyPaneListWidth, Kind::Int, 0, 0, Settings::WindowSizeMax, {}, &Settings::paneWidthsChanged, false,
         true},
        {Settings::KeyPaneBoardListWidth, Kind::Int, 0, 0, Settings::WindowSizeMax, {}, &Settings::paneWidthsChanged,
         false, true},
        {Settings::KeyPaneAssistantWidth, Kind::Int, 0, 0, Settings::WindowSizeMax, {}, &Settings::paneWidthsChanged,
         false, true},
        {Settings::KeyPaneBoardDeadlinesWidth, Kind::Int, 0, 0, Settings::WindowSizeMax, {}, &Settings::paneWidthsChanged,
         false, true},
        {Settings::KeyPaneCalendarSidebarWidth, Kind::Int, 0, 0, Settings::WindowSizeMax, {},
         &Settings::paneWidthsChanged, false, true},
        // The three below are keys of the gschema (the other clients' too).
        {Settings::KeyCalendarTasksView, Kind::Bool, false, 0, 0, {}, &Settings::tasksSettingsChanged},
        {Settings::KeyTasksInCalendar, Kind::Bool, true, 0, 0, {}, &Settings::tasksSettingsChanged},
        {Settings::KeyTasksHideDoneDays, Kind::Int, 7, 0, Settings::TasksHideDoneMax, {},
         &Settings::tasksSettingsChanged, true},
    };
    return all;
}

const Spec *specOf(const char *key) {
    for (const Spec &s : specs()) {
        if (qstrcmp(s.key, key) == 0)
            return &s;
    }
    return nullptr;
}

// A list as the store holds it: no empty entry, none longer than
// MaxListEntryBytes, MaxListEntries at most.
QStringList boundedList(const QStringList &in) {
    QStringList out;
    for (const QString &entry : in) {
        if (out.size() >= Settings::MaxListEntries)
            break;
        // A UTF-16 unit is three bytes of UTF-8 at most, so most entries
        // need no conversion to be measured.
        if (entry.isEmpty() || entry.size() > Settings::MaxListEntryBytes)
            continue;
        if (entry.size() * 3 > Settings::MaxListEntryBytes && entry.toUtf8().size() > Settings::MaxListEntryBytes)
            continue;
        out.append(entry);
    }
    return out;
}

// The lines of the file's [General] section (and of a file without any
// section header), in file order: key and value, both trimmed. Anything
// else is skipped.
using Lines = QList<std::pair<QString, QString>>;

Lines readLines(const QString &path) {
    Lines out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > Settings::MaxFileBytes)
        return out;
    const QByteArray content = file.read(Settings::MaxFileBytes);
    bool ours = true;
    qsizetype at = 0;
    while (at < content.size()) {
        qsizetype end = content.indexOf('\n', at);
        if (end < 0)
            end = content.size();
        const QByteArrayView line = QByteArrayView(content).sliced(at, end - at).trimmed();
        at = end + 1;
        if (line.isEmpty() || line.startsWith(';') || line.startsWith('#'))
            continue;
        if (line.startsWith('[')) {
            ours = line == QByteArrayView("[General]");
            continue;
        }
        const qsizetype cut = line.indexOf('=');
        if (!ours || cut <= 0)
            continue;
        const QByteArrayView key = line.first(cut).trimmed();
        if (key.isEmpty() || key.contains('\0'))
            continue;
        out.append({QString::fromUtf8(key), QString::fromUtf8(line.sliced(cut + 1).trimmed())});
    }
    return out;
}

// A value someone put in double quotes, without them.
QString unquoted(const QString &value) {
    if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
        return value.mid(1, value.size() - 2);
    return value;
}

// A list typed by hand: entries between commas, trimmed; an entry in
// double quotes may hold commas and keeps its spaces.
QStringList splitByHand(const QString &value) {
    QStringList out;
    QString entry;
    bool quoted = false;
    bool wasQuoted = false;
    auto flush = [&]() {
        out.append(wasQuoted ? entry : entry.trimmed());
        entry.clear();
        wasQuoted = false;
    };
    for (const QChar c : value) {
        if (c == QLatin1Char('"')) {
            if (!quoted && !wasQuoted)
                entry.clear(); // the spaces before the quote
            quoted = !quoted;
            wasQuoted = true;
        } else if (c == QLatin1Char(',') && !quoted) {
            flush();
        } else if (quoted || !wasQuoted) {
            entry.append(c);
        }
    }
    flush();
    return out;
}

// A string as the store holds it: one line, MaxListEntryBytes at most;
// ok false for anything else.
QString boundedString(const QString &in, bool *ok) {
    *ok = !in.contains(QLatin1Char('\n')) && !in.contains(QLatin1Char('\r')) && !in.contains(QChar(0))
          && in.toUtf8().size() <= Settings::MaxListEntryBytes;
    return *ok ? in : QString();
}

// What the file holds for a key, as the key's type; the fallback for
// anything that is not a value of it.
QVariant fromFile(const Spec &spec, const QString &raw) {
    switch (spec.kind) {
    case Kind::Bool: {
        const QString s = unquoted(raw).toLower();
        if (s == QLatin1String("true") || s == QLatin1String("1"))
            return true;
        if (s == QLatin1String("false") || s == QLatin1String("0"))
            return false;
        return spec.fallback;
    }
    case Kind::Int: {
        bool ok = false;
        const qlonglong n = unquoted(raw).toLongLong(&ok);
        if (!ok)
            return spec.fallback;
        return static_cast<int>(std::clamp<qlonglong>(n, spec.min, spec.max));
    }
    case Kind::Choice: {
        const QString s = unquoted(raw);
        return spec.choices.contains(s) ? QVariant(s) : spec.fallback;
    }
    case Kind::List: {
        if (!raw.startsWith(QLatin1Char('[')))
            return boundedList(splitByHand(raw));
        const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
        if (!doc.isArray())
            return spec.fallback;
        QStringList items;
        const QJsonArray array = doc.array();
        for (const QJsonValue &item : array) {
            if (!item.isString())
                return spec.fallback;
            items.append(item.toString());
        }
        return boundedList(items);
    }
    case Kind::String: {
        // Written as a JSON string; typed by hand, maybe in quotes.
        QString s = unquoted(raw);
        if (raw.startsWith(QLatin1Char('"'))) {
            const QJsonDocument doc = QJsonDocument::fromJson("[" + raw.toUtf8() + "]");
            if (doc.isArray() && doc.array().size() == 1 && doc.array().at(0).isString())
                s = doc.array().at(0).toString();
        }
        bool ok = false;
        const QString out = boundedString(s, &ok);
        return ok ? QVariant(out) : spec.fallback;
    }
    }
    return spec.fallback;
}

QString toFile(const Spec &spec, const QVariant &value) {
    switch (spec.kind) {
    case Kind::Bool:
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    case Kind::Int:
        return QString::number(value.toInt());
    case Kind::Choice:
        return value.toString();
    case Kind::List:
        return QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(value.toStringList())).toJson(QJsonDocument::Compact));
    case Kind::String: {
        // A JSON string: quoted, so that spaces at its ends and an "="
        // stay.
        const QByteArray wrapped = QJsonDocument(QJsonArray{value.toString()}).toJson(QJsonDocument::Compact);
        return QString::fromUtf8(wrapped.mid(1, wrapped.size() - 2));
    }
    }
    return QString();
}

QString fileOf(const QString &directory) {
    return QDir(directory).absoluteFilePath(QStringLiteral("settings.ini"));
}

// The directory, made when missing: private to the user, as it is this
// client's own.
bool prepare(const QString &directory) {
    const QDir dir(directory);
    if (dir.exists())
        return true;
    if (!QDir().mkpath(dir.absolutePath()))
        return false;
    QFile::setPermissions(dir.absolutePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return true;
}

// Replaces the file by one that holds `key` = `value` and every other key
// the file held: this version's as they stand, others' up to the limits.
bool writeKey(const QString &directory, const QString &key, const QString &value) {
    if (!prepare(directory))
        return false;
    const QString path = fileOf(directory);
    QByteArray content("[General]\n");
    QSet<QString> written;
    int foreign = 0;
    auto put = [&](const QString &k, const QString &v) {
        if (written.contains(k))
            return; // the first line of a key is the one that is read
        written.insert(k);
        content += k.toUtf8() + '=' + v.toUtf8() + '\n';
    };
    const Lines lines = readLines(path);
    for (const auto &line : lines) {
        if (line.first == key) {
            put(key, value);
            continue;
        }
        if (!specOf(line.first.toUtf8().constData())) {
            if (foreign >= Settings::MaxForeignKeys || line.first.size() + line.second.size() > Settings::MaxForeignBytes)
                continue;
            if (!written.contains(line.first))
                ++foreign;
        }
        put(line.first, line.second);
    }
    put(key, value);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(content);
    return file.commit();
}

} // namespace

Settings::Settings(QObject *parent) : Settings(configDir(), parent) {}

Settings::Settings(const QString &directory, QObject *parent)
    : QObject(parent), m_directory(QDir(directory).absolutePath()) {
    prepare(m_directory);
    readAll(false);
}

QString Settings::configDir() {
    const QString fromEnvironment = qEnvironmentVariable("MALACHI_OMARCHY_CONFIG_DIR");
    if (!fromEnvironment.isEmpty())
        return fromEnvironment;
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/malachi-omarchy");
}

namespace {

QList<Settings::KeyInfo> describe(bool omarchyOnly) {
    using KeyInfo = Settings::KeyInfo;
    QList<KeyInfo> out;
    for (const Spec &spec : specs()) {
        if (spec.omarchyOnly != omarchyOnly)
            continue;
        KeyInfo info;
        info.name = QString::fromLatin1(spec.key);
        switch (spec.kind) {
        case Kind::Bool:
            info.type = QStringLiteral("b");
            info.fallback = spec.fallback.toBool() ? QStringLiteral("true") : QStringLiteral("false");
            break;
        case Kind::Int:
            info.type = QStringLiteral("i");
            info.fallback = QString::number(spec.fallback.toInt());
            info.hasRange = spec.schemaRange;
            info.min = spec.min;
            info.max = spec.max;
            break;
        case Kind::Choice:
            info.type = QStringLiteral("enum");
            info.fallback = spec.fallback.toString();
            info.choices = spec.choices;
            break;
        case Kind::List:
            info.type = QStringLiteral("as");
            info.fallback = QStringLiteral("[]");
            break;
        case Kind::String:
            info.type = QStringLiteral("s");
            info.fallback = spec.fallback.toString();
            break;
        }
        out.append(info);
    }
    return out;
}

} // namespace

QList<Settings::KeyInfo> Settings::schema() {
    return describe(false);
}

QList<Settings::KeyInfo> Settings::omarchyKeys() {
    return describe(true);
}

QVariant Settings::value(const QString &key) const {
    return m_values.value(key);
}

void Settings::setValue(const QString &key, const QVariant &value) {
    const QByteArray name = key.toLatin1();
    if (const Spec *spec = specOf(name.constData()))
        set(spec->key, value, true);
}

QString Settings::filePath() const {
    return fileOf(m_directory);
}

void Settings::reload() {
    readAll(true);
}

void Settings::readAll(bool notify) {
    // The first line of a key counts, as in the file that is written.
    QHash<QString, QString> stored;
    const Lines lines = readLines(filePath());
    for (const auto &line : lines) {
        if (!stored.contains(line.first))
            stored.insert(line.first, line.second);
    }
    QList<const Spec *> differing;
    for (const Spec &spec : specs()) {
        const QString key = QString::fromLatin1(spec.key);
        if (m_actionDisplaySetForRun && qstrcmp(spec.key, KeyActionDisplay) == 0)
            continue;
        const auto found = stored.constFind(key);
        const QVariant value = found != stored.constEnd() ? fromFile(spec, *found) : spec.fallback;
        if (m_values.contains(key) && m_values.value(key) == value)
            continue;
        m_values.insert(key, value);
        differing.append(&spec);
    }
    // Chosen: the file holds one of the key's nicks, not merely the key.
    const auto action = stored.constFind(QString::fromLatin1(KeyActionDisplay));
    const bool chosen = action != stored.constEnd()
                        && specOf(KeyActionDisplay)->choices.contains(unquoted(*action));
    if (!notify) {
        m_actionDisplayChosen = chosen;
        return;
    }
    setChosen(chosen);
    for (const Spec *spec : differing) {
        emit changed(QString::fromLatin1(spec->key));
        emit(this->*(spec->notify))();
    }
}

QVariant Settings::held(const char *key) const {
    return m_values.value(QString::fromLatin1(key));
}

void Settings::setChosen(bool chosen) {
    if (chosen == m_actionDisplayChosen)
        return;
    m_actionDisplayChosen = chosen;
    emit actionDisplayChosenChanged();
}

void Settings::set(const char *key, const QVariant &value, bool store) {
    const Spec *spec = specOf(key);
    if (!spec)
        return;
    QVariant next;
    switch (spec->kind) {
    case Kind::Bool:
        next = value.toBool();
        break;
    case Kind::Int:
        next = std::clamp(value.toInt(), spec->min, spec->max);
        break;
    case Kind::Choice:
        if (!spec->choices.contains(value.toString()))
            return;
        next = value.toString();
        break;
    case Kind::List:
        next = boundedList(value.toStringList());
        break;
    case Kind::String: {
        bool ok = false;
        next = boundedString(value.toString(), &ok);
        if (!ok)
            return;
        break;
    }
    }
    const QString name = QString::fromLatin1(key);
    const bool same = m_values.value(name) == next;
    const bool chooses = qstrcmp(key, KeyActionDisplay) == 0;
    if (same && !(store && chooses && !m_actionDisplayChosen))
        return;
    m_values.insert(name, next);
    if (chooses && m_actionDisplayForRun) {
        // A development build: held for this run, never written.
        m_actionDisplaySetForRun = true;
    } else {
        // A write that fails (a read-only directory, a full disk) leaves
        // the value held for this run.
        writeKey(m_directory, name, toFile(*spec, next));
        if (chooses)
            setChosen(true);
    }
    if (same)
        return;
    emit changed(name);
    emit(this->*(spec->notify))();
}

bool Settings::groupByConversation() const { return held(KeyGroupByConversation).toBool(); }
QString Settings::searchScope() const { return held(KeySearchScope).toString(); }
bool Settings::confirmDelete() const { return held(KeyConfirmDelete).toBool(); }
bool Settings::unifiedInbox() const { return held(KeyUnifiedInbox).toBool(); }
bool Settings::showAvatars() const { return held(KeyShowAvatars).toBool(); }
bool Settings::showPreviewLine() const { return held(KeyShowPreviewLine).toBool(); }
int Settings::markReadDelay() const { return held(KeyMarkReadDelay).toInt(); }
QStringList Settings::collapsedAccounts() const { return held(KeyCollapsedAccounts).toStringList(); }
QStringList Settings::collapsedFolders() const { return held(KeyCollapsedFolders).toStringList(); }
QStringList Settings::favouriteFolders() const { return held(KeyFavouriteFolders).toStringList(); }
bool Settings::desktopNotifications() const { return held(KeyDesktopNotifications).toBool(); }
bool Settings::notificationSound() const { return held(KeyNotificationSound).toBool(); }
bool Settings::runInBackground() const { return held(KeyRunInBackground).toBool(); }
QString Settings::messageListDensity() const { return held(KeyMessageListDensity).toString(); }
QString Settings::contactsSuggestScope() const { return held(KeyContactsSuggestScope).toString(); }
int Settings::windowWidth() const { return held(KeyWindowWidth).toInt(); }
int Settings::windowHeight() const { return held(KeyWindowHeight).toInt(); }
bool Settings::conversationChatLayout() const { return held(KeyConversationChatLayout).toBool(); }
bool Settings::conversationChatHtml() const { return held(KeyConversationChatHtml).toBool(); }
bool Settings::conversationChatTruncateMine() const { return held(KeyConversationChatTruncateMine).toBool(); }
bool Settings::conversationChatTruncateOthers() const { return held(KeyConversationChatTruncateOthers).toBool(); }
int Settings::messageWindowWidth() const { return held(KeyMessageWindowWidth).toInt(); }
int Settings::messageWindowHeight() const { return held(KeyMessageWindowHeight).toInt(); }
QString Settings::calendarView() const { return held(KeyCalendarView).toString(); }
QStringList Settings::accountServicesDismissed() const { return held(KeyAccountServicesDismissed).toStringList(); }
QString Settings::boardDefaultStyle() const { return held(KeyBoardDefaultStyle).toString(); }
QString Settings::boardLastStyle() const { return held(KeyBoardLastStyle).toString(); }
QString Settings::boardAccountFilter() const { return held(KeyBoardAccountFilter).toString(); }
QString Settings::boardStartMode() const { return held(KeyBoardStartMode).toString(); }
QString Settings::boardLastMode() const { return held(KeyBoardLastMode).toString(); }

int Settings::launchMode() const {
    QString mode = boardStartMode();
    if (mode == QLatin1String(StartLast))
        mode = boardLastMode();
    if (mode == QLatin1String(StartBoard))
        return 1;
    if (mode == QLatin1String(StartCalendar))
        return 2;
    return 0;
}

QString Settings::modeNick(int mode) {
    switch (mode) {
    case 1:
        return QString::fromLatin1(StartBoard);
    case 2:
        return QString::fromLatin1(StartCalendar);
    default:
        return QString::fromLatin1(StartMail);
    }
}
QString Settings::actionDisplay() const { return held(KeyActionDisplay).toString(); }
bool Settings::actionDisplayChosen() const { return m_actionDisplayChosen; }
bool Settings::uniformMessageFont() const { return held(KeyUniformMessageFont).toBool(); }
void Settings::holdActionDisplayForRun() { m_actionDisplayForRun = true; }

void Settings::setGroupByConversation(bool value) { set(KeyGroupByConversation, value); }
void Settings::setSearchScope(const QString &value) { set(KeySearchScope, value); }
void Settings::setConfirmDelete(bool value) { set(KeyConfirmDelete, value); }
void Settings::setUnifiedInbox(bool value) { set(KeyUnifiedInbox, value); }
void Settings::setShowAvatars(bool value) { set(KeyShowAvatars, value); }
void Settings::setShowPreviewLine(bool value) { set(KeyShowPreviewLine, value); }
void Settings::setMarkReadDelay(int seconds) { set(KeyMarkReadDelay, seconds); }
void Settings::setCollapsedAccounts(const QStringList &value) { set(KeyCollapsedAccounts, value); }
void Settings::setCollapsedFolders(const QStringList &value) { set(KeyCollapsedFolders, value); }
void Settings::setFavouriteFolders(const QStringList &value) { set(KeyFavouriteFolders, value); }
void Settings::setDesktopNotifications(bool value) { set(KeyDesktopNotifications, value); }
void Settings::setNotificationSound(bool value) { set(KeyNotificationSound, value); }
void Settings::setRunInBackground(bool value) { set(KeyRunInBackground, value); }
void Settings::setMessageListDensity(const QString &value) { set(KeyMessageListDensity, value); }
void Settings::setContactsSuggestScope(const QString &value) { set(KeyContactsSuggestScope, value); }
void Settings::setWindowWidth(int value) { set(KeyWindowWidth, value); }
void Settings::setWindowHeight(int value) { set(KeyWindowHeight, value); }
void Settings::setConversationChatLayout(bool value) { set(KeyConversationChatLayout, value); }
void Settings::setConversationChatHtml(bool value) { set(KeyConversationChatHtml, value); }
void Settings::setConversationChatTruncateMine(bool value) { set(KeyConversationChatTruncateMine, value); }
void Settings::setConversationChatTruncateOthers(bool value) { set(KeyConversationChatTruncateOthers, value); }
void Settings::setMessageWindowWidth(int value) { set(KeyMessageWindowWidth, value); }
void Settings::setMessageWindowHeight(int value) { set(KeyMessageWindowHeight, value); }
void Settings::setCalendarView(const QString &value) { set(KeyCalendarView, value); }
void Settings::setAccountServicesDismissed(const QStringList &value) { set(KeyAccountServicesDismissed, value); }
void Settings::setBoardDefaultStyle(const QString &value) { set(KeyBoardDefaultStyle, value); }
void Settings::setBoardLastStyle(const QString &value) { set(KeyBoardLastStyle, value); }
void Settings::setBoardAccountFilter(const QString &value) { set(KeyBoardAccountFilter, value); }
void Settings::setBoardStartMode(const QString &value) { set(KeyBoardStartMode, value); }
void Settings::setBoardLastMode(const QString &value) { set(KeyBoardLastMode, value); }
void Settings::setActionDisplay(const QString &value) { set(KeyActionDisplay, value, true); }
void Settings::setUniformMessageFont(bool value) { set(KeyUniformMessageFont, value); }

} // namespace malachi
