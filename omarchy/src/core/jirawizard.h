// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/wizard.go with wizard_test.go: the pages, texts
// and rules of the assistant that adds a Jira account (kind jira), and of
// its edit mode that replaces the token. Swift: the texts and rules of
// macos/Sources/MalachiCore/Jira/JiraWizard.swift. The flow is
// JiraWizardFlow (core/jirawizardflow.h).
//
// Three pages: the site (account.detectSite), the credentials (checked by
// account.listSpaces, which also lists the spaces) and the spaces with the
// offline window (account.add). Editing an account opens on the
// credentials page and saves with account.update.
//
// Everything the site sends (its title and version, the spaces' keys and
// names) is untrusted display text: it is cleaned for one line
// (jira::clean, core/jiratexts.h, which also has the brand names of the
// deployments) and shown as plain text only. Nothing here sees the token.
//
// These are the only implementations of wizard.go in the core: the
// settings of a Jira account (core/jirasettings.h) and its controller
// (core/jiraaccountcontroller.h) call the space rows, the offline window,
// the token's label (credentialFields) and failureOf here.
#pragma once

#include "core/apiaccounts.h"
#include "core/apijira.h"
#include "core/catalog.h"
#include "core/rpcclient.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace malachi::jirawizard {

// A page of the assistant, in order.
enum class Page { Site, Credentials, Spaces };

// A call of the assistant that can fail.
enum class Step {
    Detect, // account.detectSite, from the site page
    Spaces, // account.listSpaces, from the credentials page
    Save,   // account.add, or account.update when editing
};

// Where a Jira Cloud user creates an API token. Data Center has no such
// page: its personal access tokens are made in the user's profile on the
// site.
inline constexpr char TokenHelpUrl[] = "https://id.atlassian.com/manage-profile/security/api-tokens";

// The example in the empty site address field; not translated.
inline constexpr char SitePlaceholder[] = "example.atlassian.net";

// The daemon's limit of AccountConfig.name, in bytes of UTF-8.
inline constexpr int MaxNameBytes = 256;

// The fixed texts of the assistant (jira.WizardStrings).
struct WizardStrings {
    // The menu item (with a mnemonic) and the window's title.
    QString addMenu, title;
    // The site page: its title, the explanation, the field and the
    // progress while the site is looked up.
    QString siteTitle, siteDescription, siteAddress, lookingUp;
    // The spaces page: the progress while the spaces load, the title, the
    // explanation, the text of an empty list.
    QString loadingSpaces, spacesTitle, spacesDescription, noSpaces;
    // The switch that keeps only the user's issues, with its subtitle.
    QString onlyMine, onlyMineSubtitle;
    // The offline window's row, with its subtitle.
    QString keepOffline, keepOfflineSubtitle;
    // The progress of account.add and account.update.
    QString adding, saving;

    // Every member, in the order above (the test checks none is empty).
    QStringList all() const;
};
WizardStrings wizardTexts(const Catalog &tr);

// How the credentials page asks for the sign-in of a deployment: Jira
// Cloud wants the Atlassian account's e-mail address and an API token,
// Data Center a personal access token alone.
struct CredentialPage {
    // Whether the e-mail field is shown, and its label.
    bool showsLogin = false;
    QString loginLabel;
    // The label of the secret field, and where the token comes from.
    QString tokenLabel, help;
    // The button that opens helpUrl; both empty when the deployment has no
    // such page.
    QString helpButton, helpUrl;
    // The page's banner when a token is needed and none is stored.
    QString tokenPrompt;
    // The page's banner when the site refused the token.
    QString rejected;

    bool operator==(const CredentialPage &o) const {
        return showsLogin == o.showsLogin && loginLabel == o.loginLabel && tokenLabel == o.tokenLabel &&
               help == o.help && helpButton == o.helpButton && helpUrl == o.helpUrl &&
               tokenPrompt == o.tokenPrompt && rejected == o.rejected;
    }
    bool operator!=(const CredentialPage &o) const { return !(*this == o); }
};
// The credentials page of a deployment (a name of jiradeployment); an
// unknown one is treated as Data Center.
CredentialPage credentialFields(const QString &deployment, const Catalog &tr);

// A Data Center sign-in whose user the site gives no e-mail address: the
// assistant asks for it (the account's address). A Jira Cloud account's
// address is its login.
bool needsEmail(const QString &deployment, const SiteUser &user);

// What the site field allows: ok enables Next; problem is the text under
// the field, empty while the field is empty or fine.
struct SiteCheck {
    bool ok = false;
    QString problem;

