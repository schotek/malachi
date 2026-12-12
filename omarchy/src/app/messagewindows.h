// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The message windows (message_window.go, message_window.blp,
// message_window_size.go of the GTK client): a message opened by a double
// click or Enter on its row or on a card of a conversation, in a window of
// its own with its header, its body and its actions as keys
// (qml/MessageWindow.qml). Each window reads its message with a reader of
// its own (core/readercontroller.h), so the main window's reading pane goes
// on showing what it showed.
//
// One window per message: opening a message whose window is open raises
// it. A window opens at the size the user last gave one, and the size the
// user gives one is remembered (core/messagewindow.h).
//
// The windows of attached messages are here too (embedded.go,
// embedded_window.blp): an attached message (message/rfc822 or *.eml)
// opened from its chip, read-only, in qml/AttachedMessageWindow.qml over a
// reader of its own that shows message.embedded's answer
// (ReaderController::showEmbedded). One window per containing message and
// part; they close when that message leaves the folder, as its own window
// does (closeMessageWindow), and when the application quits.
#pragma once

#include "app/accountwindows.h"
#include "app/issuecards.h"

#include "core/actionscontroller.h"
#include "core/catalog.h"
#include "core/listcontroller.h"
#include "core/readercontroller.h"
#include "core/settings.h"

#include <QObject>
#include <QQmlEngine>
#include <QPointer>
#include <QSize>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <memory>

class AssistantBridge;
class MessageWindows;

// The question about a link of a message (Open This Link?), asked the same
// way by a message window and by an attached message's window.
struct LinkQuestion {
    bool open = false;
    QString uri, host, heading, body, cancel, confirm;
    // Asks about uri, in ASCII whatever came: nothing in the address may
    // reorder or hide a part of it. False: nothing to ask (an address that
    // does not encode).
    bool ask(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
             const QString &confirm);
};

class WebGate;

// One message window's object (`host` in qml/MessageWindow.qml).
class MessageWindowHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(QObject *reader READ readerObject CONSTANT)
    // What the pictures of the message's HTML are addressed under.
    Q_PROPERTY(QString prefix READ prefix CONSTANT)
    // The size the window opens at.
    Q_PROPERTY(int openWidth READ openWidth CONSTANT)
    Q_PROPERTY(int openHeight READ openHeight CONSTANT)
    // The smallest the window gets: the smallest size remembered
    // (Settings::MessageWindowMinWidth, MessageWindowMinHeight).
    Q_PROPERTY(int minimumWidth READ minimumWidth CONSTANT)
    Q_PROPERTY(int minimumHeight READ minimumHeight CONSTANT)
    // The actions under the message, as keys: [{id, keys, label}].
    Q_PROPERTY(QVariantList actionKeys READ actionKeys NOTIFY actionsChanged)
    // The message is starred.
    Q_PROPERTY(bool flagged READ flagged NOTIFY actionsChanged)
    // The window's one question (Question.qml): a link of the message, or
    // the question of an action it started (Move to Trash?).
    Q_PROPERTY(bool questionOpen READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionHeading READ questionHeading NOTIFY questionChanged)
    Q_PROPERTY(QString questionBody READ questionBody NOTIFY questionChanged)
    Q_PROPERTY(QString questionAddress READ questionAddress NOTIFY questionChanged)
    Q_PROPERTY(QString questionHost READ questionHost NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirm READ questionConfirm NOTIFY questionChanged)
    Q_PROPERTY(QString questionCancel READ questionCancel NOTIFY questionChanged)
    Q_PROPERTY(QString questionAlt READ noText CONSTANT)
    Q_PROPERTY(QString questionAltKey READ noText CONSTANT)
    Q_PROPERTY(bool questionDestructive READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirmKey READ questionConfirmKey CONSTANT)
    // The issue card over the message of a Jira account (issuecards.h);
    // null without the issue cards.
    Q_PROPERTY(QObject *issueCard READ issueCardObject CONSTANT)
    // The issue cards, whose Change Status menu the window's picker shows.
    Q_PROPERTY(QObject *issues READ issuesObject CONSTANT)

