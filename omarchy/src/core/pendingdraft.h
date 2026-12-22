// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/pendingdraft/pendingdraft.go.
//
// The client's side of the drafts a Drafts folder's listing returns beside
// its rows (message.list and thread.list "drafts", docs/api.md §4.3):
// drafts saved a moment ago whose copy is not a row of the folder yet. A
// client shows each as a row of the list; this gives the row its shape (a
// summary under an id no message has), its place among the folder's rows
// and what the reading pane shows of it. The row is the draft, not a
// message: no message.* method takes its id. It opens with draft.get, goes
// with draft.delete and allows nothing else. Pure logic.
//
// Every string of a draft is shown as plain text only.
#pragma once

#include "core/apicompose.h"
#include "core/apimessages.h"
#include "core/apireading.h"

#include <QList>
#include <QString>

namespace malachi {
namespace pendingdraft {

// The prefix of the id of a pending draft's row. The daemon's message ids
// never contain a colon.
inline constexpr char Prefix[] = "draft:";

// SnippetRunes caps the row's snippet (in code points).
inline constexpr int SnippetRunes = 200;

// The id of the row of draft id.
QString messageId(const QString &draftId);
// The draft whose row has the id into *draftId; false for a message's id.
bool draftId(const QString &messageId, QString *draftId);
// Whether id is a pending draft's row.
bool is(const QString &messageId);

// The row of draft d in folder (the listed Drafts folder): from the user
// (self, the account's address), read, dated by the last save, the snippet
// from the draft's text. It has no thread: a pending draft is a row of its
// own in a list of conversations too.
MessageSummary summary(const Draft &d, const QString &folder, const Address &self);

// The start of text on one line: runs of white space are one space,
// control characters are dropped, at most SnippetRunes code points.
QString snippet(const QString &text);

// The row of summary s in a list of conversations: a conversation of one
// message under the row's own id, so that it is a plain row and nothing
// asks thread.get for it.
ThreadSummary thread(const MessageSummary &s);

// Puts the rows of the pending drafts (summary each) into the first page
// of the folder's messages: each before the first unflagged row that is
// older, at the end when there is none. rows keeps its order, a draft
// whose row is in the list already is skipped. rows is not changed.
QList<MessageSummary> mergeMessages(const QList<MessageSummary> &rows, const QList<MessageSummary> &drafts);
// mergeMessages for a list of conversations: each draft is a conversation
// of its own (thread), placed by the date of its row.
QList<ThreadSummary> mergeThreads(const QList<ThreadSummary> &rows, const QList<MessageSummary> &drafts);

// What the reading pane shows of draft d under its row s: the headers of
// the draft and its plain text. Nothing of it is fetched (the daemon has
// no message of that id), no HTML is shown and the attachments are not
// listed (their parts cannot be asked for); the user sees the whole draft
// in the compose window.
struct Reading {
    Message message;
    MessageBody body;
};
Reading message(const Draft &d, const MessageSummary &s);

} // namespace pendingdraft
} // namespace malachi