    bool operator==(const SiteCheck &o) const { return ok == o.ok && problem == o.problem; }
    bool operator!=(const SiteCheck &o) const { return !(*this == o); }
};
// Checks what the user typed as the site's address before
// account.detectSite: a host ("acme.atlassian.net") or an http(s) URL, as
// Go's net/url reads it. The daemon checks the address again.
SiteCheck checkSiteInput(const QString &raw, const Catalog &tr);

// The text under the site field once account.detectSite answered: the
// site's title (its deployment's name when it has none), and for Data
// Center its version.
QString detected(const AccountDetectSiteResult &res, const Catalog &tr);

// The name of a new account: the site's title, else its host, else "Jira";
// at most MaxNameBytes.
QString defaultAccountName(const AccountDetectSiteResult &res);

// A space as the spaces page lists it: "KEY – Name", or whichever of the
// two it has.
QString spaceTitle(const Space &space);

// The estimate of a space's issues in the offline window (Space.issues);
// empty when the daemon did not count (-1, or any negative).
QString approxCount(int n, const Catalog &tr);

// One space of the spaces page: a check box with title and the estimate
// count (empty when not counted).
struct SpaceRow {
    QString id;
    QString title;
    QString count;
    bool serviceDesk = false;

    bool operator==(const SpaceRow &o) const {
        return id == o.id && title == o.title && count == o.count && serviceDesk == o.serviceDesk;
    }
    bool operator!=(const SpaceRow &o) const { return !(*this == o); }
};
// The spaces of account.listSpaces for the spaces page, in the daemon's
// order.
QList<SpaceRow> spaceRows(const QList<Space> &spaces, const Catalog &tr);

// Why the spaces page cannot add the account with `selected` spaces
// chosen; empty when it can.
QString spacesProblem(int selected, const Catalog &tr);

// The offline windows the assistant offers, in days: 1 week, 1 month, 3
// months, 1 year. There is no "Everything": a Jira account keeps at most
// MaxJiraOfflineDays.
const QList<int> &offlineChoices();
// The labels of offlineChoices, in order.
QStringList offlineChoiceLabels(const Catalog &tr);
// The position in offlineChoices shown for JiraConfig.offlineDays: 0 (or
// less) is the default window (DefaultJiraOfflineDays), any other value
// the nearest choice, a tie going to the shorter.
int indexOfOfflineDays(int days);

// What the assistant collected for a new account.
struct Setup {
    AccountDetectSiteResult site;
    // The Atlassian account's e-mail address (Jira Cloud), which is also
    // the account's address.
    QString login;
    // The account's address on Data Center: the signed-in user's
    // (account.listSpaces), or what the user typed when the site hides it.
    QString email;
    // The account's name; empty = defaultAccountName.
    QString name;
    // The chosen spaces, in the order shown.
    QList<Space> spaces;
    bool onlyMine = false;
    // The offline window; 0 = DefaultJiraOfflineDays.
    int offlineDays = 0;

    // The configuration of account.add (and of account.listSpaces, which
    // accepts it without spaces).
    AccountInput config() const;
};

// The errors of the assistant's calls by what the user can do about them.
enum class ErrorClass {
    Other,        // anything else, also no reply (disconnected, timed out)
    Invalid,      // invalidArgument: the daemon refused the input
    Server,       // serverError: the site answered, but not as Jira does
    Network,      // offline, networkError, serverTimeout
    TLS,          // tlsError
    AuthFailed,   // authFailed: the site refused the token
    AuthRequired, // authRequired: no token typed and none stored
    Conflict,     // conflict: an account for this site and address exists
};
// The class of an API error code; 0 (no API error) is Other.
ErrorClass classOf(ErrorCode code);
inline ErrorClass classOf(int code) { return classOf(static_cast<ErrorCode>(code)); }
// classOf for a failed call: Other unless the daemon answered with an
// error.
ErrorClass classify(const CallError &error);

// What the assistant does after a failed step: it shows `page` with
// `banner`. An empty banner means the client's general sentence for the
// error (reading::rpcErrorText) with `what`, the step's action.
struct Failure {
    Page page = Page::Site;
    QString banner;
    QString what;

    bool operator==(const Failure &o) const { return page == o.page && banner == o.banner && what == o.what; }
    bool operator!=(const Failure &o) const { return !(*this == o); }
};
// A failed step for a deployment; editing when the assistant edits an
// existing account (it saves from the credentials page).
Failure failureOf(Step step, ErrorClass cls, const QString &deployment, bool editing, const Catalog &tr);

} // namespace malachi::jirawizard
