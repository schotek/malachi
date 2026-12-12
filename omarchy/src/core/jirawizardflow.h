// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/accountwizard/jira_flow.go (jiraFlow) with
// jira_flow_test.go, and of the page tags of
// ui/internal/accountwizard/jira.go (jiraPageTags, jiraPageOfTag). Swift:
// macos/Sources/MalachiCore/Controllers/JiraWizardController.swift. The
// pages, texts and rules are core/jirawizard.h; this is the state
// machine a QML sheet binds to, without logic of its own: Go's callbacks
// are properties with their change signals, emitted where Go calls the
// callback.
//
// The assistant that adds a Jira account (kind jira): the site
// (account.detectSite), the credentials (checked by account.listSpaces,
// which also lists the spaces with an estimate of their issues) and the
// spaces with the offline window and "Only Issues Involving Me"
// (account.add). Editing an account (its token only, startEdit) opens on
// the credentials page, tries the new token with account.listSpaces and
// saves the unchanged configuration with it through account.update, so a
// refused token never replaces the stored one.
//
// What opens it is the caller's, as in Go: an account whose editor is
// accountwizard::Editor::Jira, a sign-in route JiraToken, or jiraEditor
// (core/accountwizardrules.h) telling the settings from the token.
//
// Every call is the assistant's own: a reply that comes after back(),
// another call or close() is dropped (Go's op counter). Nothing typed here
// is logged; the token leaves only in Credentials, sent trimmed, and is
// forgotten on close().
#pragma once

#include "core/accountwizardrules.h"
#include "core/jirawizard.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <optional>

namespace malachi {

class RpcClient;

class JiraWizardFlow : public QObject {
    Q_OBJECT

    // The page stack (jirawizard::Page values as ints); the last one is
    // the visible page, `page`, with its navigation tag pageTag.
    Q_PROPERTY(QVariantList pages READ pagesVariant NOTIFY pagesChanged)
    Q_PROPERTY(int page READ pageIndex NOTIFY pagesChanged)
    Q_PROPERTY(QString pageTag READ pageTag NOTIFY pagesChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY pagesChanged)
    Q_PROPERTY(bool editing READ editing NOTIFY pagesChanged)
    Q_PROPERTY(bool loginEditable READ loginEditable NOTIFY pagesChanged)
    Q_PROPERTY(QString title READ title NOTIFY pagesChanged)

    // A call runs, with its progress text; the visible page waits for it.
    // Back stays usable and drops its reply.
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString progress READ progress NOTIFY busyChanged)

    // The site page. siteOk enables Next; siteProblem is the text under the
    // field; detected the text once the site answered (plain text: the
    // site's title).
    Q_PROPERTY(QString site READ site WRITE setSite NOTIFY siteChanged)
    Q_PROPERTY(bool siteOk READ siteOk NOTIFY siteCheckChanged)
    Q_PROPERTY(QString siteProblem READ siteProblem NOTIFY siteCheckChanged)
    Q_PROPERTY(QString detected READ detected NOTIFY detectedChanged)
    Q_PROPERTY(QString siteBanner READ siteBanner NOTIFY bannerChanged)

    // The credentials page, for the site's deployment.
    Q_PROPERTY(QString login READ login WRITE setLogin NOTIFY credentialsChanged)
    Q_PROPERTY(QString token READ token WRITE setToken NOTIFY credentialsChanged)
    Q_PROPERTY(bool showsLogin READ showsLogin NOTIFY credentialPageChanged)
    Q_PROPERTY(QString loginLabel READ loginLabel NOTIFY credentialPageChanged)
    Q_PROPERTY(QString tokenLabel READ tokenLabel NOTIFY credentialPageChanged)
    Q_PROPERTY(QString credentialsHelp READ credentialsHelp NOTIFY credentialPageChanged)
    // "Create API Token…" (with its mnemonic); empty: no such button.
    Q_PROPERTY(QString helpButton READ helpButton NOTIFY credentialPageChanged)
    Q_PROPERTY(QString credentialsBanner READ credentialsBanner NOTIFY bannerChanged)

