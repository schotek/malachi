// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the flow of ui/internal/accountwizard: wizard.go (New, NewEdit,
// NewEditSignIn, RequestPassword, onNext, onTest, runTest, showResults,
// onEdit, onAdd), oauth.go (the daemon's sign-in in the browser),
// linked.go (accounts signed in on the desktop, the GNOME Online Accounts
// hint), trust.go (trusting a refused certificate) and services.go (the
// calendar and the contacts of a new Microsoft 365 account). The rules and
// texts are accountwizardrules.h; this is the state machine a QML sheet
// binds to, without logic of its own.
//
// The pages are the GTK assistant's navigation tags (identity, servers,
// goa, oauth, testing) with their stacks resolved into one Page: the
// identity page while account.discover runs is Discovering, the oauth page
// is SignIn, SignInWaiting or SignInUnavailable, the testing page Testing
// (a call in flight: test, add or save) or Results; Done once the account
// was added or saved. back() pops a page as the navigation's Back does;
// it is refused where GTK's page holds (waiting for the browser) and while
// the account is being stored.
//
// Every call is the wizard's own: a reply that comes after the page moved
// on (another call since, back(), cancel()) is dropped, as the Go op
// counter drops it. A sign-in the daemon holds for the wizard is
// cancelled when the wizard is cancelled or destroyed, also when
// account.oauthStart answers only after that.
//
// Mail accounts only. The Jira assistant is JiraWizardFlow
// (core/jirawizardflow.h), opened beside this one as Go opens NewJira and
// NewJiraEdit: accountEditor, jiraEditor and signInRoute
// (accountwizardrules.h) say which assistant an account or a sign-in
// needs. The eWay-CRM and CalDAV assistants are stage Q4.
#pragma once

#include "core/accountservices.h"
#include "core/accountwizardrules.h"

#include <QDateTime>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <optional>

namespace malachi {

class AccountWizard;
class RpcClient;

// One endpoint's rows on the Servers page and its row on the results page.
class WizardEndpoint : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString host READ host WRITE setHost NOTIFY changed)
    Q_PROPERTY(int port READ port WRITE setPort NOTIFY changed)
    // An index into AccountWizard.securityChoices; changing it swaps a
    // default port for the new mode's default.
    Q_PROPERTY(int securityIndex READ securityIndex WRITE setSecurityIndex NOTIFY changed)
    Q_PROPERTY(QString username READ username WRITE setUsername NOTIFY changed)
    Q_PROPERTY(bool hostError READ hostError NOTIFY changed)
    Q_PROPERTY(bool usernameError READ usernameError NOTIFY changed)
    // The pinned certificate row: shown while the rows send a pin.
    Q_PROPERTY(bool pinVisible READ pinVisible NOTIFY changed)
    Q_PROPERTY(QString pinFingerprint READ pinFingerprint NOTIFY changed)
    // The results row: a GTK symbolic icon name and the subtitle (plain).
    Q_PROPERTY(QString resultIcon READ resultIcon NOTIFY changed)
    Q_PROPERTY(QString resultText READ resultText NOTIFY changed)
    // "Trust Certificate…" on the results row.
    Q_PROPERTY(bool trustOffered READ trustOffered NOTIFY changed)

public:
    WizardEndpoint(AccountWizard *wizard, accountwizard::Endpoint kind);

    QString host() const { return m_host; }
    int port() const { return m_port; }
    int securityIndex() const { return accountwizard::indexOfSecurity(m_security); }
    QString username() const { return m_username; }
    bool hostError() const { return m_hostError; }
    bool usernameError() const { return m_usernameError; }
    bool pinVisible() const { return !read().certificateSha256.isEmpty(); }
    QString pinFingerprint() const;
    QString resultIcon() const { return m_resultIcon; }
    QString resultText() const { return m_resultText; }
    bool trustOffered() const { return m_buttonsShown && m_offer.has_value(); }

    void setHost(const QString &host);
    void setPort(int port);
    void setSecurityIndex(int index);
    void setUsername(const QString &username);

    // "Trust Certificate…": the wizard's question about this certificate.
    Q_INVOKABLE void trust();
    // "Forget" on the pinned certificate row.
    Q_INVOKABLE void forget();

    // The rows as the wizard sends them; the pin only while they still
    // describe the server it was trusted for.
    accountwizard::ServerFields read() const;

signals:
    void changed();

