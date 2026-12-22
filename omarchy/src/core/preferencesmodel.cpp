// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/preferencesmodel.h"

#include "core/accountspage.h"
#include "core/apiconfig.h"
#include "core/catalog.h"
#include "core/conversationchat.h"
#include "core/daemonprefs.h"
#include "core/integrations.h"
#include "core/settings.h"
#include "core/unified.h"

#include <QtGlobal>

#include <cstddef>
#include <tuple>
#include <utility>

namespace malachi {

namespace {

// Rules and Calendar after Integrations, as in GTK's order of the tabs
// (accounts, integrations, rules, …, calendar, contacts, …); Contacts
// right after Calendar (preferences.blp); AI last, as GTK's last tab.
// Sync right after Integrations, where its web storage account is
// (docs/plans/instance-sync.md §7).
enum Page {
    General,
    MessageList,
    Accounts,
    Integrations,
    Sync,
    Rules,
    Calendar,
    Contacts,
    Security,
    Ai,
    Board,
    PageCount
};

const char *const pageIdList[PageCount] = {"general", "messageList", "accounts", "integrations",
                                           "sync",    "rules",       "calendar", "contacts",
                                           "security", "ai",         "board"};

// contacts.Scopes in their order.
const char *const suggestScopes[] = {Settings::SuggestAccount, Settings::SuggestAll};

// Board View's choices in the row's order (board.DefaultStyles: Last
// Used, List, Columns, Today), and Open at Launch's
// (board.StartModesWithCalendar: Mail, Board, Calendar, Last Used).
const char *const boardStyles[] = {Settings::BoardLast, Settings::BoardList, Settings::BoardColumns,
                                   Settings::BoardToday};
const char *const startModes[] = {Settings::StartMail, Settings::StartBoard, Settings::StartCalendar,
                                  Settings::StartLast};

// The position of nick in choices; 0 for a nick that is none of them.
template <std::size_t N>
int choiceIndex(const char *const (&choices)[N], const QString &nick) {
    for (std::size_t i = 0; i < N; ++i) {
        if (nick == QLatin1String(choices[i]))
            return int(i);
    }
    return 0;
}

bool isInt(const QVariant &v) {
    switch (v.typeId()) {
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Short:
    case QMetaType::UShort:
        return true;
    case QMetaType::Double: {
        const double d = v.toDouble();
        return d == double(qint64(d)) && d >= -1e9 && d <= 1e9;
    }
    default:
        return false;
    }
}

} // namespace

PreferencesModel::PreferencesModel(Settings *settings, DaemonPreferences *daemon,
                                   AccountsPage *accounts, const Catalog *catalog,
                                   McpSetup *mcp, QObject *parent)
    : QAbstractListModel(parent), m_settings(settings), m_daemon(daemon), m_accounts(accounts),
      m_catalog(catalog), m_mcp(mcp) {
    auto again = [this] { refresh(); };
    connect(m_settings, &Settings::boardDefaultStyleChanged, this, again);
    connect(m_settings, &Settings::boardStartModeChanged, this, again);
    connect(m_settings, &Settings::markReadDelayChanged, this, again);
    connect(m_settings, &Settings::confirmDeleteChanged, this, again);
    connect(m_settings, &Settings::desktopNotificationsChanged, this, again);
    connect(m_settings, &Settings::notificationSoundChanged, this, again);
    connect(m_settings, &Settings::contactsSuggestScopeChanged, this, again);
    connect(m_settings, &Settings::actionDisplayChanged, this, again);
    connect(m_settings, &Settings::uniformMessageFontChanged, this, again);
    connect(m_settings, &Settings::unifiedInboxChanged, this, again);
    connect(m_settings, &Settings::groupByConversationChanged, this, again);
    connect(m_settings, &Settings::conversationChatHtmlChanged, this, again);
    connect(m_settings, &Settings::conversationChatTruncateMineChanged, this, again);
    connect(m_settings, &Settings::conversationChatTruncateOthersChanged, this, again);
    connect(m_daemon, &DaemonPreferences::changed, this, again);
    connect(m_daemon, &DaemonPreferences::storageChanged, this, again);
    connect(m_daemon, &DaemonPreferences::sendersChanged, this, again);
    connect(m_accounts, &AccountsPage::changed, this, again);
    connect(m_accounts, &QAbstractItemModel::dataChanged, this, again);
    connect(m_accounts, &QAbstractItemModel::rowsMoved, this, again);
    connect(m_accounts, &QAbstractItemModel::modelReset, this, again);
    if (m_mcp) {
        connect(m_mcp, &McpSetup::changed, this, again);
        // Every report of the bridge is the Assistant's too (GTK's
        // Assistant.Apply after a status, install or uninstall).
        connect(m_mcp, &McpSetup::changed, this, [this] {
            if (!m_mcp->known())
                return;
            QVariantList clients;
            for (const mcpsetup::Client &c : m_mcp->status().clients)
                clients.append(QVariantMap{{QStringLiteral("id"), c.id},
                                           {QStringLiteral("name"), c.name},
                                           {QStringLiteral("present"), c.present},
                                           {QStringLiteral("registered"), c.registered}});
            emit assistantAction(QStringLiteral("applyStatus"), {{QStringLiteral("clients"), clients}});
        });
    }
    m_rows = build();
}

int PreferencesModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant PreferencesModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const Row &r = m_rows.at(index.row());
    switch (role) {
    case RowIdRole:
        return r.id;
    case GroupRole:
        return r.group;
    case GroupDescriptionRole:
        return r.groupDescription;
    case Qt::DisplayRole:
    case TitleRole:
        return r.title;
    case SubtitleRole:
        return r.subtitle;
    case KindRole:
        return r.kind;
    case ValueRole:
        return r.value;
    case OptionsRole:
        return r.options;
    case MinimumRole:
        return r.minimum;
    case MaximumRole:
        return r.maximum;
    case EnabledRole:
        return r.enabled;
    case StatusRole:
        return r.status;
    case BadgeRole:
        return r.badge;
    case ActionLabelRole:
        return r.actionLabel;
    case AccountIdRole:
        return r.accountId;
    case SignInRole:
        return r.signIn;
    case CanMoveUpRole:
        return r.canMoveUp;
    case CanMoveDownRole:
        return r.canMoveDown;
    case ButtonsRole:
        return r.buttons;
    case ColorRole:
        return r.color;
    case NoteRole:
        return r.note;
    case DaysRole:
        return r.days;
    case DestructiveRole:
        return r.destructive;
    case DimRole:
        return r.dim;
    case GroupBadgeRole:
        return r.groupBadge;
    case PlaceholderRole:
        return r.placeholder;
    case CounterRole:
        return r.counter;
    case LimitRole:
        return r.limit;
    case LabelsRole:
        return r.labels;
    case PillsRole:
        return r.pills;
    case MonoRole:
        return r.mono;
    case RemoveLabelRole:
        return r.removeLabel;
    case OutgoingRole:
        return r.outgoing;
    case OffersSwitchRole:
        return r.offersSwitch;
    case ServiceRole:
        return r.service;
    case LineRole:
        return r.line;
    case GlyphRole:
        return r.glyph;
    case AttentionRole:
        return r.attention;
    case UnavailableRole: {
        QStringList lines;
        for (qsizetype i = 0; i < r.options.size() && i < r.problems.size(); i++) {
            if (!r.problems.at(i).isEmpty() && (i >= r.usable.size() || !r.usable.at(i)))
                lines << r.options.at(i) + QStringLiteral(" — ") + r.problems.at(i);
        }
        return lines.join(QLatin1Char('\n'));
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> PreferencesModel::roleNames() const {
    return {
        {RowIdRole, "rowId"},
        {GroupRole, "group"},
        {GroupDescriptionRole, "groupDescription"},
        {TitleRole, "title"},
        {SubtitleRole, "subtitle"},
        {KindRole, "kind"},
        {ValueRole, "value"},
        {OptionsRole, "options"},
        {MinimumRole, "minimum"},
        {MaximumRole, "maximum"},
        {EnabledRole, "enabled"},
        {StatusRole, "status"},
        {BadgeRole, "badge"},
        {ActionLabelRole, "actionLabel"},
        {AccountIdRole, "accountId"},
        {SignInRole, "signIn"},
        {CanMoveUpRole, "canMoveUp"},
        {CanMoveDownRole, "canMoveDown"},
        {ButtonsRole, "buttons"},
        {ColorRole, "color"},
        {NoteRole, "note"},
        {DaysRole, "days"},
        {DestructiveRole, "destructive"},
        {DimRole, "dim"},
        {GroupBadgeRole, "groupBadge"},
        {PlaceholderRole, "placeholder"},
        {CounterRole, "counter"},
        {LimitRole, "limit"},
        {LabelsRole, "labels"},
        {PillsRole, "pills"},
        {MonoRole, "mono"},
        {RemoveLabelRole, "removeLabel"},
        {OutgoingRole, "outgoing"},
        {UnavailableRole, "unavailable"},
        {OffersSwitchRole, "offersSwitch"},
        {ServiceRole, "service"},
        {LineRole, "line"},
        {GlyphRole, "glyph"},
        {AttentionRole, "attention"},
    };
}

QStringList PreferencesModel::pages() const {
    const Catalog &tr = *m_catalog;
    // The Calendar tab's title is the bridge's (calendar.TabTitle); until
    // the page was entered first, the same word of the shared catalog.
    QString calendar = m_calendar.value(QStringLiteral("title")).toString();
    if (calendar.isEmpty())
        calendar = tr.t(QStringLiteral("Calendar"));
    // The Rules tab's is the bridge's (rules.PageTitle); the same msgid
    // until the page was entered first.
    QString rules = m_rules.value(QStringLiteral("title")).toString();
    if (rules.isEmpty())
        rules = tr.t(QStringLiteral("Rules"));
    // The Contacts tab's is the bridge's (contacts.WindowTitle); the same
    // msgid until the page was entered first.
    QString contacts = m_contacts.value(QStringLiteral("title")).toString();
    if (contacts.isEmpty())
        contacts = tr.t(QStringLiteral("Contacts"));
    // The Sync tab's is the sync group's (syncctl.PageTitle), the same
    // msgid until its first state.
    QString sync = m_sync.value(QStringLiteral("texts")).toMap().value(QStringLiteral("pageTitle")).toString();
    if (sync.isEmpty())
        sync = tr.t(QStringLiteral("Sync"));
    return {tr.t(QStringLiteral("General")),
            tr.t(QStringLiteral("Message List")),
            tr.t(QStringLiteral("Accounts")),
            integrations::texts(tr).title,
            sync,
            rules,
            calendar,
            contacts,
            tr.c(QStringLiteral("preferences page"), QStringLiteral("Security")),
            tr.t(QStringLiteral("AI")),
            // Omarchy's own: the Board's settings on a page of their own
            // (GTK has them on General), the last, on 0.
            tr.t(QStringLiteral("Board"))};
}

QStringList PreferencesModel::pageIds() const {
    QStringList ids;
    for (const char *id : pageIdList)
        ids << QString::fromLatin1(id);
    return ids;
}

void PreferencesModel::setCurrentPage(int page) {
    if (page < 0 || page >= PageCount || page == m_page)
        return;
    m_page = page;
    follow();
    beginResetModel();
    m_rows = build();
    endResetModel();
    emit currentPageChanged();
    emit rowsChanged();
}

void PreferencesModel::setActive(bool on) {
    if (on == m_active)
        return;
    m_active = on;
    follow();
    emit activeChanged();
}

// What the shown page needs of the daemon: Disk Space Used polled on
// General (bindStorage polls while the window is mapped), the known
// senders on Security.
void PreferencesModel::follow() {
    m_daemon->setPolling(m_active && m_page == General);
    if (m_active && m_page == Security)
        m_daemon->loadSenders();
    // What the switches show is in the Claude apps' files, which change
    // outside this client: asked again whenever the page comes up.
    if (m_active && m_page == Integrations && m_mcp)
        m_mcp->query();
    // The calendar's controllers are made when the Calendar page shows
    // first (the source too, when the Calendar never showed), and stop
    // when the window closes (calendarbridge.h, prefsEnter / prefsLeave).
    if (m_active && m_page == Calendar && !m_calendarEntered) {
        m_calendarEntered = true;
        emit calendarAction(QStringLiteral("prefsEnter"), {});
    } else if (!m_active && m_calendarEntered) {
        m_calendarEntered = false;
        emit calendarAction(QStringLiteral("prefsLeave"), {});
    }
    // The OpenPGP keys are listed as Security shows first and followed
    // until the window closes (preferences_security.go bindSecurity: the
    // page lists them as the dialog is made, notify.signaturesChanged
    // again).
    if (m_active && m_page == Security && !m_keysEntered) {
        m_keysEntered = true;
        emit securityAction(QStringLiteral("keysEnter"), {});
    } else if (!m_active && m_keysEntered) {
        m_keysEntered = false;
        emit securityAction(QStringLiteral("keysLeave"), {});
    }
    // The rules' controller is made as Rules shows first and stops as the
    // window closes (preferences_rules.go bindRules and its stop).
    if (m_active && m_page == Rules && !m_rulesEntered) {
        m_rulesEntered = true;
        emit rulesAction(QStringLiteral("pageEnter"), {});
    } else if (!m_active && m_rulesEntered) {
        m_rulesEntered = false;
        emit rulesAction(QStringLiteral("pageLeave"), {});
    }
    // The contacts' page controller, likewise (preferences_contacts.go
    // bindContacts and its stop).
    if (m_active && m_page == Contacts && !m_contactsEntered) {
        m_contactsEntered = true;
        emit contactsAction(QStringLiteral("prefsEnter"), {});
    } else if (!m_active && m_contactsEntered) {
        m_contactsEntered = false;
        emit contactsAction(QStringLiteral("prefsLeave"), {});
    }
    // The board's rows of the daemon while General or AI shows
    // (bindBoard's Load, bindProfile's Refresh; a step not written yet and
    // what is typed in About You go as it closes); the AI page coming up
    // lists the board and its accounts again (bindBoardTriage's relist).
    const bool board = m_active && (m_page == Board || m_page == Ai);
    if (board && !m_boardEntered) {
        m_boardEntered = true;
        emit boardAction(QStringLiteral("prefsEnter"), {});
    } else if (!board && m_boardEntered) {
        m_boardEntered = false;
        emit boardAction(QStringLiteral("prefsLeave"), {});
    }
    const bool ai = m_active && m_page == Ai;
    if (ai && !m_aiEntered)
        emit boardAction(QStringLiteral("aiEnter"), {});
    m_aiEntered = ai;
    // The Assistant group follows its settings while the AI page shows
    // (bindAssistant's refresh as the page is mapped); Integrations shows
    // ChatGPT's row from it (bindLocalRows).
    const bool assistant = m_active && (m_page == Ai || m_page == Integrations);
    if (assistant && !m_assistantEntered) {
        m_assistantEntered = true;
        emit assistantAction(QStringLiteral("prefsEnter"), {});
    } else if (!assistant && m_assistantEntered) {
        m_assistantEntered = false;
        emit assistantAction(QStringLiteral("prefsLeave"), {});
    }
}

void PreferencesModel::setBoardPrefs(const QVariantMap &prefs) {
    m_board = prefs;
    if (m_page == Board || m_page == Ai)
        refresh();
}

void PreferencesModel::setAssistantPrefs(const QVariantMap &prefs) {
    m_assistant = prefs;
    if (m_page == Ai || m_page == Integrations)
        refresh();
}

void PreferencesModel::setSecurityKeys(const QVariantMap &keys) {
    m_keys = keys;
    if (m_page == Security)
        refresh();
}

void PreferencesModel::setRulesPage(const QVariantMap &page) {
    const QString before = m_rules.value(QStringLiteral("title")).toString();
    m_rules = page;
    if (m_rules.value(QStringLiteral("title")).toString() != before)
        emit pagesChanged();
    if (m_page == Rules)
        refresh();
}

void PreferencesModel::setSyncPage(const QVariantMap &state) {
    const QString before = m_sync.value(QStringLiteral("texts")).toMap().value(QStringLiteral("pageTitle")).toString();
    m_sync = state;
    if (m_sync.value(QStringLiteral("texts")).toMap().value(QStringLiteral("pageTitle")).toString() != before)
        emit pagesChanged();
    if (m_page == Sync)
        refresh();
}

void PreferencesModel::setContactsPage(const QVariantMap &page) {
    const QString before = m_contacts.value(QStringLiteral("title")).toString();
    m_contacts = page;
    if (m_contacts.value(QStringLiteral("title")).toString() != before)
        emit pagesChanged();
    if (m_page == Contacts)
        refresh();
}

void PreferencesModel::setCalendarPage(const QVariantMap &page) {
    const QString before = m_calendar.value(QStringLiteral("title")).toString();
    m_calendar = page;
    if (m_calendar.value(QStringLiteral("title")).toString() != before)
        emit pagesChanged();
    if (m_page == Calendar)
        refresh();
}

void PreferencesModel::refresh() {
    QList<Row> rows = build();
    bool same = rows.size() == m_rows.size();
    for (qsizetype i = 0; same && i < rows.size(); i++)
        same = rows[i].id == m_rows[i].id;
    if (!same) {
        beginResetModel();
        m_rows = rows;
        endResetModel();
        emit rowsChanged();
        return;
    }
    m_rows = rows;
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(int(m_rows.size()) - 1));
}

QList<PreferencesModel::Row> PreferencesModel::build() const {
    QList<Row> rows;
    switch (m_page) {
    case General:
        buildGeneral(rows);
        break;
    case MessageList:
        buildMessageList(rows);
        break;
    case Accounts:
        buildAccounts(rows);
        break;
    case Integrations:
        buildIntegrations(rows);
        break;
    case Sync:
        buildSync(rows);
        break;
    case Rules:
        buildRules(rows);
        break;
    case Calendar:
        buildCalendar(rows);
        break;
    case Contacts:
        buildContacts(rows);
        break;
    case Security:
        buildSecurity(rows);
        break;
    case Ai:
        buildAi(rows);
        break;
    case Board:
        buildBoardPage(rows);
        break;
    default:
        break;
    }
    return rows;
}

void PreferencesModel::buildGeneral(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    auto toggle = [&](const char *id, const QString &group, const QString &title,
                      const QString &subtitle, bool on) {
        Row r;
        r.id = QString::fromLatin1(id);
        r.group = group;
        r.title = title;
        r.subtitle = subtitle;
        r.kind = QStringLiteral("toggle");
        r.value = on;
        rows << r;
    };

    // No Run in Background row: this client cannot keep running without
    // its window yet (README.md, "Not there yet"). The key stays in
    // Settings, shared with the GTK client's.


    {
        Row r;
        r.id = QString::fromLatin1(prefrow::MarkReadDelay);
        r.group = tr.t(QStringLiteral("Reading"));
        r.title = tr.t(QStringLiteral("Mark as Read After"));
        r.subtitle = tr.t(QStringLiteral(
            "Seconds a message must be shown before it is marked as read; 0 marks it immediately"));
        r.kind = QStringLiteral("number");
        r.value = m_settings->markReadDelay();
        r.minimum = 0;
        r.maximum = Settings::MarkReadDelayMax;
        rows << r;
    }
    // Omarchy-only: the messages' own fonts give way to the system's.
    toggle(prefrow::UniformMessageFont, tr.t(QStringLiteral("Reading")),
           tr.t(QStringLiteral("Use System Font for All Messages")),
           tr.t(QStringLiteral("Show every message in Omarchy's font, whatever fonts it asks for")),
           m_settings->uniformMessageFont());

    toggle(prefrow::ConfirmDelete, tr.t(QStringLiteral("Deleting")),
           tr.t(QStringLiteral("Confirm Before Deleting")),
           tr.t(QStringLiteral("Ask before moving a message to Trash")), m_settings->confirmDelete());

    const QString notifications = tr.t(QStringLiteral("Notifications"));
    toggle(prefrow::DesktopNotifications, notifications,
           tr.t(QStringLiteral("Show Desktop Notifications")), QString(),
           m_settings->desktopNotifications());
    toggle(prefrow::NotificationSound, notifications, tr.t(QStringLiteral("Play Sound")),
           tr.t(QStringLiteral("Play the system new-mail sound")), m_settings->notificationSound());

    // This client's own (no gschema key): the actions of every window as
    // their key and name, or as an icon. The texts are the GTK client's
    // for its toolbars' display, which is the nearest thing it has.
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::ActionDisplay);
        r.group = tr.t(QStringLiteral("Appearance"));
        r.title = tr.t(QStringLiteral("Toolbar Display"));
        r.kind = QStringLiteral("choice");
        r.options = {tr.t(QStringLiteral("Text Only")), tr.t(QStringLiteral("Icons Only"))};
        r.value = m_settings->actionDisplay() == QLatin1String(Settings::ActionDisplayIcons) ? 1 : 0;
        rows << r;
    }