    // The spaces page. spaces: maps with id, title, count (plain text,
    // empty when not counted), serviceDesk and selected, in the daemon's
    // order.
    Q_PROPERTY(QVariantList spaces READ spacesVariant NOTIFY spacesChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY spacesChanged)
    Q_PROPERTY(QString spacesProblem READ spacesProblem NOTIFY spacesProblemChanged)
    Q_PROPERTY(QString spacesBanner READ spacesBanner NOTIFY bannerChanged)
    // The account's address on a Data Center site that hides it.
    Q_PROPERTY(bool emailShown READ emailShown NOTIFY emailFieldChanged)
    Q_PROPERTY(QString email READ email WRITE setEmail NOTIFY emailFieldChanged)
    Q_PROPERTY(bool onlyMine READ onlyMine WRITE setOnlyMine NOTIFY optionsChanged)
    // An index into offlineLabels (jirawizard::offlineChoices).
    Q_PROPERTY(int offlineIndex READ offlineIndex WRITE setOfflineIndex NOTIFY optionsChanged)
    Q_PROPERTY(QStringList offlineLabels READ offlineLabels CONSTANT)

    // The fields to flag (Field flags), one by one.
    Q_PROPERTY(int problems READ problems NOTIFY problemsChanged)
    Q_PROPERTY(bool siteError READ siteError NOTIFY problemsChanged)
    Q_PROPERTY(bool loginError READ loginError NOTIFY problemsChanged)
    Q_PROPERTY(bool tokenError READ tokenError NOTIFY problemsChanged)
    Q_PROPERTY(bool emailError READ emailError NOTIFY problemsChanged)

    // The fixed texts (jirawizard::WizardStrings) and the page titles.
    Q_PROPERTY(QString siteTitle READ siteTitle CONSTANT)
    Q_PROPERTY(QString siteDescription READ siteDescription CONSTANT)
    Q_PROPERTY(QString siteAddressLabel READ siteAddressLabel CONSTANT)
    Q_PROPERTY(QString sitePlaceholder READ sitePlaceholder CONSTANT)
    Q_PROPERTY(QString signInTitle READ signInTitle CONSTANT)
    Q_PROPERTY(QString spacesTitle READ spacesTitle CONSTANT)
    Q_PROPERTY(QString spacesDescription READ spacesDescription CONSTANT)
    Q_PROPERTY(QString noSpacesText READ noSpacesText CONSTANT)
    Q_PROPERTY(QString onlyMineLabel READ onlyMineLabel CONSTANT)
    Q_PROPERTY(QString onlyMineSubtitle READ onlyMineSubtitle CONSTANT)
    Q_PROPERTY(QString keepOfflineLabel READ keepOfflineLabel CONSTANT)
    Q_PROPERTY(QString keepOfflineSubtitle READ keepOfflineSubtitle CONSTANT)
    Q_PROPERTY(QString emailLabel READ emailLabel CONSTANT)

public:
    // jiraField: a field that can be flagged and focused.
    enum Field {
        SiteField = 1,
        LoginField = 2,
        TokenField = 4,
        EmailField = 8, // the account's address on a Data Center site that hides it
    };
    Q_ENUM(Field)

    // The call budgets in milliseconds (docs/api.md §4.1): account.detectSite
    // asks the address a few anonymous questions; account.listSpaces signs
    // in and lists, and counts, the spaces; account.add and account.update
    // as for a mail account (the keyring may prompt).
    struct Timeouts {
        int detectSite = 15000;
        int listSpaces = 45000;
        int add = 30000;
    };

    // Opens a URL in the browser; false when it could not
    // (AccountWizard::UrlOpener).
    using UrlOpener = std::function<bool(const QUrl &)>;

    // `client` and `catalog` must outlive the assistant.
    JiraWizardFlow(RpcClient *client, const Catalog *catalog, QObject *parent = nullptr);
    ~JiraWizardFlow() override;

    // The navigation tags of the pages ("site", "credentials", "spaces").
    static QString tagOf(jirawizard::Page page);
    // The page of a tag; false for one that is not a page of this
    // assistant.
    static bool pageOfTag(const QString &tag, jirawizard::Page *out);

    // What opens the token page. Without one nothing is opened and a
    // toast says the link could not be opened (the app sets
    // QDesktopServices::openUrl, as for AccountWizard).
    void setUrlOpener(UrlOpener opener) { m_opener = std::move(opener); }
    void setTimeouts(const Timeouts &t) { m_timeouts = t; }
    Timeouts timeouts() const { return m_timeouts; }

    // Call one of these once. startNew: "Add Jira Account". startEdit: the
    // token of `account` (NewJiraEdit), reason the notify.authRequired
    // reason that led here (authRequired or authFailed; 0 when not known),
    // which the credentials page's banner names with the token flagged.
    Q_INVOKABLE void startNew();
    void startEdit(const Account &account, ErrorCode reason = ErrorCode(0));
    // The same reason later, while the assistant is open; ignored when
    // adding.
    void requestToken(ErrorCode reason);
    Q_INVOKABLE void requestToken(int reason) { requestToken(ErrorCode(reason)); }