private:
    friend class AccountWizard;

    void apply(const std::optional<ServerConfig> &server);

    AccountWizard *m_wizard;
    accountwizard::Endpoint m_kind;
    QString m_host;
    int m_port = 0;
    QString m_security;
    QString m_username;
    bool m_hostError = false;
    bool m_usernameError = false;
    std::optional<ServerConfig> m_pinned;
    std::optional<accountwizard::TrustOffer> m_offer;
    bool m_buttonsShown = false;
    QString m_resultIcon;
    QString m_resultText;
};

class AccountWizard : public QObject {
    Q_OBJECT

    Q_PROPERTY(Page page READ page NOTIFY changed)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY changed)
    Q_PROPERTY(bool editing READ editing NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)

    // The identity page.
    Q_PROPERTY(QString displayName READ displayName WRITE setDisplayName NOTIFY changed)
    Q_PROPERTY(QString email READ email WRITE setEmail NOTIFY changed)
    Q_PROPERTY(QString password READ password WRITE setPassword NOTIFY changed)
    Q_PROPERTY(bool emailError READ emailError NOTIFY changed)
    Q_PROPERTY(bool passwordError READ passwordError NOTIFY changed)
    // The banner above the rows; empty hides it.
    Q_PROPERTY(QString banner READ banner NOTIFY changed)
    Q_PROPERTY(bool emailEditable READ emailEditable NOTIFY changed)
    Q_PROPERTY(bool passwordVisible READ passwordVisible NOTIFY changed)
    Q_PROPERTY(QString passwordLabel READ passwordLabel NOTIFY changed)
    Q_PROPERTY(QString nextLabel READ nextLabel NOTIFY changed)
    // Accounts signed in on this computer: maps with title, email,
    // provider, configured and label (Use, or Added when configured).
    Q_PROPERTY(QVariantList linkedAccounts READ linkedAccounts NOTIFY changed)

    // The GNOME Online Accounts hint.
    Q_PROPERTY(QString onlineAccountsText READ onlineAccountsText NOTIFY changed)
    Q_PROPERTY(bool browserInsteadOffered READ browserInsteadOffered NOTIFY changed)
    Q_PROPERTY(bool rechecking READ rechecking NOTIFY changed)

    // The browser sign-in.
    Q_PROPERTY(QString signInText READ signInText NOTIFY changed)
    Q_PROPERTY(QString signInLabel READ signInLabel NOTIFY changed)
    Q_PROPERTY(bool signInBusy READ signInBusy NOTIFY changed)
    Q_PROPERTY(QString signInUnavailableText READ signInUnavailableText NOTIFY changed)
    Q_PROPERTY(bool appPasswordOffered READ appPasswordOffered NOTIFY changed)

    // "Also Sync from This Account": on the sign-in prompt, or for an
    // account of GNOME Online Accounts on the results page
    // (servicesOnResults). services: maps with title and on.
    Q_PROPERTY(bool servicesShown READ servicesShown NOTIFY changed)
    Q_PROPERTY(bool servicesOnResults READ servicesOnResults NOTIFY changed)
    Q_PROPERTY(QString servicesTitle READ servicesTitle NOTIFY changed)
    Q_PROPERTY(QString servicesNote READ servicesNote NOTIFY changed)
    Q_PROPERTY(QVariantList services READ services NOTIFY changed)
    Q_PROPERTY(QString mailOnlyLabel READ mailOnlyLabel NOTIFY changed)

    // The Servers page.
    Q_PROPERTY(QString accountName READ accountName WRITE setAccountName NOTIFY changed)
    Q_PROPERTY(QStringList securityChoices READ securityChoices CONSTANT)
    Q_PROPERTY(malachi::WizardEndpoint *imap READ imap CONSTANT)
    Q_PROPERTY(malachi::WizardEndpoint *smtp READ smtp CONSTANT)

    // The testing page.
    Q_PROPERTY(QString progressTitle READ progressTitle NOTIFY changed)
    Q_PROPERTY(QString resultsTitle READ resultsTitle NOTIFY changed)
    Q_PROPERTY(QString resultsIcon READ resultsIcon NOTIFY changed)
    Q_PROPERTY(QString resultsDescription READ resultsDescription NOTIFY changed)
    Q_PROPERTY(bool graphResultShown READ graphResultShown NOTIFY changed)
    Q_PROPERTY(QString graphResultIcon READ graphResultIcon NOTIFY changed)
    Q_PROPERTY(QString graphResultText READ graphResultText NOTIFY changed)
    Q_PROPERTY(bool editShown READ editShown NOTIFY changed)
    Q_PROPERTY(QString editLabel READ editLabel NOTIFY changed)
    Q_PROPERTY(bool retryShown READ retryShown NOTIFY changed)
    Q_PROPERTY(bool addAnywayShown READ addAnywayShown NOTIFY changed)
    // Omarchy's own: the server refused the sign-in; the results stay and
    // offer to change the password (changePassword).
    Q_PROPERTY(bool changePasswordShown READ changePasswordShown NOTIFY changed)
    Q_PROPERTY(QString changePasswordLabel READ changePasswordLabel NOTIFY changed)
    Q_PROPERTY(QString addAnywayLabel READ addAnywayLabel NOTIFY changed)
    Q_PROPERTY(bool addShown READ addShown NOTIFY changed)
    Q_PROPERTY(QString addLabel READ addLabel NOTIFY changed)

    // The question of "Trust Certificate…". trustDetails: maps with label,
    // value (the server's text; empty for a line of the label alone) and
    // monospace.
    Q_PROPERTY(bool trustQuestionOpen READ trustQuestionOpen NOTIFY changed)
    Q_PROPERTY(QString trustHeading READ trustHeading NOTIFY changed)
    Q_PROPERTY(QString trustBody READ trustBody NOTIFY changed)
    Q_PROPERTY(QString trustConfirmLabel READ trustConfirmLabel NOTIFY changed)
    Q_PROPERTY(QVariantList trustDetails READ trustDetails NOTIFY changed)

