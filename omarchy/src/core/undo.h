// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/undo/undo.go and text.go. Swift:
// macos/Sources/MalachiCore/Undo; C#: Malachi.Core/Undos.
//
// What Undo (Ctrl+Z and the button of the toast after a move) takes back:
// the moves of mail the user made in this session (Move to Trash, Archive,
// Junk, Move To, and the board's Archive and Delete), newest first. The
// daemon has no undo of its own: a moved message keeps its id (docs/api.md,
// message.move), so taking a move back is message.move of each message to
// the folder it came from (calls).
//
// What cannot be taken back never gets an entry: a message expunged from
// Trash, a cancelled send of the outbox, a move to a folder the daemon does
// not keep. The stack lives in memory only and ends with the application.
//
// The board's Archive and Delete arrive from the board's Go code (the
// bridge's board.archived, boardbridge.h) as plain moves (fromBoard); their
// Undo goes back to that code (ActionsController::setBoardUndo).
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {
namespace undo {

// How many moves the stack keeps; a push past it forgets the oldest.
inline constexpr int Limit = 20;

// What the move was, for its texts.
enum class Kind {
    // Move to Trash (message.delete of messages not in Trash).
    Trash,
    // Archive (message.move to the archive role).
    Archive,
    // Junk (message.move to the junk role).
    Junk,
    // Move To (message.move to a folder the user picked).
    Move,
    // The board's Archive (board.archive moved).
    BoardArchive,
    // The board's Delete (board.trash moved).
    BoardTrash,
};

// Whether the move was the board's: taking it back also puts the case back
// on the board (board.setDone done false). Go: Kind.Board.
inline bool isBoard(Kind kind) {
    return kind == Kind::BoardArchive || kind == Kind::BoardTrash;
}

// One message moved and the folder it came from, with its conversation
// (empty when not known) for a list grouped by conversation to select
// again.
struct Moved {
    QString messageId;
    QString fromFolderId;
    QString threadId;

    bool operator==(const Moved &o) const {
        return messageId == o.messageId && fromFolderId == o.fromFolderId && threadId == o.threadId;
    }
    bool operator!=(const Moved &o) const { return !(*this == o); }
};

// One move the user made, all of one account.
struct Entry {
    // The entry's number in the stack, given by Stack::push; the toast's
    // button takes back its own entry by it (Stack::take).
    int id = 0;
    Kind kind = Kind::Trash;
    QString account;
    // The folder the messages went to; empty for the board's moves when
    // the daemon did not say.
    QString target;
    // The folder's name for the text of Move To.
    QString targetName;
    // The messages and where they came from, in their order.
    QList<Moved> moves;
    // The board's case of a board move (isBoard).
    QString caseId;
    // When not 0, shared by the entries of one user action across accounts
    // (the All Inboxes list moves a selection of several accounts one
    // entry per account); Undo takes them all back (Stack::takeGroup). 0:
    // the entry stands alone.
    int group = 0;

    // How many messages the entry moved.
    int count() const { return int(moves.size()); }

    bool operator==(const Entry &o) const {
        return id == o.id && kind == o.kind && account == o.account && target == o.target
               && targetName == o.targetName && moves == o.moves && caseId == o.caseId && group == o.group;
    }
    bool operator!=(const Entry &o) const { return !(*this == o); }
};

// The entry of moving list (summaries taken before their rows went) to
// target with kind: the account is the first message's; messages of
// another account, without an id or a folder, already in target or listed
// twice are left out (they did not move). Nothing when nothing moved.
std::optional<Entry> record(Kind kind, const QString &target, const QList<MessageSummary> &list);

// FromBoard: the entry of the board's Archive (trash false) or Delete of
// case caseId in account, from what the daemon moved (api.BoardMoved:
// moved, its messages and the folders they came from). Moves without an
// id or a folder are left out; nothing when nothing moved (the board then
// offers no Undo either).
std::optional<Entry> fromBoard(bool trash, const QString &account, const QString &caseId, const QList<Moved> &moved);

// One message.move that takes part of an entry back (api.MessageMoveParams).
struct MoveCall {
    QString accountId;
    QStringList messageIds;
    QString targetFolderId;

    // The params of message.move (messageMoveParams).
    QJsonObject params() const { return messageMoveParams(accountId, messageIds, targetFolderId); }

    bool operator==(const MoveCall &o) const {
        return accountId == o.accountId && messageIds == o.messageIds && targetFolderId == o.targetFolderId;
    }
    bool operator!=(const MoveCall &o) const { return !(*this == o); }
};

// The message.move calls that take e back: one per folder the messages
// came from, in the order the folders first appear, the messages in their
// order, each once.
QList<MoveCall> calls(const Entry &e);

// The moves of e that came back to folder of account, the folder the
// window shows: after Undo the window selects their rows again. None when
// the window shows another folder.
QList<Moved> reselect(const Entry &e, const QString &account, const QString &folder);

// The moves of the session, newest last. A default-constructed stack is
// empty.
class Stack {
public:
    // Adds e as the newest move and returns it with its id; past Limit the
    // oldest is forgotten.
    Entry push(Entry e);
    // Takes the newest move off the stack (Ctrl+Z).
    std::optional<Entry> pop();
    // Takes the other entries of group off the stack (the rest of an
    // action that moved messages of several accounts), in their order;
    // none for group 0.
    QList<Entry> takeGroup(int group);
    // The newest move, left on the stack.
    std::optional<Entry> peek() const;
    // Takes the move with id off the stack wherever it is (the button of
    // its toast); nothing when it is gone (taken back already, forgotten).
    std::optional<Entry> take(int id);
    // How many moves the stack holds.
    int size() const { return int(m_entries.size()); }
    // Drops the moves of account (removed or paused: its messages are gone
    // from the store).
    void forget(const QString &account);
    // Drops the moves of account into folder (Empty Trash and Empty Junk
    // deleted the messages for good).
    void forgetFolder(const QString &account, const QString &folder);

private:
    QList<Entry> m_entries;
    int m_next = 0;
};

// The text of the toast after the move of e: what happened.
QString done(const Entry &e, const Catalog &tr);
// The button of the toast that takes the move back, with the keyboard
// shortcut that does the same ("Ctrl+Z"; never translated); without a
// shortcut just Undo.
QString button(const QString &shortcut, const Catalog &tr);
// The toast after Undo took e back.
QString undone(const Entry &e, const Catalog &tr);
// The toast when Undo could not move the messages back.
QString failed(const Catalog &tr);
// The toast of Undo with nothing on the stack.
QString nothing(const Catalog &tr);

} // namespace undo
} // namespace malachi
