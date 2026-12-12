// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Bulk mail through the Go archive (gobridge/bulk.go): the GTK client's
// ui/internal/window/bulk.go, whose texts and decisions are
// ui/internal/bulkmail. This object asks the archive for every one of
// them and does what the window does around them (`bulkmail` in QML):
//
// - strip(ref): the strip above a message ({shown, kind: newsletter|list|
//   automated|junk|unsubscribed, text, action (the button's label, ""
//   none), warning, busy}) for ReaderController::bulk's or a conversation
//   card's ref (reading::bulkRef), at once on this thread;
// - unsubscribe(ref, owner): the strip's button and the Unsubscribe key:
//   nothing happens without the confirmation, the question (owner "main",
//   or "window:<prefix>" of a message window; the shape of
//   CalendarQuestion.qml, its default the suggested answer, as GTK's
//   Adw.AlertDialog: Enter does it, Escape cancels), answered with
//   action("answerQuestion", {id, choice}). Its yes opens the sender's
//   page for a web-page offer (openUrlRequested, https only), else calls
//   message.unsubscribe through the connection's client (30 s, as GTK's
//   unsubscribeTimeout); while it is on its way the strip's button waits.
//   The answer: the offer as the daemon remembers it (the strip says
//   when), the queued toast, the dialog after an unverified request (with
//   a mailto: alternative its yes asks again with method mailto), or a
//   page to open; a failure is the error toast
//   (reading::rpcErrorText with "Unsubscribing", error 1505 its own
//   sentence). The toasts go to owner (toast).
//
// What the daemon answered is kept here by message id (the offer after
// unsubscribing), so every view of the message (the reading pane, a
// message window, a conversation card) shows it until message.get says
// so itself. revision is bumped whenever a strip may have changed.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVariantMap>

#include <functional>
#include <memory>

class GoHost;
class Translator;

namespace malachi {
class Catalog;
class Connection;
class Settings;
}

class BulkBridge : public QObject {
    Q_OBJECT
    // Bumped when a strip may have changed (a request went or came, the
    // language): a strip is asked again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

public:
    // The api.FolderRole of a folder ("junk", "inbox", …; "" unknown).
    using RoleOf = std::function<QString(const QString &accountId, const QString &folderId)>;
    // Whether a question or a toast of owner has a window to go to; one
    // whose window is gone goes to the main window ("main").
    using OwnerAlive = std::function<bool(const QString &owner)>;

    // connection may be null (no calls: they fail as not connected);
    // translator, settings and catalog (the window's, for the error toast)
    // are not owned and outlive the bridge.
    BulkBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
               const malachi::Catalog *catalog, RoleOf roleOf, OwnerAlive ownerAlive, QObject *parent = nullptr);
    ~BulkBridge() override;

    int revision() const { return m_revision; }

    // The strip of ref (reading::bulkRef's map); {shown: false} for none.
    Q_INVOKABLE QVariantMap strip(const QVariantMap &ref) const;
    // The strip's button: its question, asked over owner's window; false
    // when the button does nothing now (no offer, unsubscribed, a request
    // on its way, the junk folder).
    Q_INVOKABLE bool unsubscribe(const QVariantMap &ref, const QString &owner);
    // answerQuestion {id, choice}: "go" is the yes, anything else no.
    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});

    // Whether a request for message id is on its way.
    bool busy(const QString &messageId) const { return m_busy.contains(messageId); }

signals:
    void revisionChanged();
    // {id, owner, heading, body, choices [{id, title, style}], default}.
    void question(const QVariantMap &question);
    void toast(const QString &owner, const QString &text);
    // The sender's unsubscribe page (https, bulkmail.OpenableURL): the
    // desktop opens it, nothing asks again (it was confirmed).
    void openUrlRequested(const QString &url);

private:
    enum class Step { Unsubscribe, Page, Mailto };
    struct Pending {
        Step step = Step::Unsubscribe;
        QString owner;
        QString account;
        QString message;
        QString url; // Page: the page to open ("" none may be)
        QJsonObject view;
    };

    // The view of ref the archive reads: {role, busy, message}, the offer
    // as this bridge remembers it.
    QJsonObject viewOf(const QVariantMap &ref) const;
    QString ownerFor(const QString &owner) const;
    void ask(const QJsonObject &q, const Pending &pending);
    // way: "" the offer's own method, "mailto" its alternative.
    void call(const Pending &pending, const QString &way);
    void answered(const Pending &pending, const QJsonObject &result);
    void bump();

    QPointer<malachi::Connection> m_connection;
    const malachi::Catalog *m_catalog;
    RoleOf m_roleOf;
    OwnerAlive m_ownerAlive;
    int m_revision = 0;
    int m_nextQuestion = 0;
    QHash<int, Pending> m_questions;
    QSet<QString> m_busy;
    // The offers the daemon answered, by message id (Applied).
    QHash<QString, QJsonObject> m_offers;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
