// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/search_model.go: the types and the texts.
// The methods of the list state that go with them (searchRequest,
// setSearchResults, serverSearchOffer, rowMessage, …) are ListState's
// (core/liststate.h) and are implemented in listsearch.cpp. Swift:
// macos/Sources/MalachiCore (SearchModel.swift).
//
// The search side of the message list: while the search bar is open the
// flat list holds search.query results instead of the selected folder's
// messages. The results are summaries like any listing, each carrying its
// own account and folder, so every action on a row works unchanged.
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace malachi {

// How much has to be typed before a search runs, in characters.
inline constexpr int SearchMinRunes = 2;

// Where a search looks (the nicks of the gschema key search-scope:
// "folder", "account", "all").
enum class SearchScope { Folder, Account, All };

// The scope of a nick; anything else is All, as searchRequest reads it.
SearchScope searchScopeFromName(const QString &name);
QString searchScopeName(SearchScope scope);

// api.SearchQueryParams: what a search asks for. search.query takes
// queryJson(), search.server serverJson().
struct SearchParams {
    QString accountId; // empty: every account
    QString folderId;  // empty: every folder
    QString query;
    bool withSent = false; // with the user's replies in Sent (folder scope)
    QString cursor;
    int limit = 0;

    bool operator==(const SearchParams &o) const {
        return accountId == o.accountId && folderId == o.folderId && query == o.query && withSent == o.withSent
               && cursor == o.cursor && limit == o.limit;
    }
    bool operator!=(const SearchParams &o) const { return !(*this == o); }

    // The params of search.query (searchQueryParams).
    QJsonObject queryJson() const;
    // The params of search.server for the same search (searchServerParams).
    QJsonObject serverJson() const;
};

// Where the search on the server (search.server) for the results on show
// stands.
enum class ServerPhase { Idle, Searching, Done };

// Once done, found counts the messages the servers found (listed already
// or added) and failed the accounts whose server could not be searched.
struct ServerSearch {
    ServerPhase phase = ServerPhase::Idle;
    int found = 0;
    bool truncated = false;
    int failed = 0;
};

// What the list offers of the search on the server: nothing, the button,
// or the spinner while it runs.
enum class ServerOffer { None, Button, Searching };

// What a result shows beyond its summary: the excerpt around the match and
// the matched words in it (byte ranges into the excerpt's UTF-8).
struct SearchHit {
    QString snippet;
    QList<MatchRange> ranges;
};

// What the list knows of the search bar.
struct SearchState {
    bool active = false;
    QString text;                           // the entry's text, trimmed
    SearchScope scope = SearchScope::Folder; // as chosen in the bar
    // The scope of params: Folder and Account fall back to All while no
    // folder is selected.
    SearchScope effective = SearchScope::Folder;
    SearchParams params; // of the results on show, or on their way
    bool shown = false;  // the results of params are on show
    QHash<QString, SearchHit> hits; // by message id
    // Enter was pressed before the results came; the first one is selected
    // when they do.
    bool focusFirst = false;
    // The retention window from config.get, which the retention note
    // names; unknown until that answered.
    int offlineDays = 0;
    bool offlineKnown = false;
    // The search of the servers for mail older than the window, for the
    // results of params.
    ServerSearch server;
};

// Whether enough was typed to search: SearchMinRunes characters after
// trimming.
bool searchReady(const QString &text);

// How far back the local store, and so search, reaches: the offlineDays
// window, everything, or (before config.get answered) just that it is the
// mail on this computer.
QString searchRetentionText(const Catalog &tr, int days, bool known);

// What the search on the server says under the results once it is over:
// how many older messages the servers found, that the servers hold more,
// and that some accounts could not be searched. Empty before it is done.
QString serverSearchText(const Catalog &tr, const ServerSearch &s);

// The subtitle of the list while searching: how many results there are,
// "more than" beyond what the daemon counts (total < 0), nothing while the
// results are not on show.
QString searchTotalText(const Catalog &tr, int total, bool shown);

// Explains an empty result in its scope.
QString searchEmptyText(const Catalog &tr, SearchScope scope);

} // namespace malachi