    // The visible page's button: look the site up, check the credentials
    // and list the spaces (or save the token when editing), add the
    // account.
    Q_INVOKABLE void next();
    // The header's Back: pops the visible page; a call under way is
    // dropped.
    Q_INVOKABLE void back();
    // The assistant went away: every late reply is dropped from now on,
    // the typed token is forgotten.
    Q_INVOKABLE void close();
    // "Create API Token…" (Jira Cloud only).
    Q_INVOKABLE void openTokenHelp();

    Q_INVOKABLE void setCredentials(const QString &login, const QString &token);
    Q_INVOKABLE void setSpace(const QString &id, bool on);
    // A page's title in its header, and its button (with its mnemonic):
    // Next, Save when editing, Add Account on the spaces.
    Q_INVOKABLE QString pageTitle(int page) const;
    Q_INVOKABLE QString nextLabel(int page) const;

    QVariantList pagesVariant() const;
    QList<jirawizard::Page> pages() const { return m_pages; }
    jirawizard::Page top() const { return m_pages.last(); }
    int pageIndex() const { return int(top()); }
    QString pageTag() const { return tagOf(top()); }
    bool canGoBack() const { return m_pages.size() > 1; }
    bool editing() const { return m_editing.has_value(); }
    bool loginEditable() const { return !editing(); }
    QString title() const;
    bool closed() const { return m_closed; }

    bool busy() const { return !m_progress.isEmpty(); }
    QString progress() const { return m_progress; }

    QString site() const { return m_siteInput; }
    void setSite(const QString &raw);
    bool siteOk() const { return m_siteCheck.ok; }
    QString siteProblem() const { return m_siteCheck.problem; }
    QString detected() const { return m_detected; }
    // What account.detectSite found for the typed address; the account's
    // site when editing.
    std::optional<AccountDetectSiteResult> foundSite() const { return m_site; }
    // The deployment the pages are for: the found site's, Jira Cloud
    // before one was found.
    QString deployment() const;
    QString banner(jirawizard::Page page) const { return m_banners[int(page)]; }
    QString siteBanner() const { return banner(jirawizard::Page::Site); }
    QString credentialsBanner() const { return banner(jirawizard::Page::Credentials); }
    QString spacesBanner() const { return banner(jirawizard::Page::Spaces); }

    QString login() const { return m_login; }
    QString token() const { return m_token; }
    void setLogin(const QString &v) { setCredentials(v, m_token); }
    void setToken(const QString &v) { setCredentials(m_login, v); }
    jirawizard::CredentialPage credentialPage() const;
    bool showsLogin() const { return credentialPage().showsLogin; }
    QString loginLabel() const { return credentialPage().loginLabel; }
    QString tokenLabel() const { return credentialPage().tokenLabel; }
    QString credentialsHelp() const { return credentialPage().help; }
    QString helpButton() const { return credentialPage().helpButton; }

    QList<jirawizard::SpaceRow> spaceRows() const { return m_rows; }
    QVariantList spacesVariant() const;
    // The ids of the chosen spaces.
    QSet<QString> selected() const { return m_selected; }
    int selectedCount() const { return int(m_selected.size()); }
    QList<Space> listedSpaces() const { return m_spaces; }
    // Who account.listSpaces signed in as.
    std::optional<SiteUser> user() const { return m_user; }
    QString spacesProblem() const { return m_spacesProblem; }
    bool emailShown() const { return m_needsEmail; }
    QString email() const { return m_email; }
    void setEmail(const QString &v);
    bool onlyMine() const { return m_onlyMine; }
    void setOnlyMine(bool on);
    int offlineDays() const { return m_offlineDays; }
    int offlineIndex() const { return jirawizard::indexOfOfflineDays(m_offlineDays); }
    // The offline window's choice; the estimates on the spaces page count
    // the issues of the window, so a new window asks for them again.
    void setOfflineIndex(int index);
    QStringList offlineLabels() const { return jirawizard::offlineChoiceLabels(*m_tr); }

    int problems() const { return m_problems; }
    bool siteError() const { return m_problems & SiteField; }
    bool loginError() const { return m_problems & LoginField; }
    bool tokenError() const { return m_problems & TokenField; }
    bool emailError() const { return m_problems & EmailField; }