public:
    MessageWindowHost(MessageWindows *windows, const malachi::MessageSummary &summary);
    ~MessageWindowHost() override;

    malachi::ReaderController *reader() { return m_reader.get(); }
    QObject *readerObject() { return m_reader.get(); }
    const malachi::MessageSummary &summary() const { return m_summary; }
    QString prefix() const;
    int openWidth() const { return m_openSize.width(); }
    int openHeight() const { return m_openSize.height(); }
    int minimumWidth() const;
    int minimumHeight() const;
    QVariantList actionKeys() const;
    bool flagged() const;

    bool questionOpen() const;
    QString questionHeading() const;
    QString questionBody() const;
    QString questionAddress() const;
    QString questionHost() const;
    QString questionConfirm() const;
    QString questionCancel() const;
    QString questionConfirmKey() const;
    Q_INVOKABLE void confirmQuestion();
    Q_INVOKABLE void cancelQuestion();
    Q_INVOKABLE void altQuestion() {}

    QObject *issueCardObject() { return m_issueCard.get(); }
    QObject *issuesObject() const;
    // message_window.go change-status: the Change Status menu of the
    // message's issue (false: none here).
    Q_INVOKABLE bool openTransitions();
    // A click on the card's key: the issue on its site, asked first.
    Q_INVOKABLE void openIssue();

    // An action of the window by the table's id (keytable Section::Message).
    Q_INVOKABLE void run(const QString &id);
    // The window's Assistant menu (assistantbridge.h menu: its one
    // message, no Summarize Unread; the message actions off for a message
    // of the Outbox), and a row of it picked; empty without an Assistant.
    Q_INVOKABLE QVariantMap assistantMenu() const;
    Q_INVOKABLE void runAssistant(const QString &item);
    // An attachment's "Ask the Assistant…" (askAboutAttachment): with In
    // App the main window's panel waits for the words about the part (the
    // main window comes forward); else the part is written and handed to
    // Claude Code. canAskAssistant: whether it can run for that part now.
    Q_INVOKABLE void askAssistantAttachment(const QString &handle);
    Q_INVOKABLE bool canAskAssistant(const QString &handle);
    // The sheet of the window's keys.
    Q_INVOKABLE QVariantList helpSections() const;
    // A click on the chip of an attached message, or View in its menu:
    // the message in its own window (MessageWindows::viewAttached); a
    // failure is a toast here.
    Q_INVOKABLE void viewAttachedMessage(const QString &handle);
    // The window's size changed (the window calls it once the size has
    // rested a moment, message_window_size.go: every size the user gives
    // one is remembered, so a window still open at Quit keeps it):
    // remembered when the user gave it (normal: neither maximized nor full
    // screen).
    Q_INVOKABLE void resized(int width, int height, bool normal);
    // The window closes (its button, Escape, the compositor): its size is
    // remembered as by resized(), and the window goes (retire()).
    Q_INVOKABLE void closed(int width, int height, bool normal);
    // Escape and the actions that end the window's message.
    Q_INVOKABLE void close();

    // Makes the window (false: none could be made).
    bool open();
    void raise() { present(); }
    // The window goes without a synchronous delete: hidden at once, its
    // browser view let go through the gate, then the window itself, then
    // this host (webgate.h).
    void retire();
    void retranslate();
    void refresh();

signals:
    void actionsChanged();
    void questionChanged();

private:
    void askLink(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
                 const QString &open);

    MessageWindows *m_windows;
    malachi::MessageSummary m_summary;
    std::unique_ptr<malachi::ReaderController> m_reader;
    std::unique_ptr<IssueCardView> m_issueCard;
    QSize m_openSize;

    // The link's question.
    LinkQuestion m_link;
    bool m_linkConfirmed = false;
    // The question of an action of this window (the actions controller's):
    // its yes closes the window, as the action ends its message here.
    bool m_actionAsked = false;
};

// One attached message's window (`host` in qml/AttachedMessageWindow.qml;
// embedded.go EmbeddedWindow). It has no actions: the message has no id of
// its own, so there is nothing to flag, move or reply to. Its size is
// fixed and never remembered.
class AttachedMessageHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(QObject *reader READ readerObject CONSTANT)
    // "Attached to “<subject>”", the containing message's subject.
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY subtitleChanged)
    Q_PROPERTY(int openWidth READ openWidth CONSTANT)
    Q_PROPERTY(int openHeight READ openHeight CONSTANT)
    Q_PROPERTY(int minimumWidth READ minimumWidth CONSTANT)
    Q_PROPERTY(int minimumHeight READ minimumHeight CONSTANT)
    // The question of a link (Question.qml), as a message window's.
    Q_PROPERTY(bool questionOpen READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionHeading READ questionHeading NOTIFY questionChanged)
    Q_PROPERTY(QString questionBody READ questionBody NOTIFY questionChanged)
    Q_PROPERTY(QString questionAddress READ questionAddress NOTIFY questionChanged)
    Q_PROPERTY(QString questionHost READ questionHost NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirm READ questionConfirm NOTIFY questionChanged)
    Q_PROPERTY(QString questionCancel READ questionCancel NOTIFY questionChanged)
    Q_PROPERTY(QString questionAlt READ noText CONSTANT)
    Q_PROPERTY(QString questionAltKey READ noText CONSTANT)
    Q_PROPERTY(bool questionDestructive READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirmKey READ questionConfirmKey CONSTANT)