    // Mail: the daemon's set (bindMail). The rows are dimmed until it is
    // loaded and while a save runs.
    const QString mail = tr.t(QStringLiteral("Mail"));
    const QString stored = tr.t(QStringLiteral("Stored by the mail daemon."));
    const bool editable = m_daemon->editable();
    auto daemonRow = [&](const char *id, const QString &title, const QString &subtitle) {
        Row r;
        r.id = QString::fromLatin1(id);
        r.group = mail;
        r.groupDescription = stored;
        r.title = title;
        r.subtitle = subtitle;
        r.enabled = editable;
        return r;
    };
    if (!m_daemon->loadError().isEmpty()) {
        Row r = daemonRow(prefrow::MailError, m_daemon->loadError(), QString());
        r.kind = QStringLiteral("info");
        r.enabled = true;
        rows << r;
    }
    {
        Row r = daemonRow(prefrow::CheckInterval, tr.t(QStringLiteral("Check for New Mail")), QString());
        r.kind = QStringLiteral("choice");
        r.options = daemonprefs::intervalLabels(tr);
        r.value = m_daemon->syncInterval();
        rows << r;
    }
    {
        Row r = daemonRow(prefrow::OfflineDays, tr.t(QStringLiteral("Keep Mail Offline For")),
                          tr.t(QStringLiteral("Older messages stay on the server and are not shown")));
        r.kind = QStringLiteral("choice");
        r.options = daemonprefs::retentionLabels(tr);
        r.value = m_daemon->offlineDays();
        rows << r;
    }
    if (m_daemon->hasAttachmentDays()) {
        Row r = daemonRow(prefrow::AttachmentDays,
                          tr.t(QStringLiteral("Keep Attachments Offline For")),
                          tr.t(QStringLiteral("Large attachments of older messages stay on the server "
                                              "and are downloaded when you open them")));
        r.kind = QStringLiteral("choice");
        r.options = daemonprefs::attachmentLabels(tr);
        r.value = m_daemon->attachmentDays();
        r.enabled = editable && m_daemon->attachmentDaysApply();
        rows << r;
    }
    if (m_daemon->hasNeverStoreAttachments()) {
        Row r = daemonRow(prefrow::NeverStoreAttachments,
                          tr.t(QStringLiteral("Never Store Attachments")),
                          tr.t(QStringLiteral("Attachments are downloaded whenever you open them and "
                                              "are gone when you quit")));
        r.kind = QStringLiteral("toggle");
        r.value = m_daemon->neverStoreAttachments();
        rows << r;
    }
    if (m_daemon->hasCompressStore()) {
        Row r = daemonRow(prefrow::CompressStore, tr.t(QStringLiteral("Compress Stored Mail")),
                          tr.t(QStringLiteral(
                              "Uses less disk space; stored mail is converted in the background")));
        r.kind = QStringLiteral("toggle");
        r.value = m_daemon->compressStore();
        rows << r;
    }
    if (m_daemon->storageShown()) {
        Row r = daemonRow(prefrow::DiskSpace, tr.t(QStringLiteral("Disk Space Used")),
                          m_daemon->storageDetails());
        r.kind = QStringLiteral("info");
        r.value = m_daemon->storageValue();
        r.enabled = true;
        rows << r;
    }
}

