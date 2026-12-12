// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/settings.go with settings_test.go (Swift:
// macos/Sources/MalachiCore/Jira, JiraSettings and JiraPattern; the
// pattern checker is core/jirapattern.h).
//
// The settings of a Jira account are one page: the site (read only, with
// the button that replaces the token), the spaces, the synchronisation,
// the folders with the statuses that count as closed, what a notification
// e-mail of the site does, and how comments posted by bots are cleaned.
// The page opens with account.listSpaces (the stored token), which lists
// the spaces and the statuses to choose from; when that fails the page
// still edits what is stored. Save is account.update with empty
// credentials, which keeps the token.
//
// SettingsForm holds the edited copy; apply turns it into the
// configuration to save. The daemon validates everything again: what is
// checked here is immediate feedback.
//
// The Go functions take an api.AccountConfig; here the configuration is
// an AccountInput, whose "jira" block is read with jiraConfigOf and
// written back with what this client does not know kept (JiraConfig.rest).
// Every string from the site is cleaned (jira::clean) before it is shown,
// and shown as plain text.
//
// What settings.go calls of jira.go and wizard.go is not carried here:
// the brand names, DeploymentName, SiteHost and truncate are
// core/jiratexts.h; SpaceTitle, ApproxCount, SpaceRow, SpaceRows,
// SpacesProblem, the offline window's choices, MaxNameBytes and the
// token's label (CredentialFields) are core/jirawizard.h.
#pragma once

#include "core/apiaccounts.h"
#include "core/apijira.h"
#include "core/apimessages.h"
#include "core/catalog.h"
#include "core/jirapattern.h"
#include "core/jirawizard.h"
#include "core/listjira.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace malachi {
namespace jirasettings {

// What the page offers to add with one click while the lists lack them:
// the integration that mirrors comments between two Jira sites, and the
// technical line it puts under the comment's header. Data, not
// translated.
inline constexpr char SuggestedBotName[] = "Issue Sync – Synchronization for Jira";
inline constexpr char SuggestedMetadataFilter[] = "^Remote comment create date:.*$";

// The shortest bot name the page accepts: the daemon looks for a name of
// three characters or more inside an author's name, and takes a shorter
// one only when it is the whole name.
inline constexpr int MinBotNameRunes = 3;

// --- the texts ---------------------------------------------------------------

// jira.SettingsStrings: the fixed texts of the settings page.
struct SettingsStrings {
    QString title;
    QString siteTitle, siteAddress, accountName, signedInAs, replaceToken;
    QString spacesTitle, spacesDescription, noSpaces;
    QString syncTitle, keepOffline, keepOfflineSubtitle;
    QString onlyMine, onlyMineSubtitle, showEvents;
    QString foldersTitle, closedStatuses, closedStatusesSubtitle;
    QString notificationTitle, notificationMode, senders, sendersSubtitle;
    QString botsTitle;
    QString botNames, botNamesSubtitle;
    QString hiddenLines, hiddenLinesSubtitle;
    QString namePrefixes, namePrefixesSubtitle;
    QString add, remove;
    QString loading, saving;

    // Every text by the name of its member (Go's field, lower camel case),
    // in the order above.
    QList<QPair<QString, QString>> fields() const;
};

SettingsStrings settingsTexts(const Catalog &tr);

// --- the site ----------------------------------------------------------------

// jira.SiteInfo: the read-only part of the page.
struct SiteInfo {
    QString address;    // the site's URL
    QString deployment; // its brand name ("Jira Cloud")
    // Who the account signs in as: the user's name once account.listSpaces
    // told it, the login or the account's address before. userDetail is
    // the address under a name, empty when user is the address already.
    QString user;
    QString userDetail;
    QString tokenLabel; // the token of the deployment ("API Token")