public:
    // The attached message `part` of `containing` as message.embedded
    // answered for it.
    AttachedMessageHost(MessageWindows *windows, const malachi::MessageSummary &containing,
                        const malachi::Attachment &part, const malachi::MessageEmbedded &res);
    ~AttachedMessageHost() override;

    malachi::ReaderController *reader() { return m_reader.get(); }
    QObject *readerObject() { return m_reader.get(); }
    const malachi::MessageSummary &containing() const { return m_containing; }
    // The part shown, as the daemon last numbered it.
    QString partId() const { return m_reader->embeddedPart().partId; }
    // The part the window was opened for (its key with the message).
    QString openedPart() const { return m_openedPart; }
    QString subtitle() const;
    int openWidth() const;
    int openHeight() const;
    int minimumWidth() const;
    int minimumHeight() const;

    bool questionOpen() const { return m_link.open; }
    QString questionHeading() const { return m_link.open ? m_link.heading : QString(); }
    QString questionBody() const { return m_link.open ? m_link.body : QString(); }
    QString questionAddress() const { return m_link.open ? m_link.uri : QString(); }
    QString questionHost() const { return m_link.open ? m_link.host : QString(); }
    QString questionConfirm() const { return m_link.confirm; }
    QString questionCancel() const;
    QString questionConfirmKey() const;
    Q_INVOKABLE void confirmQuestion();
    Q_INVOKABLE void cancelQuestion();
    Q_INVOKABLE void altQuestion() {}

    // The window closes (its button, Escape, the compositor): it goes.
    Q_INVOKABLE void closed();
    // Escape.
    Q_INVOKABLE void close();

    bool open();
    void raise() { present(); }
    // As MessageWindowHost::retire.
    void retire();
    void retranslate();

signals:
    void subtitleChanged();
    void questionChanged();

private:
    void askLink(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
                 const QString &open);

    MessageWindows *m_windows;
    malachi::MessageSummary m_containing;
    QString m_openedPart;
    std::unique_ptr<malachi::ReaderController> m_reader;
    LinkQuestion m_link;
    bool m_linkConfirmed = false;
};

class MessageWindows : public QObject {
    Q_OBJECT

public:
    struct Wiring {
        malachi::RpcClient *client = nullptr;
        const malachi::Catalog *catalog = nullptr;
        malachi::Settings *settings = nullptr;
        malachi::ListController *list = nullptr;
        malachi::ActionsController *actions = nullptr;
        // Where an opened attachment is written.
        std::function<QString()> openDirectory;
        // Hands a URL or a file to the desktop.
        std::function<bool(const QUrl &)> open;
        // Shows an attachment's file in a quick look (false: none).
        std::function<bool(const QString &)> preview;
        // A sentence for the main window.
        std::function<void(const QString &)> toast;
        // The screen's available area (empty: as it is).
        std::function<QSize()> available;
        // The schedule of the browser views (none: the windows are
        // deleted later at once, for tests without views).
        WebGate *gate = nullptr;
        // The issue cards (their menu, their spinner); none: no card.
        IssueCards *issues = nullptr;
        // The Assistant menu (none: the windows have none).
        std::function<AssistantBridge *()> assistant;
        // msg.print (message_window.go): prints a message, a failure said
        // by the toast given; none: the windows do not print.
        std::function<bool(const malachi::MessageSummary &, const std::function<void(const QString &)> &toast)> print;
    };

    explicit MessageWindows(const Wiring &wiring, QObject *parent = nullptr);
    ~MessageWindows() override;

    void setEngine(QQmlEngine *engine) { m_engine = engine; }
    // The message (a row of the list or a member of the conversation) in
    // a window: raised when one shows it already.
    void open(const QString &messageId);
    // The window of message id of account (nullptr: none).
    MessageWindowHost *hostOf(const QString &accountId, const QString &messageId) const;
    QList<MessageWindowHost *> hosts() const { return m_hosts; }
    int count() const { return int(m_hosts.size()); }

    // embedded.go openEmbeddedWindow: the attached message that `handle`
    // of `reader` names (a tile of the reading pane or of a message
    // window, a chip of a conversation card) in a window of its own, or
    // the window that shows it raised. Nothing changes on screen while the
    // daemon renders it (a message on the mail server only is downloaded
    // first, its chips showing the wait); a failure is said by `toast`, in
    // the view where the chip is.
    void viewAttached(malachi::ReaderController *reader, const QString &handle,
                      const std::function<void(const QString &)> &toast);
    // The window of part `part` of message id of account (nullptr: none).
    AttachedMessageHost *attachedOf(const QString &accountId, const QString &messageId, const QString &part) const;
    QList<AttachedMessageHost *> attachedHosts() const { return m_attached; }
    int attachedCount() const { return int(m_attached.size()); }
    // closeMessageWindow: the window of each message and the windows of
    // the messages attached to it close (the messages left the folder).
    void closeMessages(const QString &accountId, const QStringList &messageIds);
    void retranslate();
    // The end of a run: every window goes (retired; the caller drains the
    // gate when no event loop runs any more).
    void shutdown();

signals:
    void countChanged();
    void attachedCountChanged();

private:
    friend class MessageWindowHost;
    friend class AttachedMessageHost;
    void remove(MessageWindowHost *host);
    void remove(AttachedMessageHost *host);
    // The window goes without a synchronous delete: hidden at once, its
    // browser view let go through the gate, then the window itself, then
    // its host (webgate.h).
    void retireWindow(QQuickWindow *window, QObject *host);

    Wiring m_wiring;
    QPointer<QQmlEngine> m_engine;
    QList<MessageWindowHost *> m_hosts;
    QList<AttachedMessageHost *> m_attached;
};