void PreferencesModel::buildMessageList(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    const QString list = tr.t(QStringLiteral("Message List"));
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::UnifiedInbox);
        r.group = list;
        r.title = unified::preferenceTitle(tr);
        r.subtitle = unified::preferenceSubtitle(tr);
        r.kind = QStringLiteral("toggle");
        r.value = m_settings->unifiedInbox();
        rows << r;
    }
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::GroupByConversation);
        r.group = conversation::chatPreferencesGroupTitle(tr);
        r.title = tr.t(QStringLiteral("Group by Conversation"));
        r.subtitle = tr.t(QStringLiteral("One row per conversation; expand it to see its messages"));
        r.kind = QStringLiteral("toggle");
        r.value = m_settings->groupByConversation();
        rows << r;
    }
    // The chat's own rows, in the order of GTK's preferences.blp group
    // Conversations: Render HTML in Chat, Shorten My Messages in Chat,
    // Shorten Others' Messages in Chat (the last two share a subtitle).
    auto chatRow = [&](const char *id, const QString &title, const QString &subtitle, bool value) {
        Row r;
        r.id = QString::fromLatin1(id);
        r.group = conversation::chatPreferencesGroupTitle(tr);
        r.title = title;
        r.subtitle = subtitle;
        r.kind = QStringLiteral("toggle");
        r.value = value;
        rows << r;
    };
    chatRow(prefrow::ChatHtml, conversation::chatHtmlRowTitle(tr), conversation::chatHtmlRowSubtitle(tr),
            m_settings->conversationChatHtml());
    chatRow(prefrow::ChatTruncateMine, conversation::chatTruncateMineRowTitle(tr),
            conversation::chatTruncateRowSubtitle(tr), m_settings->conversationChatTruncateMine());
    chatRow(prefrow::ChatTruncateOthers, conversation::chatTruncateOthersRowTitle(tr),
            conversation::chatTruncateRowSubtitle(tr), m_settings->conversationChatTruncateOthers());
}

void PreferencesModel::buildAccounts(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    const QString group = tr.t(QStringLiteral("Mail Accounts"));
    if (!m_accounts->loadError().isEmpty()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::AccountsError);
        r.group = group;
        r.title = m_accounts->loadError();
        r.kind = QStringLiteral("info");
        rows << r;
    }
    const int n = m_accounts->rowCount();
    for (int i = 0; i < n; i++) {
        const QModelIndex at = m_accounts->index(i);
        Row r;
        r.accountId = at.data(AccountsPage::AccountIdRole).toString();
        r.id = QLatin1String(prefrow::AccountPrefix) + r.accountId;
        r.group = group;
        r.title = at.data(AccountsPage::TitleRole).toString();
        r.subtitle = at.data(AccountsPage::SubtitleRole).toString();
        r.kind = QStringLiteral("account");
        r.value = at.data(AccountsPage::EnabledRole).toBool();
        r.enabled = !at.data(AccountsPage::BusyRole).toBool();
        r.status = at.data(AccountsPage::StatusRole).toString();
        r.badge = at.data(AccountsPage::BadgeRole).toString();
        r.actionLabel = tr.t(QStringLiteral("Edit…"));
        r.signIn = at.data(AccountsPage::SignInRole).toBool();
        r.canMoveUp = at.data(AccountsPage::CanMoveUpRole).toBool();
        r.canMoveDown = at.data(AccountsPage::CanMoveDownRole).toBool();
        r.line = at.data(AccountsPage::LineRole).toString();
        r.glyph = integrations::serviceGlyph(AccountKind::Imap);
        r.attention = at.data(AccountsPage::AttentionRole).toBool();
        r.buttons = {QStringLiteral("edit"), QStringLiteral("remove")};
        rows << r;
    }
    if (n == 0 && m_accounts->loaded()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::NoAccounts);
        r.group = group;
        r.title = tr.t(QStringLiteral("No accounts yet"));
        r.kind = QStringLiteral("info");
        rows << r;
    }
    Row add;
    add.id = QString::fromLatin1(prefrow::AddAccount);
    add.group = group;
    add.title = tr.t(QStringLiteral("Add Account"));
    add.kind = QStringLiteral("action");
    add.actionLabel = tr.t(QStringLiteral("Add Account"));
    add.buttons = {QStringLiteral("add")};
    rows << add;
    for (Row &r : rows)
        r.service = true;
}

// integrations_page.go: the page's description over Connected Services
// (the accounts that are no mail accounts, then the placeholder while
// there is none), the MCP group of the Claude apps' dialog with one
// switch per app, and Available Services, each entry with Add….
void PreferencesModel::buildIntegrations(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    const integrations::PageTexts t = integrations::texts(tr);
    // Omarchy catalog (omarchy/po): the headings say what the group is for.
    const QString mcpTitle = tr.t(QStringLiteral("Mail Access for AI (MCP)"));
    const QString addTitle = tr.t(QStringLiteral("Add a Service"));
    if (!m_accounts->loadError().isEmpty()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::AccountsError);
        r.group = t.connectedTitle;
        r.title = m_accounts->loadError();
        r.kind = QStringLiteral("info");
        rows << r;
    }
    const QVariantList others = m_accounts->integrationRows();
    for (const QVariant &v : others) {
        const QVariantMap o = v.toMap();
        Row r;
        r.accountId = o.value(QStringLiteral("accountId")).toString();
        r.id = QLatin1String(prefrow::AccountPrefix) + r.accountId;
        r.group = t.connectedTitle;
        r.title = o.value(QStringLiteral("title")).toString();
        r.subtitle = o.value(QStringLiteral("subtitle")).toString();
        r.kind = QStringLiteral("account");
        r.value = o.value(QStringLiteral("enabled")).toBool();
        r.enabled = !o.value(QStringLiteral("busy")).toBool();
        r.status = o.value(QStringLiteral("status")).toString();
        r.line = o.value(QStringLiteral("line")).toString();
        r.glyph = o.value(QStringLiteral("glyph")).toString();
        r.attention = o.value(QStringLiteral("attention")).toBool();
        r.badge = o.value(QStringLiteral("badge")).toString();
        r.actionLabel = tr.t(QStringLiteral("Edit…"));
        r.signIn = o.value(QStringLiteral("signIn")).toBool();
        r.editsCalendar = o.value(QStringLiteral("calendarPage")).toBool();
        r.offersSwitch = o.value(QStringLiteral("offersSwitch"), true).toBool();
        r.buttons = {QStringLiteral("edit"), QStringLiteral("remove")};
        rows << r;
    }
    // ChatGPT connected: its row (integrations.LocalRowFor), Settings
    // opening its dialog, and its Remove (Disconnect) asking "Disconnect
    // ChatGPT?" first (integrations_page.go removeLocal; the window's
    // question, PreferencesHost::removeRow). While that Disconnect runs
    // the row has no Remove (GTK's insensitive button).
    const QVariantMap chatgpt = m_assistant.value(QStringLiteral("chatgpt")).toMap();
    const bool chatgptShown = chatgpt.value(QStringLiteral("shown")).toBool();
    const bool chatgptConnected = chatgptShown && chatgpt.value(QStringLiteral("connected")).toBool();
    if (chatgptConnected) {
        Row r;
        r.id = QString::fromLatin1(prefrow::ChatGPT);
        r.group = t.connectedTitle;
        r.title = chatgpt.value(QStringLiteral("title")).toString();
        r.subtitle = chatgpt.value(QStringLiteral("subtitle")).toString();
        r.badge = chatgpt.value(QStringLiteral("badge")).toString();
        r.line = r.subtitle.isEmpty() ? r.badge : r.badge + QStringLiteral(" · ") + r.subtitle;
        r.glyph = integrations::serviceGlyph(AccountKind::Ai);
        r.kind = QStringLiteral("action");
        r.actionLabel = chatgpt.value(QStringLiteral("label")).toString();
        r.buttons = {QStringLiteral("edit")};
        if (chatgpt.value(QStringLiteral("canRemove")).toBool() && !chatgpt.value(QStringLiteral("removing")).toBool()) {
            r.removeLabel = chatgpt.value(QStringLiteral("removeLabel")).toString();
            r.buttons << QStringLiteral("remove");
        }
        rows << r;
    }
    if (others.isEmpty() && !chatgptConnected && m_accounts->loaded()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::NoIntegrations);
        r.group = t.connectedTitle;
        r.title = t.emptyTitle;
        r.subtitle = t.emptySubtitle;
        r.line = r.subtitle;
        r.kind = QStringLiteral("info");
        rows << r;
    }

    if (m_mcp) {
        auto info = [&](const QString &title) {
            Row r;
            r.id = QString::fromLatin1(prefrow::McpError);
            r.group = mcpTitle;
            r.groupDescription = t.mcpDescription;
            r.title = title;
            r.kind = QStringLiteral("info");
            rows << r;
        };
        // What the group's description says in GTK when the bridge is
        // missing or does not answer.
        if (!m_mcp->bridgeFound())
            info(tr.t(QStringLiteral("The MCP bridge (malachi-mcp) was not found")));
        else if (!m_mcp->problem().isEmpty())
            info(m_mcp->problem());
        for (const QString &client : mcpsetup::clientIds()) {
            const QString name = mcpsetup::clientName(client);
            const mcpsetup::Client *c = m_mcp->status().client(client);
            const integrations::RegisterSwitch sw = integrations::registerSwitchFor(
                client, name, m_mcp->known(), c && c->present, c && c->registered, tr);
            Row r;
            r.id = QLatin1String(prefrow::McpPrefix) + client;
            r.group = mcpTitle;
            r.groupDescription = t.mcpDescription;
            r.title = name;
            r.subtitle = sw.subtitle;
            r.line = r.subtitle;
            r.glyph = integrations::serviceGlyph(AccountKind::Ai);
            r.kind = QStringLiteral("toggle");
            r.value = sw.on;
            // Insensitive while its own change runs, as GTK's switch.
            r.enabled = m_mcp->bridgeFound() && sw.sensitive && m_mcp->changing().isEmpty();
            r.badge = integrations::thisComputerBadge(tr);
            rows << r;
        }
    }

    bool chatgptOffered = false;
    for (const integrations::Service &s : integrations::catalog(tr)) {
        // ChatGPT's entry before the AI providers' accounts, as in the
        // catalogue (integrations.Catalog), while it is not connected.
        if (!chatgptOffered && s.kind != AccountKind::Jira && s.kind != AccountKind::CalDav &&
            s.kind != AccountKind::Storage) {
            chatgptOffered = true;
            if (chatgptShown && !chatgptConnected) {
                Row r;
                r.id = QString::fromLatin1(prefrow::AddChatGPT);
                r.group = addTitle;
                r.title = chatgpt.value(QStringLiteral("title")).toString();
                r.subtitle = chatgpt.value(QStringLiteral("subtitle")).toString();
                r.line = r.subtitle;
                r.glyph = integrations::serviceGlyph(AccountKind::Ai);
                r.badge = chatgpt.value(QStringLiteral("badge")).toString();
                r.kind = QStringLiteral("action");
                r.actionLabel = chatgpt.value(QStringLiteral("label")).toString();
                r.buttons = {QStringLiteral("add")};
                rows << r;
            }
        }
        Row r;
        r.id = s.kind == AccountKind::Jira      ? QString::fromLatin1(prefrow::AddJiraAccount)
               : s.kind == AccountKind::CalDav  ? QString::fromLatin1(prefrow::AddCalDAVAccount)
               : s.kind == AccountKind::Storage ? QString::fromLatin1(prefrow::AddStorageAccount)
                                                : QLatin1String(prefrow::AddAiPrefix) + s.provider;
        r.group = addTitle;
        r.title = s.name;
        r.subtitle = s.description;
        r.line = r.subtitle;
        r.glyph = integrations::serviceGlyph(s.kind);
        r.badge = s.badge;
        r.kind = QStringLiteral("action");
        r.actionLabel = t.add;
        r.buttons = {QStringLiteral("add")};
        rows << r;
    }
    for (Row &r : rows)
        r.service = true;
}

