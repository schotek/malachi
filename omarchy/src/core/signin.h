// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/signin/signin.go.
//
// How an account signs in and which way the account assistant continues
// after account.discover: a password, GNOME Online Accounts, or the
// daemon's own sign-in in the browser (account.oauthStart, docs/api.md
// §4.1). No user-facing text: the assistant, the sign-in banner and the
// Accounts page act on the answers.
//
// Go's `error` is a CallError here: Kind::None is no error, Kind::Timeout
// is context.DeadlineExceeded, Kind::Daemon carries the *api.Error, and
// any other kind is an error that is not the daemon's.
#pragma once

#include "core/apiaccounts.h"
#include "core/rpcclient.h"

#include <optional>

namespace malachi::signin {

// Providers as account.linked names them; the UI keys the provider's
// name and icon by them.
inline constexpr char ProviderMicrosoft365[] = "microsoft365";
inline constexpr char ProviderGoogle[] = "google";

// Where an account's sign-in lives, and so where it is repaired.
enum class Kind {
    Password, // IMAP/SMTP with a password in the keyring: the account assistant
    Goa,      // GNOME Online Accounts holds the sign-in: Settings → Online Accounts
    OAuth,    // the daemon's own sign-in in the browser: account.oauthStart
};

// A Graph account signs in through GNOME Online Accounts when graph.source
// is "goa" and through the daemon's own sign-in otherwise; an account with
// an oauth2 block likewise by its source; anything else with a password.
Kind kindOf(const AccountInput &config);
Kind kindOf(const AccountConfig &config);

// Microsoft 365 for any Graph account and an oauth2 block of provider
// "office365", Google for provider "google", "" otherwise.
QString provider(const AccountInput &config);
QString provider(const AccountConfig &config);

// The provider's brand name ("Microsoft 365", "Google"), not translated;
// "" for an unknown one. The daemon's providerName is never used instead.
QString providerName(const QString &provider);

// The GNOME Online Accounts id the account signs in with; "" when none.
QString goaAccountId(const AccountInput &config);

// An account that waits for the user to sign in again through the
// daemon's own sign-in.
bool needsBrowserSignIn(const Account &account);

// The way the account assistant continues after account.discover.
enum class Path {
    Password, // config is the discovered IMAP/SMTP account, empty when nothing was found
    Goa,      // signed in through GNOME Online Accounts; config is complete
    GoaHint,  // GNOME Online Accounts could sign it in but has not; oauthAlt and passwordAlt are the other ways
    OAuth,    // the daemon's own sign-in with config; passwordAlt is the app-password account
};

struct Discovery {
    Path path = Path::Password;
    std::optional<AccountInput> config;
    std::optional<AccountInput> oauthAlt;
    std::optional<AccountInput> passwordAlt;
    QString provider; // from the configuration, never the daemon's providerName
};

// An account.discover answer as the assistant's next step. `error` is how
// the call ended (Kind::None for a result).
Discovery classifyDiscovery(const AccountDiscoverResult &result, const CallError &error = CallError());

// Why a browser sign-in ended without an account.
enum class Failure {
    Other,        // the caller shows the generic RPC text
    Cancelled,    // access denied in the browser, or the session cancelled
    Refused,      // the provider refused the sign-in (authFailed)
    Timeout,      // the session expired, or the call timed out
    WrongAccount, // the browser signed in to another mailbox
};

// Sorts an account.oauthWait error; *signedInAs is the mailbox the browser
// signed in to, set for Failure::WrongAccount only (cleared otherwise).
Failure classifyFailure(const CallError &error, QString *signedInAs = nullptr);

// data.signedInAs of an invalidArgument: "" unless it is a short single
// line without a control or format character (exposed for the tests).
QString signedInAsOf(const ApiError &error);

// The oauthClientMissing error of account.oauthStart.
bool isClientMissing(const CallError &error);

// An account.test outcome only a new sign-in can fix: the call or an
// endpoint failed with authFailed or authRequired.
bool testNeedsSignIn(const AccountTestResult &result, const CallError &error = CallError());

// An address the UI may open in the browser for a sign-in: an absolute
// https URL with a host and no user information.
bool browserUrl(const QString &url);

} // namespace malachi::signin
