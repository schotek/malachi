// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the account part of ui/internal/window/status.go (accountStatuses,
// accountDetail, sameAccounts, statusButtonLabel, statusButtonMnemonic,
// onStatusAction), of the banners of ui/internal/window/sync.go
// (showAuthRequired, hideAuthBanner, signInAgain, startBrowserSignIn,
// accountAuthBannerTitle, authBannerTitle, authBannerButton, editsPassword,
// oauthAuthBannerText, goaAuthBannerText, authBannerText, refreshCertBanner,
// certProblemAccount, certBannerText, editAccount). The banner of a Jira
// account is jira::authBannerText (ui/internal/jira AuthBannerText,
// core/jiratexts.h).
//
// What the window says about an account that needs the user: the sign-in
// banner after notify.authRequired, the certificate banner for the first
// enabled account whose server certificate was refused or has changed, and
// one row per account for the status popover with the action that helps.
// The sync line itself is syncstatus. Account names and the daemon's error
// details are plain text.
#pragma once

#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/certtrust.h"
#include "core/signin.h"
#include "core/syncstatus.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace malachi {

class Connection;
class Mailbox;
class RpcClient;

namespace accountbanner {

// No reason: Go's error code 0.
inline constexpr ErrorCode NoReason = ErrorCode(0);

// What the button of an account's row in the status popover does.
enum class StatusAction {
    None,
    Check,  // sync.trigger for the account (an icon)
    Retry,  // sync.trigger for the account ("Try Again")
    SignIn, // signInAgain, labelled by authBannerButton
    Edit,   // the account's editor ("Edit Account…")
};

// One account's row in the status popover.
struct AccountStatus {
    QString account;
    QString title;  // the account's row title; plain text
    QString detail; // one whole sentence, never pieced together
    StatusAction action = StatusAction::None;
    signin::Kind signIn = signin::Kind::Password;
    // Why SignIn is needed: the code of the error of the account's
    // authRequired state, NoReason when it has none.
    ErrorCode reason = NoReason;
    int failed = 0; // failedOutbox; above zero the row links to the outbox

    bool operator==(const AccountStatus &o) const {
        return account == o.account && title == o.title && detail == o.detail && action == o.action &&
               signIn == o.signIn && reason == o.reason && failed == o.failed;
    }
};

// The status popover's content: one entry per account, in account.list
// order, paused accounts included (an ai account only with a refused key).
// Whether an account is paused is decided by Account.enabled: pausing sends
// no notify.syncState, so a state that came before the pause is stale; one
// that says "disabled" came after it and gives the failed messages.
QList<AccountStatus> accountStatuses(const Catalog &tr, const QLocale &locale, const QHash<QString, SyncState> &states,
                                     const QList<Account> &accounts, const syncstatus::FolderName &folderName,
                                     const QDateTime &now);

// The sentence and the action of an enabled account in state s.
QString accountDetail(const Catalog &tr, const QLocale &locale, const QString &account, const SyncState &s,
                      const syncstatus::FolderName &folderName, const QDateTime &now, StatusAction *action);

// Whether rows built for the accounts in `order` still fit `list`.
bool sameAccounts(const QStringList &order, const QList<AccountStatus> &list);

// The label of the button that repairs an account; empty when there is
// nothing to repair (checking is an icon of its own). "_Edit Account…"
// carries a mnemonic (statusButtonMnemonic).
QString statusButtonLabel(const Catalog &tr, const AccountStatus &st);
bool statusButtonMnemonic(const AccountStatus &st);

// authBannerTitle for account kind `accountKind` (Unknown while the account
// is not listed): a Jira account names its token (jira::authBannerText).
QString accountAuthBannerTitle(const Catalog &tr, AccountKind accountKind, signin::Kind kind, ErrorCode reason,
                               const QString &account);
QString authBannerTitle(const Catalog &tr, signin::Kind kind, ErrorCode reason, const QString &account);
QString authBannerButton(const Catalog &tr, signin::Kind kind, ErrorCode reason);
// A password account whose password is missing (authRequired) or refused
// (authFailed): the button asks for it in the account's editor. A keyring
// failure is not the password's fault.
bool editsPassword(signin::Kind kind, ErrorCode reason);
QString oauthAuthBannerText(const Catalog &tr, ErrorCode reason, const QString &account);
QString goaAuthBannerText(const Catalog &tr, ErrorCode reason, const QString &account);
QString authBannerText(const Catalog &tr, ErrorCode reason, const QString &account);

// The first enabled account, in account order, whose state is a
// certificate problem (certtrust::fromSyncState); an account missing from
// the states uses the state of its account.list entry.
bool certProblemAccount(const QHash<QString, SyncState> &states, const QList<Account> &accounts, Account *account,
                        certtrust::Problem *problem);
QString certBannerText(const Catalog &tr, certtrust::Category category, const QString &account);

// Where signInAgain sends the user.
enum class SignInRoute {
    JiraToken,      // the Jira assistant asking for a new token (with the reason)
    EwayEditor,     // the eWay-CRM assistant in its edit mode
    AIKey,          // the AI provider account's dialog, replacing the key
    Password,       // the mail account's editor asking for the password (with the reason)
    Browser,        // the daemon's own sign-in: account.oauthStart, the page in the browser
    OnlineAccounts, // GNOME Online Accounts holds the sign-in
    Preferences,    // the preferences, where the account can be edited
};
// `account` is null while the account is not listed.
SignInRoute signInRoute(const Account *account, signin::Kind kind, ErrorCode reason);

// A label without its mnemonic marks ("_Edit Account…" is "Edit Account…",
// "__" is "_").
QString withoutMnemonic(const QString &label);

} // namespace accountbanner