    bool operator==(const SiteInfo &o) const {
        return address == o.address && deployment == o.deployment && user == o.user && userDetail == o.userDetail
               && tokenLabel == o.tokenLabel;
    }
    bool operator!=(const SiteInfo &o) const { return !(*this == o); }
};

// jira.SettingsSite: the site of an account; user is the one
// account.listSpaces signed in as, null while it is not known.
SiteInfo settingsSite(const AccountInput &config, const SiteUser *user, const Catalog &tr);

// --- the spaces --------------------------------------------------------------

// jira.SettingsSpaceRows: the spaces of account.listSpaces in the daemon's
// order, then the stored ones the listing lacks (a space the token no
// longer sees, or every stored space when the listing failed), so that
// nothing stored is dropped unseen. The rows are those of the assistant
// (jirawizard::spaceRows).
QList<jirawizard::SpaceRow> settingsSpaceRows(const QList<SpaceRef> &stored, const QList<Space> &listed, const Catalog &tr);

// jira.SetSpaceSelected: the chosen spaces after the check box of the
// space `id` changed, in the order of the rows, with the key and name of
// the listing where it has the space.
QList<SpaceRef> setSpaceSelected(const QList<SpaceRef> &selected, const QList<SpaceRef> &stored,
                                 const QList<Space> &listed, const QString &id, bool on);

// --- the views ---------------------------------------------------------------

// jira.VirtualFolders: the fixed views the page has a switch for, in the
// order of the sidebar, by their names (virtualfoldername).
QStringList virtualFolders();
// jira.FolderShown: the view is not among the disabled ones.
bool folderShown(const QStringList &disabled, const QString &view);
// jira.SetFolderShown: JiraConfig.disabledFolders after the switch of the
// view changed: the disabled views in the order of virtualFolders(), each
// once; empty when every view is shown.
QStringList setFolderShown(const QStringList &disabled, const QString &view, bool shown);

// --- the notification e-mails ------------------------------------------------

// jira.NotificationModes: the choices of what a notification e-mail does,
// in the order shown (names of notificationmail).
QStringList notificationModes();
QStringList notificationModeLabels(const Catalog &tr);
// The position in notificationModes() shown for a mode; the empty mode
// and one this client does not know are the first.
int indexOfNotificationMode(const QString &mode);
// The text under the mode: what hiding means; empty for the other modes.
QString notificationHint(const QString &mode, const Catalog &tr);
// The senders matter in this mode: not when notification e-mails are left
// alone.
bool sendersEditable(const QString &mode);
// What an empty list of senders stands for: "@" and the site's host for
// Jira Cloud, empty for Data Center, which has no default.
QString defaultSenders(const AccountInput &config);

// --- the closed statuses -----------------------------------------------------

// jira.StatusChoice: one check box of the picker: a name, which stands for
// every status of the site called so in its category.
struct StatusChoice {
    QString name;
    QStringList ids;
    bool selected = false;

    bool operator==(const StatusChoice &o) const { return name == o.name && ids == o.ids && selected == o.selected; }
    bool operator!=(const StatusChoice &o) const { return !(*this == o); }
};

// jira.StatusGroup: the statuses of a category, under its title and in its
// colour. category None is the group of the statuses without a known one.
struct StatusGroup {
    IssueStatusCategory category = IssueStatusCategory::None;
    QString title;
    listjira::StatusStyle style = listjira::StatusStyle::Plain;
    QList<StatusChoice> choices;

