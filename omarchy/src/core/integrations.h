// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/integrations/integrations.go (ShowsInAccounts,
// ShowsInIntegrations, Split, Page, FullOrder, RowFor with title,
// aiProvider, aiSubtitle, host, Badges; the icons and editors; Catalog,
// RegisterSwitchFor and Texts) with their tests, for Preferences →
// Integrations. The catalogue has the entries this client can add: Jira,
// CalDAV (the calendar bridge's Add CalDAV Calendar sheet), the web
// storage (CatalogWithStorage: the storage bridge's assistant,
// gobridge/storage.go) and the three AI providers. Not ported: the catalogue's eWay-CRM entry (this client
// has no CRM yet) and the
// local integrations as rows and catalogue entries (LocalRowFor,
// Offered): Claude Desktop and Claude Code are the two switches of the
// page's MCP group instead (README.md, deviations), and ChatGPT (Codex)
// is the Assistant's (gobridge/chatgpt.go, its row and entry in
// PreferencesModel::buildIntegrations from the Assistant's prefs).
//
// Everything a Row says is plain text from the daemon or a server.
#pragma once

#include "core/apitypes.h"
#include "core/catalog.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace malachi::integrations {

// A mail account (imap, the empty kind, graph): the Accounts page lists it.
bool showsInAccounts(const Account &account);
// Every other account: the Integrations page's.
bool showsInIntegrations(const Account &account);

// The mail accounts and the integrations, each in the order of accounts.
struct Split {
    QList<Account> mail;
    QList<Account> other;
};
Split split(const QList<Account> &accounts);

enum class Page { Accounts, Integrations };

// The order account.reorder gets when `page` was reordered to `order`:
// the mail accounts first, then the integrations; the reordered page's in
// `order` (unknown, other page's and repeated ids ignored, omitted ones
// after in their order in all), the other page's in their order in all.
// Every account of all once.
QStringList fullOrder(const QList<Account> &all, Page page, const QStringList &order);

// GTK symbolic icon names of the kinds; the window maps them to its own.
inline constexpr char MailIcon[] = "mail-unread-symbolic";
inline constexpr char JiraIcon[] = "checkbox-checked-symbolic";
inline constexpr char CalDAVIcon[] = "x-office-calendar-symbolic";
inline constexpr char EwayIcon[] = "x-office-address-book-symbolic";
inline constexpr char AIIcon[] = "malachi-assistant-symbolic";
inline constexpr char StorageIcon[] = "folder-remote-symbolic";

// What a row's Edit opens.
// Storage: the web storage assistant in its edit mode (gobridge/storage.go).
enum class Editor { None, MailWizard, Jira, CalendarPage, Eway, AI, Storage };

// An account's row on either page.
struct Row {
    QString id;
    AccountKind kind = AccountKind::Unknown;
    QString title;
    QString subtitle;
    QString icon;
    QString badge;            // the capsule after the name; empty for none
    bool offersSwitch = true; // the Enabled switch
    Editor editor = Editor::None;
    QString editLabel;  // the Edit button's tooltip
    QString removeBody; // the remove confirmation's body
};

// The row of an account. Title: the name as typed, else the Jira site's
// host, else the address (an AI provider account: its provider).
// Subtitle: the host of the Jira site, the CalDAV server or an AI
// provider's base URL, host and path of the eWay-CRM service, provider and
// model of an AI account, host and folder of a web storage
// ("cloud.example.com · Backups", "/" for the file root; the title is
// the host when the account has no name); else (and when the title is
// the host) the address.
Row rowFor(const Account &account, const Catalog &tr);

// This client's rows have no capsule: the line under the name starts with
// the service in words ("CalDAV Calendar · cloud.example.com",
// "Nextcloud · Folder Backups", "IMAP · jane@example.com"). What the
// title says already is left out.
QString serviceLine(const Account &account, const Catalog &tr);

// The icon of a kind (app/actionicons).
QString serviceGlyph(AccountKind kind);

// The host a row's subtitle shows; empty for a mail account.
QString host(const Account &account);

// The AI provider kinds (api.AIProvider).
inline constexpr char ProviderAnthropic[] = "anthropic";
inline constexpr char ProviderOpenAI[] = "openai";
inline constexpr char ProviderOpenAICompatible[] = "openaiCompatible";

// assistant.ProviderName: the name of a provider kind; an unknown one is
// an OpenAI-compatible server.
QString providerName(const QString &provider, const Catalog &tr);

// An entry of Available Services: an account kind to add (for an AI
// provider account also its provider). Plain texts; Jira is a brand.
struct Service {
    QString key; // "jira", "caldav", "storage", "ai:anthropic", … (Service.Key)
    AccountKind kind = AccountKind::Unknown;
    QString provider;
    QString name;
    QString description;
    QString badge; // "API key" on an AI provider; empty for a service
    QString icon;  // the GTK symbolic icon name (StorageIcon); may be empty
};
// The entries this client can add, in the order of the catalogue.
QList<Service> catalog(const Catalog &tr);

// Badges().ThisComputer: the capsule of what uses the apps on this
// computer (the Claude apps' switches).
QString thisComputerBadge(const Catalog &tr);

// ClaudeAppTexts.NotInstalled of a Claude app by its bridge id.
QString notInstalled(const QString &clientId, const Catalog &tr);

// RegisterSwitchFor: the Register with Claude switch of a Claude app for
// what the bridge last reported (known false while no report came: off,
// waiting); on while registered, flippable while registered or present,
// else insensitive saying the app is not installed.
struct RegisterSwitch {
    bool on = false;
    bool sensitive = false;
    QString subtitle;
};
RegisterSwitch registerSwitchFor(const QString &clientId, const QString &appName, bool known, bool present,
                                 bool registered, const Catalog &tr);

// The fixed texts of the page (Texts), and of the MCP group of the Claude
// apps' dialog (claude_integration.blp), which the page shows inline.
struct PageTexts {
    QString title;
    QString description;
    QString connectedTitle;
    QString availableTitle;
    QString emptyTitle;
    QString emptySubtitle;
    QString add;
    QString mcpTitle;
    QString mcpDescription;
};
PageTexts texts(const Catalog &tr);

} // namespace malachi::integrations