// The banners and the status popover's rows of the window. Feed it the
// connection (notify.authRequired, notify.accountsChanged and
// notify.syncState) and the mailbox (accounts and sync states); it says
// what to show and asks, through its signals, for what the window opens.
class AccountBanners : public QObject {
    Q_OBJECT
    // Every banner to show, the sign-in banner first, then the certificate
    // banner: maps of kind ("auth" or "cert"), accountId, title, body
    // (always empty: the GTK banners are one sentence), actionLabel (without
    // mnemonic marks), mnemonic (the label had one), actionId ("signIn" or
    // "editAccount").
    Q_PROPERTY(QVariantList banners READ banners NOTIFY bannersChanged)
    // The banner for the selected account (setSelectedAccount) when one is
    // about it, otherwise the first of `banners` (the GTK banners are the
    // window's, whatever is selected); an empty map for none.
    Q_PROPERTY(QVariantMap banner READ banner NOTIFY bannersChanged)
    // The status popover's rows: maps of accountId, title, detail, action
    // ("none", "check", "retry", "signIn", "edit"), actionLabel (empty for
    // none and check, without mnemonic marks), mnemonic, failed (count) and
    // failedText ("2 messages not sent", empty for none).
    Q_PROPERTY(QVariantList statusRows READ statusRows NOTIFY statusRowsChanged)

public:
    static constexpr int SignInStartTimeoutMs = 10000;

    explicit AccountBanners(QObject *parent = nullptr);

    void attach(Connection *connection);
    void setClient(RpcClient *client) { m_client = client; }
    void setMailbox(Mailbox *mailbox);
    void setCatalog(const Catalog *catalog);
    void setLocale(const QLocale &locale);
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }
    void setFolderName(syncstatus::FolderName folderName);

    Q_INVOKABLE void setSelectedAccount(const QString &accountId);

    QVariantList banners() const;
    QVariantMap banner() const;
    QVariantList statusRows() const;
    QList<accountbanner::AccountStatus> statuses() const { return m_rows; }

    // The sign-in banner's account; empty while it is hidden.
    QString authAccount() const { return m_auth.account; }
    QString certAccount() const { return m_certAccount; }

    // The button of a banner ("auth" or "cert").
    Q_INVOKABLE void activate(const QString &kind);
    // The button of an account's row of the status popover.
    Q_INVOKABLE void runStatusAction(const QString &accountId);
    // Recomputes the rows and the certificate banner (the time of the last
    // check moves with the clock: call it when the popover opens).
    Q_INVOKABLE void refresh();

    void handleNotification(const QString &method, const QJsonObject &params);
    void showAuthRequired(const AuthRequiredNotification &n);
    void hideAuthBanner();
    // The Calendar's Sign In… (CalendarBridge::signInRequested): the
    // browser sign-in with the calendar scopes (GTK calendarSignIn).
    void startCalendarSignIn(const QString &id) { startBrowserSignIn(id, QString(), true); }
    // Allow… of the Contacts window's consent banner
    // (ContactsBridge::signInRequested): the browser sign-in with the
    // contacts' permission (GTK contacts_consent.go ContactsWindow.signIn).
    void startContactsSignIn(const QString &id) { startBrowserSignIn(id, QString(), false, true); }

signals:
    void bannersChanged();
    void statusRowsChanged();
    // Open the account's editor: the mail assistant, or what its kind has
    // for it (integrations::rowFor(a).editor). A refused certificate is
    // trusted from its connection test.
    void editAccountRequested(const QString &accountId);
    // signInRoute Password, JiraToken and AIKey: the account's editor asking
    // for the password, the token or the key; reason is the ErrorCode.
    void passwordRequested(const QString &accountId, int reason);
    // Open an https sign-in page (signin::browserUrl checked) in the browser.
    void openUrlRequested(const QString &url);
    void onlineAccountsRequested();
    void preferencesRequested();
    // sync.trigger for the account (Check and Try Again).
    void checkRequested(const QString &accountId);
    // A sentence for the window's toast.
    void toast(const QString &text);

private:
    struct Auth {
        QString account;
        signin::Kind kind = signin::Kind::Password;
        QString url;
        ErrorCode reason = accountbanner::NoReason;
        QString title;
        QString button;
    };

    const Catalog &tr() const;
    QList<Account> accounts() const;
    QHash<QString, SyncState> states() const;
    const Account *findAccount(const QString &id) const;
    void refreshCert();
    void refreshRows();
    void signInAgain(signin::Kind kind, ErrorCode reason, const QString &id, const QString &fallback);
    void startBrowserSignIn(const QString &id, const QString &fallback, bool calendar = false, bool contacts = false);
    QVariantMap bannerMap(const QString &kind, const QString &account, const QString &title, const QString &label,
                          const QString &actionId) const;

    QPointer<Mailbox> m_mailbox;
    QPointer<RpcClient> m_client;
    const Catalog *m_catalog = nullptr;
    Catalog m_english;
    QLocale m_locale = QLocale::c();
    std::function<QDateTime()> m_clock;
    syncstatus::FolderName m_folderName;
    QString m_selected;

    Auth m_auth;
    QString m_certAccount;
    QString m_certTitle;
    QList<accountbanner::AccountStatus> m_rows;
};

} // namespace malachi
