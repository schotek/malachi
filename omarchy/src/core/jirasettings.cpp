// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/settings.go; what it calls of jira.go and
// wizard.go is core/jiratexts.h and core/jirawizard.h.

#include "core/jirasettings.h"

#include "core/composeaddress.h"
#include "core/jiratexts.h"

#include <QHash>
#include <QSet>

#include <algorithm>

namespace malachi {
namespace jirasettings {

namespace {

using jira::clean;
using jirawizard::SpaceRow;

// The categories of the picker's groups, in order; the last one takes the
// statuses of any other category.
const QList<IssueStatusCategory> &statusCategories() {
    static const QList<IssueStatusCategory> c{IssueStatusCategory::Todo, IssueStatusCategory::InProgress,
                                              IssueStatusCategory::Done, IssueStatusCategory::None};
    return c;
}

int utf8Length(const QString &s) {
    return int(s.toUtf8().size());
}

int runeCount(const QString &s) {
    return int(s.toUcs4().size());
}

// unicode.IsControl: the C0 and C1 control characters.
bool hasControl(const QString &s) {
    for (const uint c : s.toUcs4()) {
        if (QChar::category(char32_t(c)) == QChar::Other_Control)
            return true;
    }
    return false;
}

bool readJira(const AccountInput &config, JiraConfig *out) {
    return jiraConfigOf(config, out);
}

// The members of AccountConfig the jira block does not hold, compared as
// they are, and the block compared as compared() makes it.
struct Compared {
    AccountInput rest;
    bool hasJira = false;
    JiraConfig jira;
};

// The keys of a list, each once, in byte order when the order of the list
// means nothing.
QStringList keys(ListKind kind, const QStringList &list, bool anyOrder) {
    QStringList out;
    for (const QString &entry : normaliseList(kind, list))
        out.append(entryKey(kind, entry));
    if (anyOrder) {
        std::sort(out.begin(), out.end(),
                  [](const QString &a, const QString &b) { return a.toUtf8() < b.toUtf8(); });
    }
    return out;
}

bool byteLess(const QString &a, const QString &b) {
    return a.toUtf8() < b.toUtf8();
}

Compared compared(AccountInput config) {
    Compared c;
    config.name = config.name.trimmed();
    JiraConfig jc;
    if (config.protocol() == AccountKind::Jira || config.rest.contains(QLatin1String("jira"))) {
        if (readJira(config, &jc)) {
            c.hasJira = true;
            config.rest.remove(QLatin1String("jira"));
        }
    }
    c.rest = config;
    if (!c.hasJira)
        return c;

    QList<SpaceRef> spaces;
    QSet<QString> seen;
    for (const SpaceRef &ref : jc.spaces) {
        if (!seen.contains(ref.id)) {
            seen.insert(ref.id);
            spaces.append(SpaceRef{ref.id, ref.key, QString()});
        }
    }
    std::sort(spaces.begin(), spaces.end(), [](const SpaceRef &a, const SpaceRef &b) { return byteLess(a.id, b.id); });
    jc.spaces = spaces;

    QList<StatusRef> statuses;
    seen.clear();
    for (const StatusRef &ref : jc.closedStatuses) {
        const QString id = ref.id.trimmed();
        if (!id.isEmpty() && !seen.contains(id)) {
            seen.insert(id);
            statuses.append(StatusRef{id, QString()});
        }
    }
    std::sort(statuses.begin(), statuses.end(),
              [](const StatusRef &a, const StatusRef &b) { return byteLess(a.id, b.id); });
    jc.closedStatuses = statuses;

    QStringList disabled;
    for (const QString &v : jc.disabledFolders) {
        if (folderShown(disabled, v))
            disabled.append(v);
    }
    std::sort(disabled.begin(), disabled.end(), byteLess);
    jc.disabledFolders = disabled;

    if (jc.offlineDays <= 0)
        jc.offlineDays = DefaultJiraOfflineDays;
    if (jc.notificationMail.isEmpty())
        jc.notificationMail = QLatin1String(notificationmail::Sync);
    jc.notificationSenders = keys(ListKind::Senders, jc.notificationSenders, true);
    jc.botNames = keys(ListKind::BotNames, jc.botNames, true);
    jc.metadataFilters = keys(ListKind::MetadataFilters, jc.metadataFilters, true);
    // The prefixes are stripped in their order.
    jc.authorPrefixes = keys(ListKind::AuthorPrefixes, jc.authorPrefixes, false);
    c.jira = jc;
    return c;
}

} // namespace

// --- the texts ---------------------------------------------------------------

QList<QPair<QString, QString>> SettingsStrings::fields() const {
    return {
        {"title", title},
        {"siteTitle", siteTitle},
        {"siteAddress", siteAddress},
        {"accountName", accountName},
        {"signedInAs", signedInAs},
        {"replaceToken", replaceToken},
        {"spacesTitle", spacesTitle},
        {"spacesDescription", spacesDescription},
        {"noSpaces", noSpaces},
        {"syncTitle", syncTitle},
        {"keepOffline", keepOffline},
        {"keepOfflineSubtitle", keepOfflineSubtitle},
        {"onlyMine", onlyMine},
        {"onlyMineSubtitle", onlyMineSubtitle},
        {"showEvents", showEvents},
        {"foldersTitle", foldersTitle},
        {"closedStatuses", closedStatuses},
        {"closedStatusesSubtitle", closedStatusesSubtitle},
        {"notificationTitle", notificationTitle},
        {"notificationMode", notificationMode},
        {"senders", senders},
        {"sendersSubtitle", sendersSubtitle},
        {"botsTitle", botsTitle},
        {"botNames", botNames},
        {"botNamesSubtitle", botNamesSubtitle},
        {"hiddenLines", hiddenLines},
        {"hiddenLinesSubtitle", hiddenLinesSubtitle},
        {"namePrefixes", namePrefixes},
        {"namePrefixesSubtitle", namePrefixesSubtitle},
        {"add", add},
        {"remove", remove},
        {"loading", loading},
        {"saving", saving},
    };
}

SettingsStrings settingsTexts(const Catalog &tr) {
    SettingsStrings s;
    // TRANSLATORS: title of the window with the settings of a Jira account; "Jira" is a product name.
    s.title = tr.t(QStringLiteral("Jira Account"));
    s.siteTitle = tr.t(QStringLiteral("Jira Site"));
    s.siteAddress = tr.t(QStringLiteral("Site Address"));
    s.accountName = tr.t(QStringLiteral("Account Name"));
    // TRANSLATORS: label of the user a Jira account signs in as.
    s.signedInAs = tr.t(QStringLiteral("Signed In As"));
    // TRANSLATORS: button that asks for a new API token of a Jira account.
    s.replaceToken = tr.t(QStringLiteral("Replace Token…"));
    s.spacesTitle = tr.c(QStringLiteral("jira"), QStringLiteral("Spaces"));
    s.spacesDescription = tr.t(QStringLiteral("Choose the spaces whose issues appear as folders."));
    s.noSpaces = tr.t(QStringLiteral("No spaces are visible to this account"));
    s.syncTitle = tr.t(QStringLiteral("Synchronisation"));
    s.keepOffline = tr.t(QStringLiteral("Keep Issues Offline For"));
    s.keepOfflineSubtitle = tr.t(QStringLiteral("Older issues stay on the site and are not shown"));
    s.onlyMine = tr.t(QStringLiteral("Only Issues Involving Me"));
    s.onlyMineSubtitle = tr.t(QStringLiteral("Assigned to you, reported by you or watched by you"));
    // TRANSLATORS: switch; the changes are listed among the comments of an issue.
    s.showEvents = tr.t(QStringLiteral("Show Status and Assignee Changes"));
    s.foldersTitle = tr.t(QStringLiteral("Folders"));
    s.closedStatuses = tr.t(QStringLiteral("Closed Statuses"));
    // TRANSLATORS: "Open" is the folder of a Jira account with the issues that are not closed yet.
    s.closedStatusesSubtitle = tr.t(QStringLiteral("Issues in these statuses are left out of Open"));
    // TRANSLATORS: the e-mails Jira sends about changes of issues.
    s.notificationTitle = tr.t(QStringLiteral("Notification E-mails"));
    s.notificationMode = tr.t(QStringLiteral("When a Jira Notification Arrives"));
    // TRANSLATORS: the addresses notification e-mails of Jira come from.
    s.senders = tr.t(QStringLiteral("Senders"));
    // TRANSLATORS: "@example.org" is an example, keep it as it is.
    s.sendersSubtitle = tr.t(QStringLiteral("An address, or a domain such as @example.org"));
    s.botsTitle = tr.t(QStringLiteral("Comments Posted by Bots"));
    // TRANSLATORS: the Jira accounts of integrations that post comments for other people.
    s.botNames = tr.t(QStringLiteral("Bot Accounts"));
    s.botNamesSubtitle = tr.t(QStringLiteral("Their comments are shown under the person they name"));
    // TRANSLATORS: lines of a comment that are not shown.
    s.hiddenLines = tr.t(QStringLiteral("Hidden Lines"));
    s.hiddenLinesSubtitle = tr.t(QStringLiteral("Lines matching these patterns are removed from comments"));
    // TRANSLATORS: words a bot puts in front of a person's name, such as a company name.
    s.namePrefixes = tr.t(QStringLiteral("Name Prefixes"));
    s.namePrefixesSubtitle = tr.t(QStringLiteral("Removed from the start of authors' names"));
    // TRANSLATORS: button that adds what was typed to a list.
    s.add = tr.t(QStringLiteral("Add"));
    s.remove = tr.t(QStringLiteral("Remove"));
    s.loading = tr.t(QStringLiteral("Loading the spaces"));
    s.saving = tr.t(QStringLiteral("Saving the account"));
    return s;
}

// --- the site ----------------------------------------------------------------

SiteInfo settingsSite(const AccountInput &config, const SiteUser *user, const Catalog &tr) {
    JiraConfig jc;
    if (!readJira(config, &jc))
        jc = JiraConfig();
    SiteInfo info;
    info.address = clean(jc.siteUrl);
    info.deployment = jira::deploymentName(jc.deployment);
    info.tokenLabel = jirawizard::credentialFields(jc.deployment, tr).tokenLabel;
    QString address = clean(jc.login);
    if (address.isEmpty())
        address = clean(config.email);
    if (user) {
        info.user = clean(user->name);
        const QString email = clean(user->email);
        if (!email.isEmpty())
            address = email;
    }
    if (info.user.isEmpty())
        info.user = address;
    else if (address != info.user)
        info.userDetail = address;
    return info;
}

// --- the spaces --------------------------------------------------------------

QList<SpaceRow> settingsSpaceRows(const QList<SpaceRef> &stored, const QList<Space> &listed, const Catalog &tr) {
    QList<SpaceRow> rows = jirawizard::spaceRows(listed, tr);
    QSet<QString> seen;
    for (const Space &s : listed)
        seen.insert(s.id);
    for (const SpaceRef &ref : stored) {
        if (seen.contains(ref.id))
            continue;
        seen.insert(ref.id);
        Space space;
        space.key = ref.key;
        space.name = ref.name;
        rows.append(SpaceRow{ref.id, jirawizard::spaceTitle(space), QString(), false});
    }
    return rows;
}

QList<SpaceRef> setSpaceSelected(const QList<SpaceRef> &selected, const QList<SpaceRef> &stored,
                                 const QList<Space> &listed, const QString &id, bool on) {
    QHash<QString, bool> chosen;
    for (const SpaceRef &ref : selected)
        chosen.insert(ref.id, true);
    chosen.insert(id, on);
    QList<SpaceRef> out;
    QSet<QString> done;
    const auto add = [&](const SpaceRef &ref) {
        if (chosen.value(ref.id) && !done.contains(ref.id))
            out.append(ref);
        done.insert(ref.id);
    };
    for (const Space &s : listed)
        add(SpaceRef{s.id, s.key, s.name});
    for (const SpaceRef &ref : stored)
        add(ref);
    return out;
}

// --- the views ---------------------------------------------------------------

QStringList virtualFolders() {
    return {QLatin1String(virtualfoldername::AssignedToMe), QLatin1String(virtualfoldername::Watching),
            QLatin1String(virtualfoldername::Open)};
}

bool folderShown(const QStringList &disabled, const QString &view) {
    return !disabled.contains(view);
}

QStringList setFolderShown(const QStringList &disabled, const QString &view, bool shown) {
    QStringList out;
    for (const QString &known : virtualFolders()) {
        bool off = !folderShown(disabled, known);
        if (known == view)
            off = !shown;
        if (off)
            out.append(known);
    }
    return out;
}

// --- the notification e-mails ------------------------------------------------

QStringList notificationModes() {
    return {QLatin1String(notificationmail::Sync), QLatin1String(notificationmail::Hide),
            QLatin1String(notificationmail::Ignore)};
}

QStringList notificationModeLabels(const Catalog &tr) {
    return {
        // TRANSLATORS: what a notification e-mail of Jira does: the issue it names is synchronised.
        tr.t(QStringLiteral("Check the Issue at Once")),
        // TRANSLATORS: what a notification e-mail of Jira does: the issue is synchronised and the e-mail is not listed.
        tr.t(QStringLiteral("Check the Issue and Hide the E-mail")),
        // TRANSLATORS: what a notification e-mail of Jira does: nothing, it is an e-mail like any other.
        tr.t(QStringLiteral("Do Nothing")),
    };
}

int indexOfNotificationMode(const QString &mode) {
    const int i = int(notificationModes().indexOf(mode));
    return i < 0 ? 0 : i;
}

QString notificationHint(const QString &mode, const Catalog &tr) {
    if (mode == QLatin1String(notificationmail::Hide))
        return tr.t(QStringLiteral("Hidden e-mails stay in your mailbox and come back when you turn this off"));
    return QString();
}

bool sendersEditable(const QString &mode) {
    return mode != QLatin1String(notificationmail::Ignore);
}

QString defaultSenders(const AccountInput &config) {
    JiraConfig jc;
    if (!readJira(config, &jc) || jc.deployment != QLatin1String(jiradeployment::Cloud))
        return QString();
    const QString host = jira::siteHost(config);
    if (!host.isEmpty())
        return QLatin1Char('@') + host;
    return QString();
}

// --- the closed statuses -----------------------------------------------------

QString statusCategoryTitle(IssueStatusCategory category, const Catalog &tr) {
    switch (category) {
    case IssueStatusCategory::Todo:
        // TRANSLATORS: a category of issue statuses, as Jira calls it.
        return tr.c(QStringLiteral("status category"), QStringLiteral("To Do"));
    case IssueStatusCategory::InProgress:
        // TRANSLATORS: a category of issue statuses, as Jira calls it.
        return tr.c(QStringLiteral("status category"), QStringLiteral("In Progress"));
    case IssueStatusCategory::Done:
        // TRANSLATORS: a category of issue statuses, as Jira calls it.
        return tr.c(QStringLiteral("status category"), QStringLiteral("Done"));
    case IssueStatusCategory::None:
        break;
    }
    // TRANSLATORS: the issue statuses that belong to no category.
    return tr.c(QStringLiteral("status category"), QStringLiteral("Other"));
}

QList<StatusRef> defaultClosedStatuses(const QList<IssueStatus> &statuses) {
    QList<StatusRef> out;
    QSet<QString> seen;
    for (const IssueStatus &s : statuses) {
        if (s.category != IssueStatusCategory::Done || s.id.isEmpty() || seen.contains(s.id))
            continue;
        seen.insert(s.id);
        out.append(StatusRef{s.id, s.name});
    }
    return out;
}

QList<StatusGroup> statusGroups(const QList<IssueStatus> &statuses, const QList<StatusRef> &closed,
                                const Catalog &tr) {
    QSet<QString> selected;
    for (const StatusRef &ref : closed)
        selected.insert(ref.id);
    const bool byDefault = closed.isEmpty();

    const QList<IssueStatusCategory> &categories = statusCategories();
    QList<StatusGroup> groups;
    for (const IssueStatusCategory c : categories)
        groups.append(StatusGroup{c, statusCategoryTitle(c, tr), listjira::styleOf(c), {}});
    struct Slot {
        int group = 0;
        int choice = 0;
    };
    QHash<QString, Slot> index;
    QSet<QString> listed;
    const auto add = [&](IssueStatusCategory category, const QString &id, QString name, bool on) {
        if (id.isEmpty() || listed.contains(id))
            return;
        listed.insert(id);
        name = clean(name);
        if (name.isEmpty())
            name = clean(id);
        int g = 0;
        for (int i = 0; i < categories.size(); ++i) {
            if (categories.at(i) == category)
                g = i;
        }
        const QString key = QString::number(int(category)) + QChar(0) + name;
        Slot at;
        if (index.contains(key)) {
            at = index.value(key);
        } else {
            at = Slot{g, int(groups[g].choices.size())};
            index.insert(key, at);
            groups[g].choices.append(StatusChoice{name, {}, false});
        }
        StatusChoice &ch = groups[at.group].choices[at.choice];
        ch.ids.append(id);
        ch.selected = ch.selected || on;
    };
    for (const IssueStatus &s : statuses) {
        bool on = selected.contains(s.id);
        if (byDefault)
            on = s.category == IssueStatusCategory::Done;
        // An unknown category is None already (the enumeration is open).
        add(s.category, s.id, s.name, on);
    }
    for (const StatusRef &ref : closed)
        add(IssueStatusCategory::None, ref.id, ref.name, true);

    QList<StatusGroup> out;
    for (const StatusGroup &g : groups) {
        if (!g.choices.isEmpty())
            out.append(g);
    }
    return out;
}

QList<StatusRef> setStatusSelected(const QList<IssueStatus> &statuses, const QList<StatusRef> &closed,
                                   const StatusChoice &choice, bool on) {
    QList<StatusRef> current = closed;
    if (current.isEmpty())
        current = defaultClosedStatuses(statuses);
    const QSet<QString> touched(choice.ids.begin(), choice.ids.end());
    QList<StatusRef> out;
    QSet<QString> have;
    for (const StatusRef &ref : current) {
        if (ref.id.isEmpty() || have.contains(ref.id) || (touched.contains(ref.id) && !on))
            continue;
        have.insert(ref.id);
        out.append(ref);
    }
    if (on) {
        QHash<QString, QString> names;
        for (const IssueStatus &s : statuses)
            names.insert(s.id, s.name);
        for (const QString &id : choice.ids) {
            if (id.isEmpty() || have.contains(id))
                continue;
            have.insert(id);
            out.append(StatusRef{id, names.contains(id) ? names.value(id) : choice.name});
        }
    }
    const QList<StatusRef> def = defaultClosedStatuses(statuses);
    if (!def.isEmpty() && def.size() == out.size()) {
        bool same = true;
        for (const StatusRef &ref : def)
            same = same && have.contains(ref.id);
        if (same)
            return {};
    }
    return out;
}

QString statusesProblem(const QList<StatusRef> &closed, const Catalog &tr) {
    if (closed.size() > MaxJiraStatuses)
        return tr.n(QStringLiteral("Select at most %d status"), QStringLiteral("Select at most %d statuses"),
                    MaxJiraStatuses);
    return QString();
}

// --- the lists ---------------------------------------------------------------

QString normaliseEntry(ListKind kind, const QString &raw) {
    QString s = raw.trimmed();
    if (kind == ListKind::Senders)
        s = s.toLower();
    return s;
}

QString entryKey(ListKind kind, const QString &entry) {
    switch (kind) {
    case ListKind::BotNames: {
        QList<uint> points = clean(entry).toLower().toUcs4();
        for (uint &c : points) {
            switch (c) {
            case 0x2010:
            case 0x2011:
            case 0x2012:
            case 0x2013:
            case 0x2014:
            case 0x2015:
            case 0x2212:
            case 0xfe58:
            case 0xfe63:
            case 0xff0d:
                c = '-';
                break;
            default:
                break;
            }
        }
        return QString::fromUcs4(reinterpret_cast<const char32_t *>(points.constData()), points.size());
    }
    case ListKind::AuthorPrefixes:
        return clean(entry).toLower();
    case ListKind::MetadataFilters:
    case ListKind::Senders:
        break;
    }
    return entry;
}

QStringList normaliseList(ListKind kind, const QStringList &list) {
    QStringList out;
    QSet<QString> seen;
    for (const QString &raw : list) {
        const QString entry = normaliseEntry(kind, raw);
        if (entry.isEmpty())
            continue;
        const QString key = entryKey(kind, entry);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        out.append(entry);
    }
    return out;
}

bool validSender(const QString &s) {
    if (s.startsWith(QLatin1Char('@')))
        return validHostName(s.mid(1));
    Address a;
    return composeaddress::parseMailbox(s, &a) && a.name.isEmpty() && a.address == s;
}

bool validHostName(const QString &h) {
    const QByteArray bytes = h.toUtf8();
    if (bytes.isEmpty() || bytes.size() > 253)
        return false;
    QByteArray body = bytes;
    if (body.endsWith('.'))
        body.chop(1);
    for (const QByteArray &label : body.split('.')) {
        if (label.isEmpty() || label.size() > 63 || label.front() == '-' || label.back() == '-')
            return false;
        for (const char c : label) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
                return false;
        }
    }
    return true;
}

EntryCheck checkEntry(ListKind kind, const QString &raw, const QStringList &have, const Catalog &tr) {
    const QString s = normaliseEntry(kind, raw);
    if (s.isEmpty())
        return {};
    if (utf8Length(s) > MaxJiraPatternBytes)
        return {QString(), tr.t(QStringLiteral("This entry is too long"))};
    if (hasControl(s))
        return {QString(), tr.t(QStringLiteral("This entry contains control characters"))};
    switch (kind) {
    case ListKind::BotNames:
        if (runeCount(clean(s)) < MinBotNameRunes)
            return {QString(), tr.t(QStringLiteral("A bot name needs at least 3 characters"))};
        break;
    case ListKind::MetadataFilters: {
        const QString reason = patternError(s);
        if (!reason.isEmpty()) {
            // TRANSLATORS: %s says what is wrong with a regular expression, in English ("missing closing )").
            return {QString(), tr.t(QStringLiteral("This pattern is not valid: %s"), {reason})};
        }
        break;
    }
    case ListKind::AuthorPrefixes:
        if (clean(s).isEmpty())
            return {QString(), tr.t(QStringLiteral("This entry contains control characters"))};
        break;
    case ListKind::Senders:
        if (!validSender(s))
            return {QString(), tr.t(QStringLiteral("Enter an address, or a domain such as @example.org"))};
        break;
    }
    const QString key = entryKey(kind, s);
    for (const QString &other : have) {
        if (entryKey(kind, normaliseEntry(kind, other)) == key)
            return {QString(), tr.t(QStringLiteral("This entry is already in the list"))};
    }
    if (have.size() >= MaxJiraListEntries)
        return {QString(), tr.n(QStringLiteral("The list holds at most %d entry"),
                                QStringLiteral("The list holds at most %d entries"), MaxJiraListEntries)};
    return {s, QString()};
}

QList<Suggestion> suggestions(ListKind kind, const QStringList &have, const Catalog &tr) {
    QString value;
    switch (kind) {
    case ListKind::BotNames:
        value = QString::fromUtf8(SuggestedBotName);
        break;
    case ListKind::MetadataFilters:
        value = QString::fromUtf8(SuggestedMetadataFilter);
        break;
    case ListKind::AuthorPrefixes:
    case ListKind::Senders:
        return {};
    }
    if (have.size() >= MaxJiraListEntries)
        return {};
    const QString key = entryKey(kind, value);
    for (const QString &other : have) {
        if (entryKey(kind, normaliseEntry(kind, other)) == key)
            return {};
    }
    // TRANSLATORS: button that adds a suggested entry to a list; %s is the entry, such as the name of a bot.
    return {Suggestion{value, tr.t(QStringLiteral("Add %s"), {value})}};
}

// --- the form ----------------------------------------------------------------

QStringList SettingsForm::entries(ListKind kind) const {
    switch (kind) {
    case ListKind::BotNames:
        return botNames;
    case ListKind::MetadataFilters:
        return metadataFilters;
    case ListKind::AuthorPrefixes:
        return authorPrefixes;
    case ListKind::Senders:
        return notificationSenders;
    }
    return {};
}

void SettingsForm::setEntries(ListKind kind, const QStringList &list) {
    switch (kind) {
    case ListKind::BotNames:
        botNames = list;
        break;
    case ListKind::MetadataFilters:
        metadataFilters = list;
        break;
    case ListKind::AuthorPrefixes:
        authorPrefixes = list;
        break;
    case ListKind::Senders:
        notificationSenders = list;
        break;
    }
}

bool SettingsForm::operator==(const SettingsForm &o) const {
    return name == o.name && spaces == o.spaces && offlineDays == o.offlineDays && onlyMine == o.onlyMine
           && showEvents == o.showEvents && disabledFolders == o.disabledFolders
           && closedStatuses == o.closedStatuses && notificationMail == o.notificationMail
           && notificationSenders == o.notificationSenders && botNames == o.botNames
           && metadataFilters == o.metadataFilters && authorPrefixes == o.authorPrefixes;
}

SettingsForm newSettingsForm(const AccountInput &config) {
    SettingsForm f;
    f.name = config.name;
    JiraConfig jc;
    if (!readJira(config, &jc))
        return f;
    f.spaces = jc.spaces;
    f.offlineDays = jc.offlineDays;
    f.onlyMine = jc.onlyMine;
    f.showEvents = !jc.hideEvents;
    f.disabledFolders = jc.disabledFolders;
    f.closedStatuses = jc.closedStatuses;
    f.notificationMail = notificationModes().at(indexOfNotificationMode(jc.notificationMail));
    f.notificationSenders = jc.notificationSenders;
    f.botNames = jc.botNames;
    f.metadataFilters = jc.metadataFilters;
    f.authorPrefixes = jc.authorPrefixes;
    return f;
}

AccountInput SettingsForm::apply(const AccountInput &stored) const {
    JiraConfig jc;
    if (!readJira(stored, &jc))
        return stored;
    AccountInput config = stored;
    QString n = jira::truncateBytes(name.trimmed(), jirawizard::MaxNameBytes);
    if (n.isEmpty()) {
        n = jira::siteHost(config);
        if (n.isEmpty())
            n = QStringLiteral("Jira");
    }
    config.name = n;

    jc.spaces.clear();
    QSet<QString> seen;
    for (const SpaceRef &ref : spaces) {
        if (ref.id.isEmpty() || seen.contains(ref.id))
            continue;
        seen.insert(ref.id);
        jc.spaces.append(ref);
    }
    jc.offlineDays = std::min(std::max(offlineDays, 0), MaxJiraOfflineDays);
    jc.onlyMine = onlyMine;
    jc.hideEvents = !showEvents;
    jc.disabledFolders.clear();
    for (const QString &v : virtualFolders()) {
        if (!folderShown(disabledFolders, v))
            jc.disabledFolders.append(v);
    }
    jc.closedStatuses.clear();
    seen.clear();
    for (StatusRef ref : closedStatuses) {
        ref.id = ref.id.trimmed();
        ref.name = ref.name.trimmed();
        if (ref.id.isEmpty() || seen.contains(ref.id))
            continue;
        seen.insert(ref.id);
        jc.closedStatuses.append(ref);
    }
    jc.notificationMail = notificationModes().at(indexOfNotificationMode(notificationMail));
    if (jc.notificationMail == QLatin1String(notificationmail::Sync))
        jc.notificationMail.clear();
    jc.notificationSenders = normaliseList(ListKind::Senders, notificationSenders);
    jc.botNames = normaliseList(ListKind::BotNames, botNames);
    jc.metadataFilters = normaliseList(ListKind::MetadataFilters, metadataFilters);
    jc.authorPrefixes = normaliseList(ListKind::AuthorPrefixes, authorPrefixes);
    // The kind stays as stored (setJiraConfig would write "jira").
    config.rest.insert(QStringLiteral("jira"), jc.toJson());
    return config;
}

QString SettingsForm::settingsProblem(const Catalog &tr) const {
    const QString p = jirawizard::spacesProblem(int(spaces.size()), tr);
    if (!p.isEmpty())
        return p;
    return statusesProblem(closedStatuses, tr);
}

bool changed(const AccountInput &old, const AccountInput &updated) {
    const Compared a = compared(old);
    const Compared b = compared(updated);
    return !(a.rest == b.rest && a.hasJira == b.hasJira && (!a.hasJira || a.jira == b.jira));
}

QString showOnBoard(const Catalog &tr) {
    // TRANSLATORS: a switch in a Jira account's settings (Android, iOS):
    // on, the cases of Jira issues show on the Board.
    return tr.t(QStringLiteral("Show Issues on the Board"));
}

} // namespace jirasettings
} // namespace malachi