public:
    enum class Page {
        Identity,
        Discovering,
        OnlineAccounts,
        SignIn,
        SignInWaiting,
        SignInUnavailable,
        Servers,
        Testing,
        Results,
        Done,
    };
    Q_ENUM(Page)

    // The call budgets in milliseconds (wizard.go); tests shorten them.
    struct Timeouts {
        int discover = 15000;
        int test = 45000;
        int add = 30000;
        int oauthStart = 10000;
        int oauthWait = 75000; // the daemon answers pending after 60 s
        int rpc = 5000;        // account.linked, account.oauthCancel
    };

    // Opens a URL in the browser; false when it could not.
    using UrlOpener = std::function<bool(const QUrl &)>;
    // Opens the Online Accounts panel; false when it could not.
    using Launcher = std::function<bool()>;

    // `client` and `catalog` must outlive the wizard.
    AccountWizard(RpcClient *client, const Catalog *catalog, QObject *parent = nullptr);
    ~AccountWizard() override;

    // What opens the browser. Without one nothing is opened and the
    // wizard says the link could not be opened (the core has no GUI: the
    // app sets QDesktopServices::openUrl).
    void setUrlOpener(UrlOpener opener) { m_opener = std::move(opener); }
    // What opens Online Accounts; by default gnome-control-center.
    void setOnlineAccountsLauncher(Launcher launcher) { m_launcher = std::move(launcher); }
    void setTimeouts(const Timeouts &t) { m_timeouts = t; }
    void setLocale(const QLocale &locale) { m_locale = locale; }
    // The time the certificate's dates are shown against; now when unset.
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }

    // Call one of these once. startNew: "Add Account". startEdit: the
    // account's settings (NewEdit). startSignIn: an account of the
    // daemon's own sign-in signed in again (NewEditSignIn; any other
    // account gets startEdit).
    Q_INVOKABLE void startNew();
    void startEdit(const Account &account);
    void startSignIn(const Account &account);
    // After startEdit: the identity page asking for the password, reason
    // authRequired (none stored) or authFailed (refused); an account that
    // does not sign in with a password is left as it is.
    void requestPassword(ErrorCode reason);
    Q_INVOKABLE void requestPassword(int reason) { requestPassword(ErrorCode(reason)); }

    // The page's main button: Next, Test Connection, Sign In, Add / Save
    // (or Retry after a failed test).
    Q_INVOKABLE void next();
    Q_INVOKABLE void back();
    // Closes the wizard; a sign-in the daemon holds is cancelled.
    Q_INVOKABLE void cancel();

    Q_INVOKABLE void useLinked(int index);
    Q_INVOKABLE void openOnlineAccounts();
    Q_INVOKABLE void recheckOnlineAccounts();
    // "Use the Browser Instead" on the Online Accounts hint.
    Q_INVOKABLE void useBrowserInstead();

    Q_INVOKABLE void signIn();
    // "Open the Browser Again".
    Q_INVOKABLE void openBrowser();
    Q_INVOKABLE void cancelSignIn();
    // "Use an App Password Instead".
    Q_INVOKABLE void useAppPassword();
    Q_INVOKABLE void setServiceOn(int index, bool on);
    // "Try Again with Mail Only".
    Q_INVOKABLE void mailOnly();

    Q_INVOKABLE void test();
    Q_INVOKABLE void retry();
    // "Edit Servers", or "Sign In Again" after a refused browser sign-in.
    Q_INVOKABLE void edit();
    // "Change Password" after a refused sign-in: the first page with the
    // password marked; the servers and a trusted certificate stay.
    Q_INVOKABLE void changePassword();
    // "Add Account" / "Save", and "Add Anyway" / "Save Anyway".
    Q_INVOKABLE void add();

    // endpoint: 0 IMAP, 1 SMTP.
    Q_INVOKABLE void askTrust(int endpoint);
    Q_INVOKABLE void trustCertificate();
    Q_INVOKABLE void cancelTrust();
    Q_INVOKABLE void forgetCertificate(int endpoint);

    Page page() const;
    bool canGoBack() const;
    bool editing() const { return m_editing.has_value(); }
    QString title() const;

    QString displayName() const { return m_displayName; }
    QString email() const { return m_email; }
    QString password() const { return m_password; }
    void setDisplayName(const QString &v);
    void setEmail(const QString &v);
    void setPassword(const QString &v);
    bool emailError() const { return m_emailError; }
    bool passwordError() const { return m_passwordError; }
    QString banner() const { return m_banner; }
    bool emailEditable() const { return !(editing() && m_linkedCfg); }
    bool passwordVisible() const { return emailEditable(); }
    QString passwordLabel() const;
    QString nextLabel() const;
    QVariantList linkedAccounts() const;

    QString onlineAccountsText() const { return m_goaText; }
    bool browserInsteadOffered() const { return m_goaDiscovery.oauthAlt.has_value(); }
    bool rechecking() const { return m_rechecking; }

    QString signInText() const;
    QString signInLabel() const;
    bool signInBusy() const { return m_signInBusy; }
    QString signInUnavailableText() const;
    bool appPasswordOffered() const { return m_oauth.passwordAlt.has_value(); }

    bool servicesShown() const { return servicesView().has_value(); }
    bool servicesOnResults() const { return m_servicesOnTest; }
    QString servicesTitle() const;
    QString servicesNote() const;
    QVariantList services() const;
    QString mailOnlyLabel() const;

    QString accountName() const { return m_accountName; }
    void setAccountName(const QString &v);
    QStringList securityChoices() const { return accountwizard::securityLabels(*m_tr); }
    WizardEndpoint *imap() { return &m_imap; }
    WizardEndpoint *smtp() { return &m_smtp; }

    QString progressTitle() const { return m_progressTitle; }
    QString resultsTitle() const { return m_resultsTitle; }
    QString resultsIcon() const { return m_resultsIcon; }
    QString resultsDescription() const { return m_resultsDescription; }
    bool graphResultShown() const { return m_graphShown; }
    QString graphResultIcon() const { return m_graphIcon; }
    QString graphResultText() const { return m_graphText; }
    bool editShown() const { return m_buttonsShown && (!m_linkedCfg || m_signInAgain); }
    QString editLabel() const;
    bool retryShown() const { return m_buttonsShown && m_outcome == accountwizard::Outcome::Failed; }
    bool addAnywayShown() const { return retryShown(); }
    bool changePasswordShown() const {
        return m_buttonsShown && m_outcome == accountwizard::Outcome::AuthFailed && !m_linkedCfg;
    }
    // TRANSLATORS: the account assistant's button after the server refused the sign-in.
    QString changePasswordLabel() const { return m_tr->t(QStringLiteral("Change _Password")); }
    QString addAnywayLabel() const;
    bool addShown() const { return m_buttonsShown && m_outcome == accountwizard::Outcome::Ok; }
    QString addLabel() const;

    bool trustQuestionOpen() const { return m_trust.has_value(); }
    QString trustHeading() const { return m_trust ? m_trust->heading : QString(); }
    QString trustBody() const { return m_trust ? m_trust->body : QString(); }
    QString trustConfirmLabel() const { return m_trust ? m_trust->confirm : QString(); }
    QVariantList trustDetails() const;

    // The configuration the last account.test ran with.
    AccountInput tested() const { return m_tested; }
    // The configuration account.add or account.update stored (finished).
    AccountInput saved() const { return m_saved; }

