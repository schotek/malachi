// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of what ui/internal/jira/jira.go has beyond the message list
// (core/listjira.h) and the issue card (core/conversationissuecard.h):
// Clean and truncate, the brand names and DeploymentName, SiteHost,
// AccountLabel, VirtualRank, VirtualIcon, AuthBannerText and IsIssueURL
// with its punycode host comparison; and of ui/internal/jira/compose.go
// the two texts the rest of the comment mode (core/composerules.h) does
// not carry: ReplyLabel and CommentQueued. Swift:
// macos/Sources/MalachiCore/Jira (Jira.swift, IssueLinks.swift).
//
// These are the only implementations of those functions in the core: the
// sidebar (core/foldertree.h), the account banners
// (core/accountbanner.h), the assistant (core/jirawizard.h), the settings
// (core/jirasettings.h) and every other place that cleans text from a
// site call them here.
//
// Every string of an issue or a site is display text from the site and
// hostile input: it is cleaned and shown as plain text only. Brand names
// are not translated.
#pragma once

#include "core/apiaccounts.h"
#include "core/apierror.h"
#include "core/apitypes.h"
#include "core/catalog.h"

#include <QString>

namespace malachi {
namespace jira {

// The capsule next to a Jira account's name in the sidebar. A brand name,
// never translated.
inline constexpr char KindBadge[] = "JIRA";
// Brand names of the deployments, never translated.
inline constexpr char CloudName[] = "Jira Cloud";
inline constexpr char DataCenterName[] = "Jira Data Center";
// The cap of a cleaned display string, in bytes of UTF-8.
inline constexpr int MaxText = 512;
// The icon of a fixed view (a freedesktop icon name; a window maps it to
// its own).
inline constexpr char VirtualFolderIcon[] = "folder-saved-search-symbolic";

// jira.Clean: display text from the site on one line: format characters
// (bidirectional overrides, zero-width characters, the soft hyphen) and
// control characters dropped, line breaks, tabs and the line and paragraph
// separators as spaces, runs of spaces collapsed, trimmed, cut at 512
// bytes on a character boundary.
QString clean(const QString &text);

// jira.truncate: s capped at n bytes of UTF-8 on a character boundary,
// spaces after the cut trimmed.
QString truncateBytes(const QString &s, int n);

// The brand name of a deployment (a name of jiradeployment); "Jira" for an
// unknown one.
QString deploymentName(const QString &deployment);

// The host of a Jira account's site, lower case and without port
// ("acme.atlassian.net"); empty for another kind of account, one without
// a jira block, or a site that is not a URL. The same for the
// configuration a client builds (AccountInput).
QString siteHost(const AccountConfig &config);
QString siteHost(const AccountInput &config);

// The name the sidebar and the settings show for an account: its name;
// for a Jira account without one the site's host; else its address.
QString accountLabel(const AccountConfig &config);

// Orders the fixed views in the sidebar: below the role folders, above the
// spaces. 100 for no view or an unknown one, like an ordinary folder.
int virtualRank(VirtualFolder view);
// The icon of a fixed view (VirtualFolderIcon, also for a view this
// client does not know); empty for no view.
QString virtualIcon(VirtualFolder view);

// The sign-in banner of a Jira account for a notify.authRequired reason;
// account is the account's display name. Empty for another kind of
// account, and for a reason whose sentence is the mail accounts' (a
// keyring failure).
QString authBannerText(AccountKind kind, ErrorCode reason, const QString &account, const Catalog &tr);

// Whether raw may be opened as an issue of the site siteUrl
// (JiraConfig.siteUrl): an absolute https URL, or http when the site
// itself is http, without user info, whose host is the site's (ignoring
// case and one trailing dot; an internationalised name matches its
// punycode form) on the same port. The text must be without spaces,
// control or format characters, backslashes, U+FFFD and unpaired
// surrogates (where invalid UTF-8 was decoded), and its authority without
// '%' and '@'. The URL is read as Go's net/url reads it, so that every
// client agrees on which links open; anything else is refused.
// One difference from Go, on the safe side: Go refuses only invalid UTF-8
// and accepts a literal U+FFFD, which a QString cannot tell from decoded
// invalid UTF-8, so a URL with U+FFFD in it is refused here and opens in
// Go (`https://acme.atlassian.net/browse/X-1?q=` and U+FFFD).
bool isIssueUrl(const QString &raw, const QString &siteUrl);

// RFC 3492 §6.3: the punycode form of a label, without the "xn--" prefix;
// ASCII characters are kept as they are. False on overflow or an invalid
// character (U+FFFD, a surrogate).
bool punycode(const QString &label, QString *out);

// The label of the Reply action: "Comment" when replying to the selected
// message writes a comment (the comment capability).
QString replyLabel(bool comment, const Catalog &tr);
// The toast after a comment was sent to the outbox.
QString commentQueued(const Catalog &tr);

} // namespace jira
} // namespace malachi