// preferences_calendar.go bindCalendar: the bridge's sections top to
// bottom, each group's rows under the group's title (an account's: its
// name, with its kind's capsule as the group's header suffix), flattened.
// Nothing before the page was entered and published.
void PreferencesModel::buildCalendar(QList<Row> &rows) const {
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QVariantList sections = m_calendar.value(QStringLiteral("sections")).toList();
    for (const QVariant &sv : sections) {
        const QVariantMap section = sv.toMap();
        const QString account = str(section, "accountId");
        for (const QVariant &gv : section.value(QStringLiteral("groups")).toList()) {
            const QVariantMap group = gv.toMap();
            const bool groupEnabled = group.value(QStringLiteral("enabled"), true).toBool();
            for (const QVariant &rv : group.value(QStringLiteral("rows")).toList()) {
                const QVariantMap in = rv.toMap();
                Row r;
                r.calendar = true;
                r.calendarAccount = account;
                r.calendarRow = str(in, "id");
                r.key = str(in, "key");
                r.id = QLatin1String(prefrow::CalendarPrefix) + account + QLatin1Char(':') + r.calendarRow;
                if (!r.key.isEmpty())
                    r.id += QLatin1Char(':') + r.key;
                r.group = str(group, "title");
                r.groupBadge = str(group, "badge");
                r.title = str(in, "title");
                r.subtitle = str(in, "subtitle");
                r.kind = str(in, "kind");
                r.enabled = groupEnabled && in.value(QStringLiteral("enabled"), true).toBool();
                r.color = str(in, "color");
                r.note = str(in, "note");
                r.destructive = in.value(QStringLiteral("destructive")).toBool();
                r.dim = in.value(QStringLiteral("dim")).toBool();
                if (r.kind == QLatin1String("choice")) {
                    const QString value = str(in, "value");
                    int at = -1;
                    for (const QVariant &ov : in.value(QStringLiteral("options")).toList()) {
                        const QVariantMap o = ov.toMap();
                        if (str(o, "value") == value)
                            at = int(r.options.size());
                        r.optionValues << str(o, "value");
                        r.options << str(o, "title");
                    }
                    r.value = at;
                } else if (r.kind == QLatin1String("toggle") || r.kind == QLatin1String("calendar")) {
                    r.value = in.value(QStringLiteral("on")).toBool();
                } else if (r.kind == QLatin1String("days")) {
                    r.days = in.value(QStringLiteral("days")).toList();
                } else if (r.kind == QLatin1String("info")) {
                    // A property's button (Replace Password…, Forget,
                    // Sign In…): Enter, or the button in the mouse's look.
                    r.actionLabel = str(in, "buttonLabel");
                    if (!r.actionLabel.isEmpty())
                        r.buttons = {QStringLiteral("button")};
                } else if (r.kind == QLatin1String("action")) {
                    r.actionLabel = r.title;
                    r.buttons = {QStringLiteral("button")};
                } else {
                    continue; // a kind this window does not draw
                }
                rows << r;
            }
        }
    }
}

void PreferencesModel::buildSecurity(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::RemoteImages);
        r.group = tr.t(QStringLiteral("Mail"));
        r.groupDescription = tr.t(QStringLiteral("Stored by the mail daemon."));
        r.title = tr.t(QStringLiteral("Load Remote Images"));
        r.kind = QStringLiteral("choice");
        r.options = daemonprefs::remoteLabels(tr);
        r.value = m_daemon->remoteContent();
        r.enabled = m_daemon->editable();
        rows << r;
    }

    // Omarchy catalog (omarchy/po): no other client lists the known senders.
    const QString group = tr.t(QStringLiteral("Known Senders"));
    const QString description = tr.t(QStringLiteral(
        "Images in mail from these senders load when Load Remote Images is From Known Senders."));
    auto info = [&](const char *id, const QString &title) {
        Row r;
        r.id = QString::fromLatin1(id);
        r.group = group;
        r.groupDescription = description;
        r.title = title;
        r.kind = QStringLiteral("info");
        rows << r;
    };
    if (!m_daemon->sendersError().isEmpty())
        info(prefrow::SendersError, m_daemon->sendersError());
    const QList<KnownSender> senders = m_daemon->knownSenders();
    for (const KnownSender &s : senders) {
        Row r;
        r.id = QLatin1String(prefrow::SenderPrefix) + s.address;
        r.group = group;
        r.groupDescription = description;
        r.title = s.address;
        if (s.source == QLatin1String(sendersource::Sent))
            r.subtitle = tr.t(QStringLiteral("You wrote to this address"));
        else if (s.source == QLatin1String(sendersource::User))
            r.subtitle = tr.t(QStringLiteral("Added by you"));
        r.kind = QStringLiteral("action");
        r.actionLabel = tr.t(QStringLiteral("Remove"));
        rows << r;
    }
    if (senders.isEmpty() && m_daemon->sendersLoaded())
        info(prefrow::NoSenders, tr.t(QStringLiteral("No known senders yet")));
    buildKeys(rows);
}

// preferences_security.go: the group OpenPGP Keys with its description,
// Import Key… (GTK's header suffix) first, then the keys
// (signature.KeyRows: title, fingerprint, where it came from, the trust
// and state pills, the row's menu), or the line in their place once the
// list answered. Every text is signed mail's; a key's is plain text.
void PreferencesModel::buildKeys(QList<Row> &rows) const {
    if (!m_keys.value(QStringLiteral("shown")).toBool())
        return;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QString group = str(m_keys, "group");
    const QString description = str(m_keys, "description");
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::KeyImport);
        r.group = group;
        r.groupDescription = description;
        r.title = str(m_keys, "importLabel");
        r.kind = QStringLiteral("action");
        r.actionLabel = r.title;
        r.buttons = {QStringLiteral("button")};
        rows << r;
    }
    const QString status = str(m_keys, "status");
    if (!status.isEmpty()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::KeyStatus);
        r.group = group;
        r.groupDescription = description;
        r.title = status;
        r.kind = QStringLiteral("info");
        r.dim = true;
        rows << r;
    }
    for (const QVariant &v : m_keys.value(QStringLiteral("rows")).toList()) {
        const QVariantMap in = v.toMap();
        Row r;
        r.fingerprint = str(in, "fingerprint");
        if (r.fingerprint.isEmpty())
            continue;
        r.id = QLatin1String(prefrow::KeyPrefix) + r.fingerprint;
        r.group = group;
        r.groupDescription = description;
        r.title = str(in, "title");
        r.subtitle = str(in, "subtitle");
        r.mono = true;
        r.note = str(in, "origin");
        r.kind = QStringLiteral("key");
        const QString trust = str(in, "trust");
        if (!trust.isEmpty())
            r.pills << QVariantMap{{QStringLiteral("text"), trust},
                                   {QStringLiteral("tone"), in.value(QStringLiteral("verified")).toBool()
                                                                ? QStringLiteral("good")
                                                                : QStringLiteral("dim")}};
        const QString state = str(in, "state");
        if (!state.isEmpty())
            r.pills << QVariantMap{{QStringLiteral("text"), state}, {QStringLiteral("tone"), QStringLiteral("bad")}};
        // The row's menu in its order: Confirm Key… or Remove Confirmation
        // (Enter, the row's button), then Remove Key… (Del, its icon).
        for (const QVariant &av : in.value(QStringLiteral("actions")).toList()) {
            const QVariantMap a = av.toMap();
            if (!a.value(QStringLiteral("enabled"), true).toBool())
                continue;
            const QString id = str(a, "id");
            if (id == QLatin1String("removeKey")) {
                r.removeLabel = str(a, "label");
                continue;
            }
            r.keyActions << id;
            if (r.actionLabel.isEmpty())
                r.actionLabel = str(a, "label");
        }
        if (!r.actionLabel.isEmpty())
            r.buttons << QStringLiteral("button");
        if (!r.removeLabel.isEmpty()) {
            r.keyActions << QStringLiteral("removeKey");
            r.buttons << QStringLiteral("remove");
        }
        rows << r;
    }
}

