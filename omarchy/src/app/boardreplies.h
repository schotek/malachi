// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The suggested reply's inline editor of the Board's detail (the GTK
// window's board_reply_editor.go): the panes the Go archive's
// boardreply.Panes asks for (board_panes.go), each one the compose
// window's pane without its window (compose.NewPane with LayoutInline and
// OwnerBoard): a ComposeHost of ComposeManager::makeInline over a
// ComposeSession whose draft controller the board owns (Owner::Board: it
// never deletes the draft on close, Discard asks first and goes through
// the board, the account is the draft's own). MailApp makes the one
// manager over the board's bridge and names it `boardReplies` in QML;
// BoardReplyEditor.qml draws a pane with qml/ComposePane.qml, the compose
// window's own content: the recipients, the subject, the draft's HTML in
// the locked editor, the attachments, Send, Save Draft and Discard.
//
// What the archive says comes as BoardBridge::pane ({op, pane, …}):
//   open      a pane for case's draft (account, the draft as draft.get
//             returned it): made here, the session opened on it as an
//             Edit of that draft (its own HTML body in the editor)
//   settle    save what was typed; answered with paneSettled {pane, ok}
//   close     nothing is at stake any more: the pane ends quietly
//   abandon   the pane is forgotten without saving
//   discarded / discardFailed  the answer to its paneDiscard
// What a pane does goes back as the board's actions paneState (after
// every change of what it holds), paneEnded (sent, discarded, lost),
// paneSendFailed and paneDiscard. BoardBridge::replyFocus hands a pane
// the keyboard (focusPane, once its editor shows). Discard's question is
// the main window's (Hooks::ask); a toast of the pane is the main
// window's too.

#pragma once

#include "core/apitypes.h"
#include "core/composedraftcontroller.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

#include <functional>

class BoardBridge;
class ComposeHost;
class ComposeManager;

namespace malachi {
class ComposeSession;
} // namespace malachi

class BoardReplies;

// One pane: the compose host behind it (`host`, what ComposePane.qml
// draws) and what the board is told of it.
class BoardReplyPane : public QObject {
    Q_OBJECT
    Q_PROPERTY(int paneId READ paneId CONSTANT)
    Q_PROPERTY(QObject *host READ hostObject CONSTANT)

public:
    BoardReplyPane(BoardReplies *owner, int id, ComposeHost *host);
    ~BoardReplyPane() override;

    int paneId() const { return m_id; }
    ComposeHost *host() const { return m_host; }
    QObject *hostObject() const;
    malachi::ComposeSession *session() const;
    malachi::ComposeDraftController &controller() const;

    bool closed() const { return m_closed; }
    // Ended from the archive's side (close, abandon): nothing more is
    // reported.
    void markGone() { m_closed = true; }
    // What it holds, for paneState: (unsaved, sending, lost).
    bool unsaved() const;
    bool sending() const;
    bool lost() const;

private:
    friend class BoardReplies;

    int m_id;
    QPointer<ComposeHost> m_host;
    bool m_closed = false;
    // Discard's answer, waiting for the board.
    std::function<void(const malachi::CallError &)> m_discardDone;
};

class BoardReplies : public QObject {
    Q_OBJECT
    // The pane that takes the keyboard once its editor shows (0 none).
    Q_PROPERTY(int focusPane READ focusPane NOTIFY focusPaneChanged)
    // Changes whenever a pane is made or goes (pane() again).
    Q_PROPERTY(int revision READ revision NOTIFY panesChanged)

public:
    // Confirm Before Deleting, the accounts and the toasts are the compose
    // manager's (its Wiring).
    struct Hooks {
        // The window's question: heading, body, confirm; proceed on yes.
        std::function<void(const QString &, const QString &, const QString &, std::function<void()>)> ask;
    };

    // compose makes the panes (ComposeManager::makeInline); not owned, it
    // outlives this.
    BoardReplies(BoardBridge *board, ComposeManager *compose, Hooks hooks, QObject *parent = nullptr);
    ~BoardReplies() override;

    int focusPane() const { return m_focusPane; }
    int revision() const { return m_revision; }
    // The pane of id (null when there is none).
    Q_INVOKABLE QObject *pane(int id) const;
    // The editor of pane took the keyboard: focusPane is spent.
    Q_INVOKABLE void focusTaken(int pane);
    // How many panes are open (tests).
    int count() const { return int(m_panes.size()); }
    BoardReplyPane *paneOf(int id) const { return m_panes.value(id, nullptr); }

signals:
    void focusPaneChanged();
    void panesChanged();
    // An action went to the board (tests: the samples' board takes none).
    void acted(const QString &name, const QVariantMap &args);

private:
    void op(const QVariantMap &op);
    void open(int id, const QVariantMap &op);
    void report(BoardReplyPane *p);
    void ended(BoardReplyPane *p, const QString &kind, const QString &text);
    void drop(int id);
    void act(const QString &name, const QVariantMap &args);

    QPointer<BoardBridge> m_board;
    ComposeManager *m_compose;
    Hooks m_hooks;
    QHash<int, BoardReplyPane *> m_panes;
    // The last paneState sent of each pane: (unsaved, sending, lost).
    QHash<int, int> m_reported;
    int m_focusPane = 0;
    int m_revision = 0;
};