signals:
    void changed();
    // A passing message (plain text).
    void toast(const QString &text);
    // The password field is what to fix: the sheet gives it the keyboard.
    void passwordWanted();
    void emailWanted();
    // account.add or account.update succeeded; the wizard is done.
    void finished(const QString &accountId);
    // The wizard closed: finished, or cancelled.
    void closed();

private:
    friend class WizardEndpoint;

    enum class Tag { Identity, Servers, Goa, OAuth, Testing };
    enum class OAuthStack { Prompt, Waiting, Unavailable };

    struct OAuthState {
        QString name; // the provider's name for the texts, never the daemon's
        std::optional<AccountInput> config;
        std::optional<AccountInput> passwordAlt;
        QString session;
        QString authUrl;
        bool complete = false;
    };

    accountwizard::Identity identity() const;
    QDateTime now() const;
    void setStack(const QList<Tag> &tags);
    void push(Tag tag);
    void popTo(Tag tag);
    Tag top() const { return m_stack.isEmpty() ? Tag::Identity : m_stack.last(); }
    bool oauthShown() const { return top() == Tag::OAuth; }

    void loadLinked(std::function<void(const QList<LinkedAccount> &)> then);
    void useLinkedAccount(const LinkedAccount &l);
    void startLinked(const AccountInput &config);
    void showGoaHint(const signin::Discovery &d, const QString &providerName);

    void showOAuthPrompt(const QString &provider, const std::optional<AccountInput> &config,
                         const std::optional<AccountInput> &passwordAlt);
    void waitOAuth();
    void oauthComplete(const AccountInput &config);
    void oauthFailed(const CallError &error);
    void cancelSession();
    void cancelSessionId(const QString &id);
    void launch(const QString &url);
    void showOAuthUnavailable();
    void continueWithAppPassword();
    void signInAgain();

    std::optional<accountservices::View> servicesView() const;
    void offerServicesForSignIn(const std::optional<AccountInput> &config);
    void offerServicesForLinked(const AccountInput &config);
    void clearServices();
    void servicesSignInFailed();
    AccountInput withServicesForAdd(const AccountInput &config) const;

    void askPassword(ErrorCode reason);
    bool requirePassword(const QString &banner);
    void clearIdentityMarks();
    void applyConfig(const AccountInput &config);
    AccountInput assembleConfig() const;
    Credentials credentials() const;
    void runTest();
    void showResults(const AccountTestResult &result, const CallError &error);
    void hideButtons();
    void showButtons(accountwizard::Outcome outcome);

    QPointer<RpcClient> m_client;
    const Catalog *m_tr;
    QLocale m_locale;
    std::function<QDateTime()> m_clock;
    UrlOpener m_opener;
    Launcher m_launcher;
    Timeouts m_timeouts;

    std::optional<Account> m_editing;
    bool m_signInOnly = false;
    QList<Tag> m_stack{Tag::Identity};
    OAuthStack m_oauthStack = OAuthStack::Prompt;
    bool m_discovering = false;
    bool m_testing = false; // the testing page shows its progress
    bool m_saving = false;
    bool m_done = false;
    bool m_closed = false;
    int m_op = 0;

    QString m_displayName;
    QString m_email;
    QString m_password;
    bool m_emailError = false;
    bool m_passwordError = false;
    QString m_banner;
    QList<LinkedAccount> m_linked;

    std::optional<AccountInput> m_linkedCfg;
    signin::Discovery m_goaDiscovery;
    QString m_goaText;
    bool m_rechecking = false;
    OAuthState m_oauth;
    bool m_signInBusy = false;
    accountservices::Choice m_services;
    bool m_servicesOnTest = false;
    std::optional<AccountInput> m_appPassword;
    bool m_signInAgain = false;
    AccountInput m_tested;
    AccountInput m_saved;

    QString m_accountName;
    WizardEndpoint m_imap;
    WizardEndpoint m_smtp;

    QString m_progressTitle;
    QString m_resultsTitle;
    QString m_resultsIcon;
    QString m_resultsDescription;
    // The address the servers on show were found or guessed for (a new
    // account, password path); "" otherwise.
    QString m_serversEmail;
    bool m_graphShown = false;
    QString m_graphIcon;
    QString m_graphText;
    bool m_buttonsShown = false;
    accountwizard::Outcome m_outcome = accountwizard::Outcome::Failed;

    std::optional<accountwizard::TrustQuestion> m_trust;
    int m_trustOp = 0;
};

} // namespace malachi