// Preferences → Sync (ui/internal/syncctl, docs/plans/instance-sync.md
// §7): the sync group's state (syncbridge.h) by its phase. Without a web
// storage account the sentence and Open Integrations; without a group the
// storage account and Set Up Sync…; locked Unlock…; running the status
// line, this computer's name, the computers (Remove… on the others),
// Conflicts with Resolve…, the waiting line, the key's date, then Sync
// Now, Change Password…, Lock and Leave the Sync Group…; and What Is
// Shared. A sheet of the group (SyncSheet.qml) asks what these open.
// Names of the other computers come from them: plain text, cleaned by the
// controller.
void PreferencesModel::buildSync(QList<Row> &rows) const {
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QVariantMap texts = m_sync.value(QStringLiteral("texts")).toMap();
    const QString group = str(texts, "pageTitle");
    if (group.isEmpty())
        return;
    const QString intro = str(texts, "pageIntro");
    const auto row = [&](const char *id, const QString &title, const QString &kind) {
        Row r;
        r.id = QString::fromLatin1(id);
        r.group = group;
        r.groupDescription = intro;
        r.title = title;
        r.kind = kind;
        return r;
    };
    const auto action = [&](const char *id, const char *text, bool enabled, bool destructive = false) {
        Row r = row(id, str(texts, text), QStringLiteral("action"));
        r.actionLabel = r.title;
        r.buttons = {QStringLiteral("button")};
        r.enabled = enabled;
        r.destructive = destructive;
        rows << r;
    };
    const bool loaded = m_sync.value(QStringLiteral("loaded")).toBool();
    const bool busy = m_sync.value(QStringLiteral("busy")).toBool();
    const bool sheet = !str(m_sync, "sheet").isEmpty();
    const QString phase = str(m_sync, "phase");
    // The page's line of a call running or failed (a sheet's are its own).
    if (!sheet && !str(m_sync, "error").isEmpty()) {
        Row r = row(prefrow::SyncError, str(m_sync, "error"), QStringLiteral("info"));
        r.attention = true;
        rows << r;
    } else if (!sheet && busy && !str(m_sync, "progress").isEmpty()) {
        Row r = row(prefrow::SyncProgress, str(m_sync, "progress"), QStringLiteral("info"));
        r.dim = true;
        rows << r;
    }
    if (!loaded) {
        if (rows.isEmpty()) {
            Row r = row(prefrow::SyncProgress, str(texts, "checking"), QStringLiteral("info"));
            r.dim = true;
            rows << r;
        }
        return;
    }
    if (phase == QLatin1String("none") || phase.isEmpty()) {
        if (!str(m_sync, "ended").isEmpty())
            rows << row(prefrow::SyncEnded, str(m_sync, "ended"), QStringLiteral("info"));
        if (m_sync.value(QStringLiteral("noStorage")).toBool()) {
            rows << row(prefrow::SyncNoStorage, str(texts, "noStorage"), QStringLiteral("info"));
            action(prefrow::SyncOpenIntegrations, "openIntegrations", true);
        } else {
            const QVariantList storages = m_sync.value(QStringLiteral("storages")).toList();
            Row r = row(prefrow::SyncStorage, str(texts, "storageLabel"), QStringLiteral("choice"));
            int at = 0;
            for (const QVariant &v : storages) {
                const QVariantMap s = v.toMap();
                if (str(s, "id") == str(m_sync, "storage"))
                    at = int(r.options.size());
                r.options << str(s, "name");
                r.optionValues << str(s, "id");
            }
            r.value = at;
            r.enabled = !busy && r.options.size() > 1;
            if (!r.options.isEmpty())
                rows << r;
            action(prefrow::SyncSetUp, "setUp", m_sync.value(QStringLiteral("canSetUp")).toBool());
        }
    } else {
        Row status = row(prefrow::SyncStatus, str(m_sync, "statusLine"), QStringLiteral("info"));
        rows << status;
        if (phase == QLatin1String("locked")) {
            action(prefrow::SyncUnlock, "unlock", !busy);
            action(prefrow::SyncLeave, "leave", !busy, true);
        } else {
            Row name = row(prefrow::SyncDeviceName, str(texts, "thisComputer"), QStringLiteral("info"));
            name.value = str(m_sync, "deviceName");
            rows << name;
            const bool unlocked = m_sync.value(QStringLiteral("unlocked")).toBool();
            action(prefrow::SyncNow, "syncNow", m_sync.value(QStringLiteral("canSyncNow")).toBool());
            action(prefrow::SyncChangePassword, "changePassword", unlocked && !busy);
            action(prefrow::SyncLock, "lock", unlocked && !busy);
            action(prefrow::SyncLeave, "leave", !busy, true);
            const int conflicts = m_sync.value(QStringLiteral("conflicts")).toInt();
            if (conflicts > 0) {
                const QVariantMap bar = m_sync.value(QStringLiteral("bar")).toMap();
                Row r;
                r.id = QString::fromLatin1(prefrow::SyncConflicts);
                r.group = str(texts, "conflictsLabel");
                r.title = str(bar, "kind") == QLatin1String("conflicts") ? str(bar, "text") : QString::number(conflicts);
                r.kind = QStringLiteral("action");
                r.actionLabel = str(texts, "resolve");
                r.buttons = {QStringLiteral("button")};
                r.enabled = unlocked && !busy;
                r.attention = true;
                rows << r;
            }
            const QString devices = str(texts, "devices");
            for (const QVariant &v : m_sync.value(QStringLiteral("devices")).toList()) {
                const QVariantMap d = v.toMap();
                Row r;
                r.id = QLatin1String(prefrow::SyncDevicePrefix) + str(d, "id");
                r.group = devices;
                r.title = str(d, "name");
                r.subtitle = str(d, "line");
                if (d.value(QStringLiteral("this")).toBool())
                    r.badge = str(texts, "thisDevice");
                if (d.value(QStringLiteral("canRemove")).toBool()) {
                    r.syncDevice = str(d, "id");
                    r.kind = QStringLiteral("action");
                    r.actionLabel = str(texts, "remove");
                    r.buttons = {QStringLiteral("button")};
                    r.enabled = !busy;
                } else {
                    r.kind = QStringLiteral("info");
                }
                rows << r;
            }
            // Under the computers: who has not written for a while, and
            // until when the key is remembered.
            for (const auto &[id, text] : {std::pair{prefrow::SyncWaiting, str(m_sync, "waiting")},
                                           std::pair{prefrow::SyncKeyNote, str(m_sync, "keyNote")}}) {
                if (text.isEmpty())
                    continue;
                Row r;
                r.id = QString::fromLatin1(id);
                r.group = devices;
                r.title = text;
                r.kind = QStringLiteral("info");
                r.dim = true;
                rows << r;
            }
        }
    }
    // What Is Shared: in a group, the switches Board, Settings and (a
    // daemon that shares them, State.ShowTasks) Tasks with what each
    // holds (syncctl State.ShowScopes); otherwise the sentences.
    const QString sharedGroup = str(texts, "whatIsShared");
    if (m_sync.value(QStringLiteral("showScopes")).toBool()) {
        const QVariantMap scopes = m_sync.value(QStringLiteral("scopes")).toMap();
        const bool can = m_sync.value(QStringLiteral("canSetScopes")).toBool();
        const bool tasks = m_sync.value(QStringLiteral("showTasks")).toBool();
        for (const auto &[id, title, subtitle, key] :
             {std::tuple{prefrow::SyncScopeBoard, "shareBoard", "whatIsSharedBoard", "board"},
              std::tuple{prefrow::SyncScopeSettings, "shareSettings", "whatIsSharedSettings", "settings"},
              std::tuple{prefrow::SyncScopeTasks, "shareTasks", "whatIsSharedTasks", "tasks"}}) {
            if (!tasks && id == prefrow::SyncScopeTasks)
                continue;
            Row r;
            r.id = QString::fromLatin1(id);
            r.group = sharedGroup;
            r.title = str(texts, title);
            r.subtitle = str(texts, subtitle);
            r.kind = QStringLiteral("toggle");
            r.value = scopes.value(QLatin1String(key)).toBool();
            r.enabled = can;
            rows << r;
        }
        return;
    }
    for (const auto &[id, text] : {std::pair{prefrow::SyncShared, "whatIsSharedBoard"},
                                   std::pair{prefrow::SyncSharedSettings, "whatIsSharedSettings"},
                                   std::pair{prefrow::SyncSharedTasks, "whatIsSharedTasks"}}) {
        if (str(texts, text).isEmpty())
            continue;
        Row r;
        r.id = QString::fromLatin1(id);
        r.group = sharedGroup;
        r.title = str(texts, text);
        r.kind = QStringLiteral("info");
        r.dim = true;
        rows << r;
    }
}

// preferences_rules.go bindRules: one group (the page's title and
// description, Add Rule… first, GTK's header button), then the rules in
// their order, or the empty state once rules.list answered with none.
// Nothing for a daemon without the rules (GTK hides the page; here the
// pages keep their keys). A rule's name, conditions and values are
// plain text as the daemon has them.
void PreferencesModel::buildRules(QList<Row> &rows) const {
    if (!m_rules.value(QStringLiteral("shown")).toBool() || !m_rules.value(QStringLiteral("available")).toBool())
        return;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QString group = str(m_rules, "title");
    const QString description = str(m_rules, "description");
    const bool loaded = m_rules.value(QStringLiteral("loaded")).toBool();
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::RuleAdd);
        r.group = group;
        r.groupDescription = description;
        r.title = str(m_rules, "addLabel");
        r.kind = QStringLiteral("action");
        r.actionLabel = r.title;
        r.buttons = {QStringLiteral("add")};
        // The accounts a new rule is for are read with the rules.
        r.enabled = loaded;
        rows << r;
    }
    if (!loaded)
        return;
    const QVariantList list = m_rules.value(QStringLiteral("rows")).toList();
    if (list.isEmpty()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::RuleEmpty);
        r.group = group;
        r.groupDescription = description;
        r.title = str(m_rules, "emptyTitle");
        r.subtitle = str(m_rules, "emptyDescription");
        r.kind = QStringLiteral("info");
        r.dim = true;
        rows << r;
        return;
    }
    for (const QVariant &v : list) {
        const QVariantMap in = v.toMap();
        Row r;
        r.ruleId = str(in, "id");
        if (r.ruleId.isEmpty())
            continue;
        r.id = QLatin1String(prefrow::RulePrefix) + r.ruleId;
        r.group = group;
        r.groupDescription = description;
        r.title = str(in, "title");
        r.subtitle = str(in, "subtitle");
        r.note = str(in, "problem");
        r.outgoing = in.value(QStringLiteral("outgoing")).toBool();
        r.kind = QStringLiteral("rule");
        r.value = in.value(QStringLiteral("enabled")).toBool();
        // A write of the rule runs: dimmed, as GTK's insensitive row.
        r.enabled = !in.value(QStringLiteral("busy")).toBool();
        r.canMoveUp = in.value(QStringLiteral("canMoveUp")).toBool();
        r.canMoveDown = in.value(QStringLiteral("canMoveDown")).toBool();
        r.actionLabel = str(m_rules, "editLabel");
        r.removeLabel = str(m_rules, "removeLabel");
        r.buttons = {QStringLiteral("edit"), QStringLiteral("remove")};
        rows << r;
    }
}

// preferences_contacts.go bindContacts: a group per account with the
// contacts (its name, its kind as the group's capsule, a CardDAV
// server's note as its description): Sync Contacts, the consent row
// (Allow… on Enter, or the Online Accounts advice), the books with their
// switches; the empty state without such an account; then Recipient
// Suggestions (contacts-suggest-scope), the client's setting, which GTK
// keeps on this page too. An account's and a book's name are plain text
// as the daemon has them.
void PreferencesModel::buildContacts(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    if (m_contacts.value(QStringLiteral("shown")).toBool() && m_contacts.value(QStringLiteral("loaded")).toBool()) {
        for (const QVariant &v : m_contacts.value(QStringLiteral("accounts")).toList()) {
            const QVariantMap a = v.toMap();
            const QString account = str(a, "id");
            if (account.isEmpty())
                continue;
            const QString group = str(a, "title");
            const QString badge = str(a, "badge");
            const QString note = str(a, "note");
            auto row = [&] {
                Row r;
                r.group = group;
                r.groupBadge = badge;
                r.groupDescription = note;
                r.contactsAccount = account;
                return r;
            };
            {
                Row r = row();
                r.id = QLatin1String(prefrow::ContactsSyncPrefix) + account;
                r.title = str(m_contacts, "syncLabel");
                r.kind = QStringLiteral("toggle");
                r.value = a.value(QStringLiteral("syncOn")).toBool();
                // Its account.update runs: dimmed, as GTK's insensitive
                // switch.
                r.enabled = !a.value(QStringLiteral("saving")).toBool();
                rows << r;
            }
            if (a.value(QStringLiteral("consent")).toBool()) {
                Row r = row();
                r.id = QLatin1String(prefrow::ContactsConsentPrefix) + account;
                r.title = str(a, "consentText");
                if (a.value(QStringLiteral("signIn")).toBool()) {
                    r.kind = QStringLiteral("action");
                    r.actionLabel = str(m_contacts, "allowLabel");
                    r.buttons = {QStringLiteral("button")};
                } else {
                    r.kind = QStringLiteral("info");
                    r.value = str(a, "online");
                }
                rows << r;
            }
            for (const QVariant &b : a.value(QStringLiteral("books")).toList()) {
                const QVariantMap book = b.toMap();
                Row r = row();
                r.contactsAccount.clear();
                r.contactsBook = str(book, "id");
                if (r.contactsBook.isEmpty())
                    continue;
                r.id = QLatin1String(prefrow::ContactsBookPrefix) + r.contactsBook;
                r.title = str(book, "name");
                r.subtitle = str(book, "subtitle");
                r.kind = QStringLiteral("toggle");
                r.value = book.value(QStringLiteral("visible")).toBool();
                rows << r;
            }
        }
        if (m_contacts.value(QStringLiteral("empty")).toBool()) {
            Row r;
            r.id = QString::fromLatin1(prefrow::ContactsEmpty);
            r.title = str(m_contacts, "emptyTitle");
            r.kind = QStringLiteral("info");
            r.dim = true;
            rows << r;
        }
    }
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::SuggestScope);
        r.group = tr.t(QStringLiteral("Recipient Suggestions"));
        r.title = tr.t(QStringLiteral("Recipient Suggestions"));
        r.kind = QStringLiteral("choice");
        r.options = {tr.t(QStringLiteral("Address Books of the Account You Write From")),
                     tr.t(QStringLiteral("All Address Books"))};
        r.value = m_settings->contactsSuggestScope() == QLatin1String(Settings::SuggestAll) ? 1 : 0;
        rows << r;
    }
}

bool PreferencesModel::removeRule(const QString &rowId) {
    const Row *r = find(rowId);
    if (!r || r->kind != QLatin1String("rule") || !r->enabled)
        return false;
    emit rulesAction(QStringLiteral("remove"), {{QStringLiteral("id"), r->ruleId}});
    return true;
}

bool PreferencesModel::moveRule(const QString &rowId, int delta) {
    const Row *r = find(rowId);
    if (!r || r->kind != QLatin1String("rule") || !r->enabled || delta == 0)
        return false;
    if ((delta < 0 && !r->canMoveUp) || (delta > 0 && !r->canMoveDown))
        return false;
    emit rulesAction(QStringLiteral("move"), {{QStringLiteral("id"), r->ruleId}, {QStringLiteral("delta"), delta < 0 ? -1 : 1}});
    return true;
}

QVariantMap PreferencesModel::chatGPTRemoveQuestion() const {
    const Row *r = find(QString::fromLatin1(prefrow::ChatGPT));
    if (!r || r->removeLabel.isEmpty())
        return {};
    const QVariantMap chatgpt = m_assistant.value(QStringLiteral("chatgpt")).toMap();
    return {{QStringLiteral("heading"), chatgpt.value(QStringLiteral("removeHeading")).toString()},
            {QStringLiteral("body"), chatgpt.value(QStringLiteral("removeBody")).toString()},
            {QStringLiteral("confirm"), r->removeLabel}};
}