    bool operator==(const StatusGroup &o) const {
        return category == o.category && title == o.title && style == o.style && choices == o.choices;
    }
    bool operator!=(const StatusGroup &o) const { return !(*this == o); }
};

QString statusCategoryTitle(IssueStatusCategory category, const Catalog &tr);
// What an empty JiraConfig.closedStatuses stands for: the statuses of the
// category done.
QList<StatusRef> defaultClosedStatuses(const QList<IssueStatus> &statuses);
// The picker: the statuses of the site by category, one choice per name,
// and in the last group the stored ones the site does not list (all of
// them when the listing failed). While closed is empty the statuses of the
// category done are the selected ones. A group without statuses is left
// out.
QList<StatusGroup> statusGroups(const QList<IssueStatus> &statuses, const QList<StatusRef> &closed,
                                const Catalog &tr);
// JiraConfig.closedStatuses after the check box of `choice` changed.
// Ticking stores every status of the name. Empty, the default, when it
// names exactly the statuses of the category done, and also when nothing
// is left.
QList<StatusRef> setStatusSelected(const QList<IssueStatus> &statuses, const QList<StatusRef> &closed,
                                   const StatusChoice &choice, bool on);
// Why the chosen closed statuses cannot be saved; empty when they can.
QString statusesProblem(const QList<StatusRef> &closed, const Catalog &tr);

// --- the lists ---------------------------------------------------------------

// jira.ListKind: the lists of texts the page edits.
enum class ListKind {
    BotNames,        // JiraConfig.botNames
    MetadataFilters, // JiraConfig.metadataFilters
    AuthorPrefixes,  // JiraConfig.authorPrefixes
    Senders,         // JiraConfig.notificationSenders
};

// An entry as it is stored: without the spaces around it; a sender in
// lower case.
QString normaliseEntry(ListKind kind, const QString &raw);
// What two entries of a list are the same by: a pattern and a sender as
// they are, a name prefix ignoring case, and a bot name the way the daemon
// compares names (visible text, lower case, every dash a hyphen).
QString entryKey(ListKind kind, const QString &entry);
// A list as it is stored: every entry normalised, empty ones and
// repetitions left out.
QStringList normaliseList(ListKind kind, const QStringList &list);

// An entry of the senders: a bare address, or "@" and a host name.
bool validSender(const QString &s);
// A DNS name: labels of letters, digits and inner hyphens, at most 63
// bytes each and 253 together.
bool validHostName(const QString &h);

// jira.CheckEntry: entry is what to add, normalised; empty when there is
// nothing to add: the field is empty (problem empty too) or the entry
// cannot be added, and problem says why under the field.
struct EntryCheck {
    QString entry;
    QString problem;
};
EntryCheck checkEntry(ListKind kind, const QString &raw, const QStringList &have, const Catalog &tr);

// jira.Suggestion: an entry the page offers to add with one click.
struct Suggestion {
    QString value;
    QString label;

    bool operator==(const Suggestion &o) const { return value == o.value && label == o.label; }
    bool operator!=(const Suggestion &o) const { return !(*this == o); }
};
// The suggested bot name and pattern while their lists lack them and have
// room.
QList<Suggestion> suggestions(ListKind kind, const QStringList &have, const Catalog &tr);

// --- the form ----------------------------------------------------------------

// jira.SettingsForm: the edited copy of what the page changes.
struct SettingsForm {
    QString name;
    QList<SpaceRef> spaces;
    // The offline window as stored (0 = the default) until the user picks
    // one of jirawizard::offlineChoices().
    int offlineDays = 0;
    bool onlyMine = false;
    // "Show Status and Assignee Changes": not hideEvents.
    bool showEvents = true;
    QStringList disabledFolders;
    // Empty = those of the category done.
    QList<StatusRef> closedStatuses;
    // A name of notificationmail, never empty.
    QString notificationMail = QLatin1String(notificationmail::Sync);
    QStringList notificationSenders, botNames, metadataFilters, authorPrefixes;

    // The entries of a list.
    QStringList entries(ListKind kind) const;
    void setEntries(ListKind kind, const QStringList &list);

    // The configuration of account.update: `config`, the account as it is
    // stored, with what the form holds, normalised (texts trimmed,
    // repetitions and empty entries dropped, the default mode left out).
    // The connection and everything the page does not edit stay as they
    // are. A configuration of another kind comes back unchanged.
    AccountInput apply(const AccountInput &config) const;
    // Why the form cannot be saved; empty when it can.
    QString settingsProblem(const Catalog &tr) const;

    bool operator==(const SettingsForm &o) const;
    bool operator!=(const SettingsForm &o) const { return !(*this == o); }
};

// jira.NewSettingsForm: the form of an account as it is stored.
SettingsForm newSettingsForm(const AccountInput &config);

// jira.Changed: updated differs from old in what the daemon acts on.
// Configurations that say the same in different words are equal: the
// default written out or left out (the offline window, the mode), lists
// that differ in spaces, repetitions or, where the order means nothing,
// in order, and the names of spaces and statuses, which are for display.
bool changed(const AccountInput &old, const AccountInput &updated);

// jira.ShowOnBoard: the switch of the mobile clients' Jira settings (the
// cases of Jira issues on the Board). No desktop client offers it.
QString showOnBoard(const Catalog &tr);

} // namespace jirasettings
} // namespace malachi