    QString siteTitle() const { return m_texts.siteTitle; }
    QString siteDescription() const { return m_texts.siteDescription; }
    QString siteAddressLabel() const { return m_texts.siteAddress; }
    QString sitePlaceholder() const { return QString::fromLatin1(jirawizard::SitePlaceholder); }
    QString signInTitle() const { return pageTitle(int(jirawizard::Page::Credentials)); }
    QString spacesTitle() const { return m_texts.spacesTitle; }
    QString spacesDescription() const { return m_texts.spacesDescription; }
    QString noSpacesText() const { return m_texts.noSpaces; }
    QString onlyMineLabel() const { return m_texts.onlyMine; }
    QString onlyMineSubtitle() const { return m_texts.onlyMineSubtitle; }
    QString keepOfflineLabel() const { return m_texts.keepOffline; }
    QString keepOfflineSubtitle() const { return m_texts.keepOfflineSubtitle; }
    QString emailLabel() const;

    // The configuration account.add or account.update stored (finished).
    AccountInput saved() const { return m_saved; }

signals:
    void pagesChanged();
    void busyChanged();
    void siteChanged();
    // Emitted with every check of the site field, also an unchanged one.
    void siteCheckChanged();
    void detectedChanged();
    void credentialsChanged();
    void credentialPageChanged();
    // The rows or the choice changed.
    void spacesChanged();
    // account.listSpaces delivered (or the estimates were dropped for a
    // recount): the rows are new, with the ids chosen (Go's onSpaces).
    void spacesListed();
    void spacesProblemChanged();
    void emailFieldChanged();
    void optionsChanged();
    // A page's banner was set; empty hides it.
    void bannerChanged(int page, const QString &text);
    void problemsChanged();
    // The sheet gives the field (Field) the keyboard.
    void focusWanted(int field);
    // A passing message (plain text).
    void toast(const QString &text);
    // account.add or account.update succeeded; the sheet closes.
    void finished(const QString &accountId);

private:
    void start();
    void showTokenRequest();
    void push(jirawizard::Page page);
    void popTo(jirawizard::Page page);
    void emitPages();
    void setBusy(const QString &text);
    void setBanner(jirawizard::Page page, const QString &text);
    void setSiteCheck(const jirawizard::SiteCheck &check);
    void setDetected(const QString &text);
    void flag(int fields);
    void clear(Field field);
    void focus(Field field) { emit focusWanted(field); }
    QString trimmedToken() const { return m_token.trimmed(); }
    Credentials credentials() const;
    jirawizard::Setup setup(const AccountDetectSiteResult &site) const;
    void fail(jirawizard::Step step, const CallError &error);
    void failClass(jirawizard::Step step, jirawizard::ErrorClass cls, const CallError *error);
    QString bannerOf(const jirawizard::Failure &failure, const CallError *error) const;
    void showSpaces();

    void detect();
    void detectedSite(const CallResult &r);
    int credentialsProblems() const;
    void showCredentialsProblems(int fields);
    void loadSpaces();
    void refreshCounts();
    void listSpaces(const AccountDetectSiteResult &site, bool refresh);
    void spacesLoaded(const AccountListSpacesResult &res, const AccountDetectSiteResult &site, bool refresh);
    void add();
    void save();
    void store(const AccountInput &config, const QString &progress);

    QPointer<RpcClient> m_client;
    const Catalog *m_tr;
    UrlOpener m_opener;
    Timeouts m_timeouts;
    jirawizard::WizardStrings m_texts;

    // The account whose token is replaced; none when adding one.
    std::optional<Account> m_editing;
    AccountInput m_editingConfig;
    QList<jirawizard::Page> m_pages{jirawizard::Page::Site};
    bool m_closed = false;
    bool m_started = false;
    // Bumped per call and by back() so stale replies bail out.
    int m_op = 0;
    QString m_progress;

    QString m_siteInput;
    jirawizard::SiteCheck m_siteCheck;
    QString m_detected;
    std::optional<AccountDetectSiteResult> m_site;
    QString m_login;
    QString m_token;
    QString m_email;
    std::optional<SiteUser> m_user;
    QList<Space> m_spaces;
    QList<jirawizard::SpaceRow> m_rows;
    QSet<QString> m_selected;
    bool m_onlyMine = false;
    int m_offlineDays = DefaultJiraOfflineDays;
    bool m_needsEmail = false;
    QString m_spacesProblem;
    // The site spaces were listed for: a space id means nothing on another
    // site, so the choice starts over there.
    QString m_spacesSite;
    int m_problems = 0;
    QString m_banners[3];
    // requestToken's reason, shown by start; 0 for none.
    ErrorCode m_tokenRequest = ErrorCode(0);
    AccountInput m_saved;
};

} // namespace malachi