bool PreferencesModel::disconnectChatGPT() {
    const Row *r = find(QString::fromLatin1(prefrow::ChatGPT));
    if (!r || r->removeLabel.isEmpty())
        return false;
    emit assistantAction(QStringLiteral("chatgptDisconnect"), {{QStringLiteral("prefs"), true}});
    return true;
}

bool PreferencesModel::removeKey(const QString &rowId) {
    const Row *r = find(rowId);
    if (!r || r->kind != QLatin1String("key") || r->removeLabel.isEmpty())
        return false;
    emit securityAction(QStringLiteral("keyAction"),
                        {{QStringLiteral("action"), QStringLiteral("removeKey")}, {QStringLiteral("fingerprint"), r->fingerprint}});
    return true;
}

int PreferencesModel::indexOf(const QString &rowId) const {
    for (qsizetype i = 0; i < m_rows.size(); i++) {
        if (m_rows[i].id == rowId)
            return int(i);
    }
    return -1;
}

const PreferencesModel::Row *PreferencesModel::find(const QString &rowId) const {
    const int i = indexOf(rowId);
    return i < 0 ? nullptr : &m_rows[i];
}

QVariant PreferencesModel::value(const QString &rowId) const {
    const Row *r = find(rowId);
    return r ? r->value : QVariant();
}

bool PreferencesModel::setValue(const QString &rowId, const QVariant &value) {
    const Row *r = find(rowId);
    if (!r || !r->enabled)
        return false;
    if (r->kind == QLatin1String("toggle") || r->kind == QLatin1String("account")
        || r->kind == QLatin1String("calendar") || r->kind == QLatin1String("rule")) {
        if (value.typeId() != QMetaType::Bool)
            return false;
    } else if (r->kind == QLatin1String("choice")) {
        if (!isInt(value))
            return false;
        const qint64 i = value.toLongLong();
        if (i < 0 || i >= r->options.size())
            return false;
    } else if (r->kind == QLatin1String("number")) {
        if (!isInt(value))
            return false;
    } else {
        return false;
    }
    return write(Row(*r), value);
}

bool PreferencesModel::step(const QString &rowId, int delta) {
    const Row *r = find(rowId);
    if (!r || !r->enabled || delta == 0)
        return false;
    if (r->kind == QLatin1String("toggle") || r->kind == QLatin1String("account")
        || r->kind == QLatin1String("calendar") || r->kind == QLatin1String("rule")) {
        const bool on = delta > 0;
        if (r->value.toBool() == on)
            return false;
        return write(Row(*r), on);
    }
    if (r->kind == QLatin1String("choice")) {
        const int next = stepChoice(*r, delta);
        if (next == r->value.toInt())
            return false;
        return write(Row(*r), next);
    }
    if (r->kind == QLatin1String("number")) {
        const int next = qBound(r->minimum, r->value.toInt() + delta, r->maximum);
        if (next == r->value.toInt())
            return false;
        return write(Row(*r), next);
    }
    return false;
}

QString PreferencesModel::rowIdAt(int row) const {
    return row >= 0 && row < m_rows.size() ? m_rows.at(row).id : QString();
}

QVariantMap PreferencesModel::rowData(const QString &rowId) const {
    QVariantMap out;
    const int i = indexOf(rowId);
    if (i < 0)
        return out;
    const QModelIndex at = index(i, 0);
    const QHash<int, QByteArray> names = roleNames();
    for (auto it = names.constBegin(); it != names.constEnd(); ++it)
        out.insert(QString::fromLatin1(it.value()), data(at, it.key()));
    return out;
}

bool PreferencesModel::activate(const QString &rowId) {
    const Row *r = find(rowId);
    if (!r || !r->enabled)
        return false;
    if (r->kind == QLatin1String("toggle") || r->kind == QLatin1String("calendar"))
        return write(Row(*r), !r->value.toBool());
    if (r->kind == QLatin1String("account")) {
        // A CalDAV account's settings are the Calendar page's
        // (integrations_page.go showCalendarPage).
        if (r->editsCalendar) {
            setCurrentPage(Calendar);
            return true;
        }
        m_accounts->edit(r->accountId);
        return true;
    }
    // A rule: Edit Rule… (Space is its switch).
    if (r->kind == QLatin1String("rule")) {
        emit rulesAction(QStringLiteral("edit"), {{QStringLiteral("id"), r->ruleId}});
        return true;
    }
    // A proposal's Save (Enter; Edit… and Dismiss have their own keys).
    if (r->kind == QLatin1String("proposal"))
        return resolve(Row(*r), true, false, QString());
    // An OpenPGP key: its first action (Confirm Key… asks first).
    if (r->kind == QLatin1String("key")) {
        if (r->keyActions.isEmpty() || r->keyActions.first() == QLatin1String("removeKey"))
            return false;
        emit securityAction(QStringLiteral("keyAction"), {{QStringLiteral("action"), r->keyActions.first()},
                                                          {QStringLiteral("fingerprint"), r->fingerprint}});
        return true;
    }
    // A property's button or a button row of the Calendar page.
    if (r->calendar && (r->kind == QLatin1String("action") || !r->actionLabel.isEmpty())) {
        emit calendarAction(QStringLiteral("prefsActivate"),
                            {{QStringLiteral("accountId"), r->calendarAccount}, {QStringLiteral("row"), r->calendarRow}});
        return true;
    }
    if (r->kind != QLatin1String("action"))
        return false;
    // Preferences → Sync: Open Integrations is the page before; the
    // others are the sync group's (syncbridge.h), which opens its sheet.
    if (r->id == QLatin1String(prefrow::SyncOpenIntegrations)) {
        setCurrentPage(Integrations);
        return true;
    }
    if (!r->syncDevice.isEmpty()) {
        emit syncAction(QStringLiteral("remove"), {{QStringLiteral("id"), r->syncDevice}});
        return true;
    }
    {
        static const struct {
            const char *row;
            const char *action;
        } syncRows[] = {{prefrow::SyncSetUp, "setUp"},
                        {prefrow::SyncUnlock, "unlock"},
                        {prefrow::SyncConflicts, "resolve"},
                        {prefrow::SyncNow, "syncNow"},
                        {prefrow::SyncChangePassword, "changePassword"},
                        {prefrow::SyncLock, "lock"},
                        {prefrow::SyncLeave, "leave"}};
        for (const auto &s : syncRows)
            if (r->id == QLatin1String(s.row)) {
                emit syncAction(QString::fromLatin1(s.action), {});
                return true;
            }
    }
    // Set Up the Assistant…: Integrations, where the MCP switches are
    // (assistantGroupFor's set-up button).
    if (r->id == QLatin1String(prefrow::AssistantSetUp)) {
        setCurrentPage(Integrations);
        return true;
    }
    if (r->id == QLatin1String(prefrow::AddAccount)) {
        m_accounts->add();
        return true;
    }
    if (r->id == QLatin1String(prefrow::AddJiraAccount)) {
        m_accounts->addJira();
        return true;
    }
    if (r->id == QLatin1String(prefrow::RuleAdd)) {
        emit rulesAction(QStringLiteral("add"), {});
        return true;
    }
    // Allow… of a consent row of Contacts: the browser sign-in with the
    // contacts (contactsSignIn).
    if (r->id.startsWith(QLatin1String(prefrow::ContactsConsentPrefix))) {
        emit contactsAction(QStringLiteral("prefsAllow"), {{QStringLiteral("accountId"), r->contactsAccount}});
        return true;
    }
    // The calendar's Add CalDAV Calendar sheet (integrations_page.go
    // addCalDAVAccount), as the Calendar page's Add CalDAV Calendar… does.
    if (r->id == QLatin1String(prefrow::AddCalDAVAccount)) {
        emit calendarAction(QStringLiteral("caldavOpen"), {});
        return true;
    }
    // The web storage assistant (CatalogWithStorage's entry).
    if (r->id == QLatin1String(prefrow::AddStorageAccount)) {
        emit storageAction(QStringLiteral("open"), {});
        return true;
    }
    if (r->id.startsWith(QLatin1String(prefrow::AddAiPrefix))) {
        m_accounts->addAi(r->id.mid(int(qstrlen(prefrow::AddAiPrefix))));
        return true;
    }
    // ChatGPT's row or entry: its dialog (chatgpt_integration.go).
    if (r->id == QLatin1String(prefrow::ChatGPT) || r->id == QLatin1String(prefrow::AddChatGPT)) {
        emit assistantAction(QStringLiteral("chatgptOpen"), {});
        return true;
    }
    if (r->id.startsWith(QLatin1String(prefrow::SenderPrefix))) {
        m_daemon->removeSender(r->id.mid(int(qstrlen(prefrow::SenderPrefix))));
        return true;
    }
    return false;
}

bool PreferencesModel::toggleDay(const QString &rowId, int index) {
    const Row *r = find(rowId);
    if (!r || !r->enabled || r->kind != QLatin1String("days") || index < 0 || index >= r->days.size())
        return false;
    const QVariantMap day = r->days.at(index).toMap();
    if (!day.value(QStringLiteral("enabled"), true).toBool())
        return false;
    emit calendarAction(QStringLiteral("prefsSet"), {{QStringLiteral("accountId"), r->calendarAccount},
                                                     {QStringLiteral("row"), r->calendarRow},
                                                     {QStringLiteral("key"), day.value(QStringLiteral("key"))},
                                                     {QStringLiteral("on"), !day.value(QStringLiteral("on")).toBool()}});
    return true;
}

QString PreferencesModel::groupBadge(const QString &group) const {
    for (const Row &r : m_rows) {
        if (r.group == group)
            return r.groupBadge;
    }
    return QString();
}

QString PreferencesModel::groupDescription(const QString &group) const {
    for (const Row &r : m_rows) {
        if (r.group == group)
            return r.groupDescription;
    }
    return QString();
}

// General → Board's rows of the daemon (preferences_board.go bindBoard):
// Show the Board, then Keep cases for, a number of days per state. Their
// texts, values and whether they can be changed are the bridge's.
void PreferencesModel::buildBoardPage(QList<Row> &rows) const {
    const Catalog &tr = *m_catalog;
    // Board (preferences_board.go, the texts board.DefaultStyleSetting and
    // StartModeSetting): Board View and Open at Launch, the settings keys,
    // among the daemon's rows of the board bridge (buildBoard: Show the
    // Board before them, Keep cases for after them). The triage is the AI
    // page's (buildTriage), as in GTK.
    {
        const QString board = tr.t(QStringLiteral("Board"));
        // Show the Board comes first; the rest follows Open at Launch.
        QList<Row> after;
        buildBoard(after, board);
        if (!after.isEmpty() && after.first().id == QLatin1String(prefrow::BoardShow))
            rows << after.takeFirst();
        const QString lastUsed = tr.c(QStringLiteral("board setting"), QStringLiteral("Last Used"));
        Row style;
        style.id = QString::fromLatin1(prefrow::BoardDefaultStyle);
        style.group = board;
        style.title = tr.t(QStringLiteral("Board View"));
        style.kind = QStringLiteral("choice");
        style.options = {lastUsed, tr.c(QStringLiteral("board style"), QStringLiteral("List")),
                         tr.c(QStringLiteral("board style"), QStringLiteral("Columns")), tr.t(QStringLiteral("Today"))};
        style.value = choiceIndex(boardStyles, m_settings->boardDefaultStyle());
        rows << style;
        Row start;
        start.id = QString::fromLatin1(prefrow::BoardStartMode);
        start.group = board;
        start.title = tr.t(QStringLiteral("Open at Launch"));
        start.kind = QStringLiteral("choice");
        start.options = {tr.t(QStringLiteral("Mail")), board, tr.t(QStringLiteral("Calendar")), lastUsed};
        start.value = choiceIndex(startModes, m_settings->boardStartMode());
        rows << start;
        rows << after;
    }
}

