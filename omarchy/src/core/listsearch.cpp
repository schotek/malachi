// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/search_model.go: the search side of the
// message list. While the search bar is open the flat list holds
// search.query results instead of the selected folder's messages; the
// results are summaries like any listing, each carrying its own account
// and folder, so every action on a row works unchanged.

#include "core/listsearch.h"

#include "core/gettextformat.h"
#include "core/liststate.h"
#include "core/unified.h"

#include <limits>

namespace malachi {

SearchScope searchScopeFromName(const QString &name) {
    if (name == QLatin1String("folder"))
        return SearchScope::Folder;
    if (name == QLatin1String("account"))
        return SearchScope::Account;
    return SearchScope::All;
}

QString searchScopeName(SearchScope scope) {
    switch (scope) {
    case SearchScope::Folder:
        return QStringLiteral("folder");
    case SearchScope::Account:
        return QStringLiteral("account");
    case SearchScope::All:
        break;
    }
    return QStringLiteral("all");
}

QJsonObject SearchParams::queryJson() const {
    return searchQueryParams(accountId, folderId, query, cursor, limit, withSent);
}

QJsonObject SearchParams::serverJson() const {
    return searchServerParams(accountId, folderId, query);
}

bool searchReady(const QString &text) {
    const QString t = text.trimmed();
    int runes = 0;
    for (qsizetype i = 0; i < t.size() && runes < SearchMinRunes; i++) {
        if (t.at(i).isHighSurrogate() && i + 1 < t.size() && t.at(i + 1).isLowSurrogate())
            i++;
        runes++;
    }
    return runes >= SearchMinRunes;
}

QString searchRetentionText(const Catalog &tr, int days, bool known) {
    if (!known)
        return tr.t(QStringLiteral("Searches the mail stored on this computer."));
    if (days <= 0)
        return tr.t(QStringLiteral("Searches all mail stored on this computer."));
    return tr.n(QStringLiteral("Searches the mail of the last %d day stored on this computer."),
                QStringLiteral("Searches the mail of the last %d days stored on this computer."), days);
}

QString serverSearchText(const Catalog &tr, const ServerSearch &s) {
    if (s.phase != ServerPhase::Done)
        return QString();
    QStringList parts;
    if (s.found > 0) {
        parts.append(tr.n(QStringLiteral("%d older message found on the server."),
                          QStringLiteral("%d older messages found on the server."), s.found));
    } else if (s.failed == 0) {
        parts.append(tr.t(QStringLiteral("Nothing older on the server matches.")));
    }
    if (s.truncated)
        parts.append(tr.t(QStringLiteral("The server holds more matches; narrow the search to see them.")));
    if (s.failed > 0)
        parts.append(tr.t(QStringLiteral("Some accounts could not be searched on the server.")));
    return parts.join(QLatin1Char(' '));
}

QString searchTotalText(const Catalog &tr, int total, bool shown) {
    if (!shown)
        return QString();
    if (total < 0)
        return tr.t(QStringLiteral("More than %d results"), QVariantList{MaxSearchTotal});
    return tr.n(QStringLiteral("%d result"), QStringLiteral("%d results"), total);
}

QString searchEmptyText(const Catalog &tr, SearchScope scope) {
    switch (scope) {
    case SearchScope::Folder:
        return tr.t(QStringLiteral("Nothing in this folder matches."));
    case SearchScope::Account:
        return tr.t(QStringLiteral("Nothing in this account matches."));
    case SearchScope::All:
        break;
    }
    return tr.t(QStringLiteral("Nothing in any account matches."));
}

SearchParams ListState::searchRequest(const QString &text, SearchScope scope, SearchScope *effective) const {
    SearchParams p;
    p.query = text.trimmed();
    p.limit = DefaultPageLimit;
    const FolderKey k = selected;
    // The All Inboxes item is no folder to narrow to either: every account.
    if (k.isNull() || unified::isUnified(k))
        scope = SearchScope::All;
    switch (scope) {
    case SearchScope::Folder:
        p.accountId = k.account;
        p.folderId = k.folder;
        p.withSent = true; // with the user's replies in Sent
        break;
    case SearchScope::Account:
        p.accountId = k.account;
        break;
    case SearchScope::All:
        break;
    }
    if (effective)
        *effective = scope;
    return p;
}

void ListState::setSearchResults(const SearchQueryResult &result) {
    search.hits.clear();
    search.hits.reserve(result.results.size());
    setMessages(takeHits(result.results), result.page);
    pendingDrafts.clear();
}

int ListState::appendSearchResults(const SearchQueryResult &result) {
    QList<SearchResult> fresh;
    fresh.reserve(result.results.size());
    for (const SearchResult &r : result.results) {
        if (!message(r.message.id))
            fresh.append(r);
    }
    return appendMessages(takeHits(fresh), result.page);
}

QList<MessageSummary> ListState::takeHits(const QList<SearchResult> &results) {
    QList<MessageSummary> list;
    list.reserve(results.size());
    for (const SearchResult &r : results) {
        list.append(r.message);
        search.hits.insert(r.message.id, SearchHit{r.snippet, r.ranges});
    }
    return list;
}

ServerOffer ListState::serverSearchOffer() const {
    const SearchState &st = search;
    if (!st.active || !st.shown || !nextCursor.isEmpty())
        return ServerOffer::None;
    switch (st.server.phase) {
    case ServerPhase::Searching:
        return ServerOffer::Searching;
    case ServerPhase::Done:
        return ServerOffer::None;
    case ServerPhase::Idle:
        break;
    }
    if (!st.offlineKnown || st.offlineDays <= 0)
        return ServerOffer::None;
    const auto mail = [](const Account &a) { return a.enabled && unified::isMailAccount(a); };
    if (!st.params.accountId.isEmpty()) {
        const std::optional<Account> a = account(st.params.accountId);
        return a && mail(*a) ? ServerOffer::Button : ServerOffer::None;
    }
    for (const Account &a : accounts) {
        if (mail(a))
            return ServerOffer::Button;
    }
    return ServerOffer::None;
}

int ListState::appendServerResults(const SearchServerResult &result) {
    QList<SearchResult> fresh;
    fresh.reserve(result.results.size());
    for (const SearchResult &r : result.results) {
        if (!message(r.message.id))
            fresh.append(r);
    }
    const int known = total;
    PageInfo page;
    page.total = known;
    const int added = appendMessages(takeHits(fresh), page);
    if (known >= 0)
        total = int(qMin<qint64>(qint64(known) + added, std::numeric_limits<int>::max()));
    return added;
}

void ListState::clearSearchResults() {
    clearMessages();
    search.hits.clear();
}

RowMessage ListState::rowMessage(const Catalog &tr, const MessageSummary &s) const {
    RowMessage msg = summaryMessage(tr, s);
    if (!search.active) {
        msg.origin = unifiedOrigin(s, &msg.originTooltip);
        return msg;
    }
    const auto hit = search.hits.constFind(s.id);
    if (hit != search.hits.constEnd()) {
        msg.snippet = hit->snippet;
        msg.highlights = hit->ranges;
    }
    msg.origin = searchOrigin(tr, s, &msg.originTooltip);
    return msg;
}

QString ListState::searchOrigin(const Catalog &tr, const MessageSummary &s, QString *tooltip) const {
    if (tooltip)
        tooltip->clear();
    if (!searchOutside(s))
        return QString();
    const std::optional<Folder> f = folder(FolderKey{s.accountId, s.folderId});
    if (!f)
        return QString();
    QString label = folderTitle(tr, *f);
    QString tip = f->path.trimmed();
    if (tip.isEmpty())
        tip = label;
    if (const std::optional<Account> a = account(s.accountId)) {
        const QString name = foldertree::accountLabel(*a);
        tip += QLatin1Char('\n') + name;
        if (search.effective == SearchScope::All && mailSidebarAccounts().size() > 1) {
            // TRANSLATORS: where a search result lies, shown in its row:
            // the folder, then the account.
            label = GettextFormat::format(tr.c(QStringLiteral("search result origin"), QStringLiteral("%s · %s")),
                                          QVariantList{label, name});
        }
    }
    if (tooltip)
        *tooltip = tip;
    return label;
}

bool ListState::searchOutside(const MessageSummary &s) const {
    if (search.effective != SearchScope::Folder)
        return true;
    return s.accountId != search.params.accountId || s.folderId != search.params.folderId;
}

} // namespace malachi