void PreferencesModel::buildBoard(QList<Row> &rows, const QString &group) const {
    if (!m_board.value(QStringLiteral("shown")).toBool())
        return;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QVariantMap show = m_board.value(QStringLiteral("show")).toMap();
    {
        Row r;
        r.id = QString::fromLatin1(prefrow::BoardShow);
        r.boardRow = QStringLiteral("show");
        r.group = group;
        r.title = str(show, "title");
        r.subtitle = str(show, "subtitle");
        r.kind = QStringLiteral("toggle");
        r.value = show.value(QStringLiteral("on")).toBool();
        r.enabled = show.value(QStringLiteral("enabled")).toBool();
        rows << r;
    }

    const QVariantMap windows = m_board.value(QStringLiteral("windows")).toMap();
    const bool enabled = windows.value(QStringLiteral("enabled")).toBool();
    const QVariantList list = windows.value(QStringLiteral("rows")).toList();
    for (const QVariant &v : list) {
        const QVariantMap in = v.toMap();
        Row r;
        r.id = QString::fromLatin1(prefrow::BoardWindowPrefix) + str(in, "state");
        r.boardRow = QStringLiteral("window:") + str(in, "state");
        r.group = str(windows, "title");
        r.groupDescription = str(windows, "description");
        r.title = str(in, "title");
        r.subtitle = str(in, "subtitle");
        r.kind = QStringLiteral("number");
        r.value = in.value(QStringLiteral("value")).toInt();
        r.minimum = in.value(QStringLiteral("min")).toInt();
        r.maximum = in.value(QStringLiteral("max")).toInt();
        r.enabled = enabled;
        rows << r;
    }
}

// GTK's AI page (preferences.blp ai_page) for what this client has:
// About You, Suggested by the Assistant, then Board, the triage. The
// Assistant group between them is not here (no assistant menu nor panel).
// Nothing before the board bridge published (the samples: nothing).
// GTK's AI page: About You (with Suggested by the Assistant), Assistant,
// Board.
void PreferencesModel::buildAi(QList<Row> &rows) const {
    const bool board = m_board.value(QStringLiteral("shown")).toBool();
    if (board)
        buildAboutYou(rows);
    buildAssistant(rows);
    if (board)
        buildTriage(rows);
}

// preferences.go assistantGroupFor and bindAssistant, as the Assistant
// menu publishes them (assistant_prefs.go): Assistant Uses, Show the
// Assistant Menu, Open In, Model (In App's alone), then Set Up the
// Assistant… while nothing is set up (the rows dimmed above it).
void PreferencesModel::buildAssistant(QList<Row> &rows) const {
    if (!m_assistant.value(QStringLiteral("shown")).toBool())
        return;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QString group = str(m_assistant, "title");
    const QString description = str(m_assistant, "description");
    const auto base = [&](const char *id, const char *bridgeRow, const QVariantMap &in) {
        Row r;
        r.id = QString::fromLatin1(id);
        r.assistantRow = QString::fromLatin1(bridgeRow);
        r.group = group;
        r.groupDescription = description;
        r.title = str(in, "title");
        r.subtitle = str(in, "subtitle");
        r.enabled = in.value(QStringLiteral("enabled")).toBool();
        return r;
    };
    const auto choice = [&](const char *id, const char *bridgeRow, const QVariantMap &in) {
        if (!in.value(QStringLiteral("shown")).toBool())
            return;
        Row r = base(id, bridgeRow, in);
        r.kind = QStringLiteral("choice");
        r.options = in.value(QStringLiteral("options")).toStringList();
        for (const QVariant &v : in.value(QStringLiteral("usable")).toList())
            r.usable << v.toBool();
        // Assistant Uses: why an entry cannot be chosen (bindAssistantSource's
        // choiceListFactory: the insensitive entry's tooltip).
        r.problems = in.value(QStringLiteral("problems")).toStringList();
        r.value = in.value(QStringLiteral("index")).toInt();
        rows << r;
    };
    choice(prefrow::AssistantSource, "source", m_assistant.value(QStringLiteral("source")).toMap());
    {
        Row r = base(prefrow::AssistantMenu, "menu", m_assistant.value(QStringLiteral("menu")).toMap());
        r.kind = QStringLiteral("toggle");
        r.value = m_assistant.value(QStringLiteral("menu")).toMap().value(QStringLiteral("on")).toBool();
        rows << r;
    }
    choice(prefrow::AssistantTarget, "target", m_assistant.value(QStringLiteral("target")).toMap());
    // Model: while In App is chosen (Claude Code's models).
    choice(prefrow::AssistantModel, "model", m_assistant.value(QStringLiteral("model")).toMap());
    const QVariantMap setUp = m_assistant.value(QStringLiteral("setUp")).toMap();
    if (setUp.value(QStringLiteral("shown")).toBool()) {
        Row r;
        r.id = QString::fromLatin1(prefrow::AssistantSetUp);
        r.group = group;
        r.groupDescription = description;
        r.title = str(setUp, "label");
        r.kind = QStringLiteral("action");
        r.actionLabel = r.title;
        rows << r;
    }
}

int PreferencesModel::stepChoice(const Row &row, int delta) {
    const int from = row.value.toInt();
    const int last = int(row.options.size()) - 1;
    const int dir = delta > 0 ? 1 : -1;
    int at = from;
    int left = delta > 0 ? delta : -delta;
    for (int i = from + dir; i >= 0 && i <= last && left > 0; i += dir) {
        if (i < row.usable.size() && !row.usable.at(i))
            continue;
        at = i;
        --left;
    }
    return at;
}

// A row of the Assistant menu: the change goes to it, whose answer
// (published again, also when refused) the row then shows.
bool PreferencesModel::writeAssistant(const Row &row, const QVariant &value) {
    QVariantMap args{{QStringLiteral("row"), row.assistantRow}};
    if (row.kind == QLatin1String("choice")) {
        const int i = int(value.toLongLong());
        if (i == row.value.toInt() || i < 0 || i >= row.options.size()
            || (i < row.usable.size() && !row.usable.at(i)))
            return false;
        args.insert(QStringLiteral("value"), i);
    } else {
        const bool on = value.toBool();
        if (on == row.value.toBool())
            return false;
        args.insert(QStringLiteral("on"), on);
    }
    emit assistantAction(QStringLiteral("prefsSet"), args);
    return true;
}

// preferences_profile.go profileGroup: I Write As, the user's text, a
// note per mail and Jira account, Send the Profile to Apps over MCP, all
// dimmed until the profile is read; then the proposals, each with Save
// (Enter), Edit… and Dismiss. The texts and values are the bridge's
// (board_profile.go); a text row's field is the window's.
void PreferencesModel::buildAboutYou(QList<Row> &rows) const {
    const QVariantMap about = m_board.value(QStringLiteral("about")).toMap();
    if (!about.value(QStringLiteral("shown")).toBool())
        return;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QString group = str(about, "title");
    const QString description = str(about, "description");
    const bool enabled = about.value(QStringLiteral("enabled")).toBool();
    const auto base = [&](const QString &id, const QString &bridgeRow) {
        Row r;
        r.id = id;
        r.boardRow = bridgeRow;
        r.group = group;
        r.groupDescription = description;
        r.enabled = enabled;
        return r;
    };
    {
        const QVariantMap in = about.value(QStringLiteral("gender")).toMap();
        Row r = base(QString::fromLatin1(prefrow::AboutGender), QStringLiteral("gender"));
        r.title = str(in, "title");
        r.kind = QStringLiteral("choice");
        r.options = in.value(QStringLiteral("options")).toStringList();
        for (const QVariant &v : in.value(QStringLiteral("values")).toList())
            r.optionValues << QString::number(v.toInt());
        r.value = in.value(QStringLiteral("index")).toInt();
        r.enabled = enabled && in.value(QStringLiteral("enabled")).toBool();
        rows << r;
    }
    const QString edit = str(about, "edit");
    const auto text = [&](const QString &id, const QVariantMap &in) {
        Row r = base(id, str(in, "field"));
        r.title = str(in, "title");
        r.subtitle = str(in, "subtitle");
        r.kind = QStringLiteral("text");
        r.value = str(in, "text");
        r.placeholder = str(in, "placeholder");
        r.counter = str(in, "counter");
        r.limit = in.value(QStringLiteral("limit")).toInt();
        r.actionLabel = edit;
        r.buttons = {QStringLiteral("button")};
        rows << r;
    };
    text(QString::fromLatin1(prefrow::AboutText), about.value(QStringLiteral("text")).toMap());
    for (const QVariant &v : about.value(QStringLiteral("notes")).toList()) {
        const QVariantMap in = v.toMap();
        const QString field = str(in, "field");
        text(QLatin1String(prefrow::AboutNotePrefix) + field.mid(field.indexOf(QLatin1Char(':')) + 1), in);
    }
    {
        const QVariantMap in = about.value(QStringLiteral("share")).toMap();
        Row r = base(QString::fromLatin1(prefrow::AboutShare), QStringLiteral("share"));
        r.title = str(in, "title");
        r.subtitle = str(in, "subtitle");
        r.kind = QStringLiteral("toggle");
        r.value = in.value(QStringLiteral("on")).toBool();
        r.enabled = enabled && in.value(QStringLiteral("enabled")).toBool();
        rows << r;
    }

    const QVariantMap pending = about.value(QStringLiteral("pending")).toMap();
    const QVariantMap labels{{QStringLiteral("save"), pending.value(QStringLiteral("save"))},
                             {QStringLiteral("edit"), pending.value(QStringLiteral("edit"))},
                             {QStringLiteral("dismiss"), pending.value(QStringLiteral("dismiss"))},
                             {QStringLiteral("heading"), pending.value(QStringLiteral("proposalTitle"))},
                             {QStringLiteral("cancel"), pending.value(QStringLiteral("cancel"))}};
    for (const QVariant &v : pending.value(QStringLiteral("rows")).toList()) {
        const QVariantMap in = v.toMap();
        Row r;
        r.proposal = str(in, "id");
        r.id = QLatin1String(prefrow::ProposalPrefix) + r.proposal;
        r.group = str(pending, "title");
        r.title = str(in, "text");
        r.subtitle = str(in, "subtitle");
        r.kind = QStringLiteral("proposal");
        r.value = r.title;
        r.limit = in.value(QStringLiteral("limit")).toInt();
        r.actionLabel = str(pending, "save");
        r.labels = labels;
        rows << r;
    }
}

// preferences.go bindBoardTriage, with the triage offered: the group Board
// with why it cannot run now under its title; the consent, Model, Triage
// These Accounts (its line, then a switch per account), automatic triage,
// its interval and daily cap, Status and the tokens of the last 24 hours.
// Their texts, values and whether they can be changed are the bridge's
// (board_prefs.go).
void PreferencesModel::buildTriage(QList<Row> &rows) const {
    const QVariantMap triage = m_board.value(QStringLiteral("triage")).toMap();
    if (!triage.value(QStringLiteral("shown")).toBool())
        return;
    const auto str = [](const QVariantMap &m, const char *key) { return m.value(QLatin1String(key)).toString(); };
    const QString group = str(triage, "title");
    const QString description = str(triage, "description");
    const auto base = [&](const QString &id, const QString &bridgeRow, const QString &title) {
        Row r;
        r.id = id;
        r.boardRow = bridgeRow;
        r.group = group;
        r.groupDescription = description;
        r.title = title;
        return r;
    };
    const auto toggle = [&](const char *id, const char *bridgeRow, const QVariantMap &in) {
        Row r = base(QString::fromLatin1(id), QString::fromLatin1(bridgeRow), str(in, "title"));
        r.subtitle = str(in, "subtitle");
        r.kind = QStringLiteral("toggle");
        r.value = in.value(QStringLiteral("on")).toBool();
        r.enabled = in.value(QStringLiteral("enabled")).toBool();
        rows << r;
    };
    const auto choice = [&](const char *id, const char *bridgeRow, const QVariantMap &in) {
        // Hidden: the board's Model over an AI provider account, whose
        // dialog in Integrations chooses it (bindProviderModel).
        if (in.value(QStringLiteral("hidden")).toBool())
            return;
        Row r = base(QString::fromLatin1(id), QString::fromLatin1(bridgeRow), str(in, "title"));
        r.kind = QStringLiteral("choice");
        // Over ChatGPT: why Codex's catalogue is missing.
        r.subtitle = str(in, "subtitle");
        r.options = in.value(QStringLiteral("options")).toStringList();
        for (const QVariant &v : in.value(QStringLiteral("values")).toList())
            r.optionValues << QString::number(v.toInt());
        r.value = in.value(QStringLiteral("index")).toInt();
        r.enabled = in.value(QStringLiteral("enabled")).toBool();
        rows << r;
    };
    const auto info = [&](const char *id, const QString &title, const QString &value, const QString &subtitle) {
        Row r = base(QString::fromLatin1(id), QString(), title);
        r.kind = QStringLiteral("info");
        r.value = value;
        r.subtitle = subtitle;
        rows << r;
    };

    toggle(prefrow::BoardTriageConsent, "triageConsent", triage.value(QStringLiteral("consent")).toMap());
    choice(prefrow::BoardTriageModel, "triageModel", triage.value(QStringLiteral("model")).toMap());
    {
        // The expander of GTK as its line and its switches, always open.
        const QVariantMap accounts = triage.value(QStringLiteral("accounts")).toMap();
        const bool enabled = accounts.value(QStringLiteral("enabled")).toBool();
        info(prefrow::BoardTriageAccounts, str(accounts, "title"), QString(), str(accounts, "subtitle"));
        rows.last().enabled = enabled;
        for (const QVariant &v : accounts.value(QStringLiteral("rows")).toList()) {
            const QVariantMap in = v.toMap();
            const QString id = str(in, "id");
            Row r = base(QLatin1String(prefrow::BoardTriageAccountPrefix) + id, QStringLiteral("triageAccount:") + id,
                         str(in, "title"));
            r.kind = QStringLiteral("toggle");
            r.value = in.value(QStringLiteral("on")).toBool();
            r.enabled = enabled;
            rows << r;
        }
    }
    toggle(prefrow::BoardAutoTriage, "autoTriage", triage.value(QStringLiteral("auto")).toMap());
    choice(prefrow::BoardTriageInterval, "triageInterval", triage.value(QStringLiteral("interval")).toMap());
    choice(prefrow::BoardTriageDaily, "triageDaily", triage.value(QStringLiteral("daily")).toMap());
    info(prefrow::BoardTriageStatus, str(triage, "statusTitle"), str(triage, "status"), QString());
    const QVariantMap usage = triage.value(QStringLiteral("usage")).toMap();
    if (usage.value(QStringLiteral("shown")).toBool())
        info(prefrow::BoardTriageUsage, str(usage, "title"), str(usage, "value"), str(usage, "detail"));
}

bool PreferencesModel::typeText(const QString &rowId, const QString &text) {
    const Row *r = find(rowId);
    if (!r || !r->enabled || r->kind != QLatin1String("text"))
        return false;
    emit boardAction(QStringLiteral("profileType"), {{QStringLiteral("row"), r->boardRow}, {QStringLiteral("text"), text}});
    return true;
}

bool PreferencesModel::leaveText(const QString &rowId) {
    const Row *r = find(rowId);
    if (!r || r->kind != QLatin1String("text"))
        return false;
    emit boardAction(QStringLiteral("profileFlush"), {{QStringLiteral("row"), r->boardRow}});
    return true;
}

bool PreferencesModel::editProposal(const QString &rowId, const QString &text) {
    const Row *r = find(rowId);
    return r && resolve(*r, true, true, text);
}

bool PreferencesModel::dismissProposal(const QString &rowId) {
    const Row *r = find(rowId);
    return r && resolve(*r, false, false, QString());
}

// A proposal saved (with the user's text when edited) or dismissed: the
// bridge's answer drops its row.
bool PreferencesModel::resolve(const Row &row, bool accept, bool edited, const QString &text) {
    if (row.kind != QLatin1String("proposal") || !row.enabled)
        return false;
    QVariantMap args{{QStringLiteral("id"), row.proposal}, {QStringLiteral("accept"), accept}};
    if (edited) {
        args.insert(QStringLiteral("edited"), true);
        args.insert(QStringLiteral("text"), text);
    }
    emit boardAction(QStringLiteral("profileResolve"), args);
    return true;
}

// A row of the board bridge: the change goes to it, whose answer
// (published again, also when refused) the row then shows.
bool PreferencesModel::writeBoard(const Row &row, const QVariant &value) {
    QVariantMap args{{QStringLiteral("row"), row.boardRow}};
    if (row.kind == QLatin1String("choice")) {
        const int i = int(value.toLongLong());
        if (i == row.value.toInt() || i < 0 || i >= row.optionValues.size())
            return false;
        args.insert(QStringLiteral("value"), row.optionValues.at(i).toInt());
    } else if (row.kind == QLatin1String("number")) {
        const int v = int(qBound(qint64(row.minimum), qint64(value.toLongLong()), qint64(row.maximum)));
        if (v == row.value.toInt())
            return false;
        args.insert(QStringLiteral("value"), v);
    } else {
        const bool on = value.toBool();
        if (on == row.value.toBool())
            return false;
        args.insert(QStringLiteral("on"), on);
    }
    emit boardAction(QStringLiteral("prefsSet"), args);
    return true;
}

// A row of the Calendar page: the change goes to the bridge, whose
// answer (published again, also when refused) the row then shows.
bool PreferencesModel::writeCalendar(const Row &row, const QVariant &value) {
    QVariantMap args{{QStringLiteral("accountId"), row.calendarAccount}, {QStringLiteral("row"), row.calendarRow}};
    if (row.kind == QLatin1String("choice")) {
        const int i = int(value.toLongLong());
        if (i == row.value.toInt() || i < 0 || i >= row.optionValues.size())
            return false;
        args.insert(QStringLiteral("value"), row.optionValues.at(i));
    } else {
        const bool on = value.toBool();
        if (on == row.value.toBool())
            return false;
        if (!row.key.isEmpty())
            args.insert(QStringLiteral("key"), row.key);
        args.insert(QStringLiteral("on"), on);
    }
    emit calendarAction(QStringLiteral("prefsSet"), args);
    return true;
}

// Routes one checked value to where the row's key lives; true when the
// value differed from what the row showed.
bool PreferencesModel::write(const Row &row, const QVariant &value) {
    // A rule's switch: the bridge turns it on or off (and asks first for
    // one that sends mail); the row follows its page.
    if (row.kind == QLatin1String("rule")) {
        const bool on = value.toBool();
        if (on == row.value.toBool())
            return false;
        emit rulesAction(QStringLiteral("toggle"), {{QStringLiteral("id"), row.ruleId}, {QStringLiteral("on"), on}});
        return true;
    }
    // Sync Contacts and a book's switch: the bridge shows the change at
    // once and takes it back when the daemon refuses it.
    if (!row.contactsAccount.isEmpty() || !row.contactsBook.isEmpty()) {
        const bool on = value.toBool();
        if (row.kind != QLatin1String("toggle") || on == row.value.toBool())
            return false;
        if (!row.contactsBook.isEmpty())
            emit contactsAction(QStringLiteral("prefsVisible"), {{QStringLiteral("id"), row.contactsBook}, {QStringLiteral("on"), on}});
        else
            emit contactsAction(QStringLiteral("prefsSync"), {{QStringLiteral("accountId"), row.contactsAccount}, {QStringLiteral("on"), on}});
        return true;
    }
    // Sync's switches Board, Settings and Tasks: the sync group's
    // setScopes.
    if (row.id == QLatin1String(prefrow::SyncScopeBoard) || row.id == QLatin1String(prefrow::SyncScopeSettings) ||
        row.id == QLatin1String(prefrow::SyncScopeTasks)) {
        const bool on = value.toBool();
        if (on == row.value.toBool())
            return false;
        const QString action = row.id == QLatin1String(prefrow::SyncScopeBoard)      ? QStringLiteral("scopeBoard")
                               : row.id == QLatin1String(prefrow::SyncScopeSettings) ? QStringLiteral("scopeSettings")
                                                                                     : QStringLiteral("scopeTasks");
        emit syncAction(action, {{QStringLiteral("on"), on}});
        return true;
    }
    if (row.calendar)
        return writeCalendar(row, value);
    if (!row.boardRow.isEmpty())
        return writeBoard(row, value);
    if (!row.assistantRow.isEmpty())
        return writeAssistant(row, value);
    const QString &id = row.id;
    if (row.kind == QLatin1String("number")) {
        const int v = int(qBound(qint64(row.minimum), qint64(value.toLongLong()), qint64(row.maximum)));
        if (v == row.value.toInt())
            return false;
        if (id == QLatin1String(prefrow::MarkReadDelay))
            m_settings->setMarkReadDelay(v);
        else
            return false;
        return true;
    }
    if (row.kind == QLatin1String("choice")) {
        const int i = int(value.toLongLong());
        if (i == row.value.toInt())
            return false;
        // Sync's web storage account: the sync group's choice.
        if (id == QLatin1String(prefrow::SyncStorage)) {
            if (i < 0 || i >= row.optionValues.size())
                return false;
            emit syncAction(QStringLiteral("chooseStorage"), {{QStringLiteral("id"), row.optionValues.at(i)}});
            return true;
        }
        if (id == QLatin1String(prefrow::BoardDefaultStyle))
            m_settings->setBoardDefaultStyle(QString::fromLatin1(boardStyles[i]));
        else if (id == QLatin1String(prefrow::BoardStartMode))
            m_settings->setBoardStartMode(QString::fromLatin1(startModes[i]));
        else if (id == QLatin1String(prefrow::SuggestScope))
            m_settings->setContactsSuggestScope(QString::fromLatin1(suggestScopes[i]));
        else if (id == QLatin1String(prefrow::ActionDisplay))
            m_settings->setActionDisplay(QString::fromLatin1(i == 1 ? Settings::ActionDisplayIcons
                                                                    : Settings::ActionDisplayText));
        else if (id == QLatin1String(prefrow::CheckInterval))
            m_daemon->setSyncInterval(i);
        else if (id == QLatin1String(prefrow::OfflineDays))
            m_daemon->setOfflineDays(i);
        else if (id == QLatin1String(prefrow::AttachmentDays))
            m_daemon->setAttachmentDays(i);
        else if (id == QLatin1String(prefrow::RemoteImages))
            m_daemon->setRemoteContent(i);
        else
            return false;
        return true;
    }
    const bool on = value.toBool();
    if (on == row.value.toBool())
        return false;
    if (row.kind == QLatin1String("account")) {
        // CalDAV and a web storage have no switch (integrations.Row).
        if (!row.offersSwitch)
            return false;
        m_accounts->setEnabled(row.accountId, on);
        return true;
    }
    if (id == QLatin1String(prefrow::ConfirmDelete))
        m_settings->setConfirmDelete(on);
    else if (id == QLatin1String(prefrow::UniformMessageFont))
        m_settings->setUniformMessageFont(on);
    else if (id == QLatin1String(prefrow::DesktopNotifications))
        m_settings->setDesktopNotifications(on);
    else if (id == QLatin1String(prefrow::NotificationSound))
        m_settings->setNotificationSound(on);
    else if (id == QLatin1String(prefrow::UnifiedInbox))
        m_settings->setUnifiedInbox(on);
    else if (id == QLatin1String(prefrow::GroupByConversation))
        m_settings->setGroupByConversation(on);
    else if (id == QLatin1String(prefrow::ChatHtml))
        m_settings->setConversationChatHtml(on);
    else if (id == QLatin1String(prefrow::ChatTruncateMine))
        m_settings->setConversationChatTruncateMine(on);
    else if (id == QLatin1String(prefrow::ChatTruncateOthers))
        m_settings->setConversationChatTruncateOthers(on);
    else if (id == QLatin1String(prefrow::NeverStoreAttachments))
        m_daemon->setNeverStoreAttachments(on);
    else if (id == QLatin1String(prefrow::CompressStore))
        m_daemon->setCompressStore(on);
    else if (id.startsWith(QLatin1String(prefrow::McpPrefix)) && m_mcp)
        m_mcp->set(id.mid(int(qstrlen(prefrow::McpPrefix))), on);
    else
        return false;
    return true;
}

} // namespace malachi
