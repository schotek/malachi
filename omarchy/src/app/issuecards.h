// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The issue card and the Change Status menu of the windows: the window half
// of ui/internal/window/issue_card.go (the card over the headers of a Jira
// message: the key that opens the issue, the status pill that is the Change
// Status menu on an account with the transition capability, the spinner
// while a transition runs, Assignee, Priority, Type and Reporter),
// conversation_issue.go (the same card over a Jira conversation) and
// window.go setIssueBusy / applyIssue. Swift: IssueCardView,
// IssueStatusPill, IssueTransitionMenu, ChangeStatusMenus.
//
// The rules are the core's: what a message shows of its issue
// (core/issuereading.h), the items and texts of the menu
// (core/jiratransitions.h) and its calls (core/issueactions.h). This file
// turns them into what QML draws (qml/IssueCard.qml, the window's picker);
// every string of an issue is the site's and drawn as plain text.
//
// The menu is the window's picker (the README's deviation "Menus"), filled
// when it opens: one disabled "Loading…" row while issue.transitions runs,
// then a row per transition (its target status, or why it is disabled,
// under its name), or one disabled row that says none are offered or why
// loading failed. One menu is open at a time; a picker shows the rows of
// its own opening only (menuGeneration).
#pragma once

#include "core/apiaccounts.h"
#include "core/catalog.h"
#include "core/conversationissuecard.h"
#include "core/issueactions.h"
#include "core/issuereading.h"
#include "core/readercontroller.h"

#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>

class IssueCards : public QObject {
    Q_OBJECT
    // The menu that is open: its title and its rows, {id, label, detail,
    // enabled, busy, section, depth}; an id is the index of a transition.
    Q_PROPERTY(QString menuTitle READ menuTitle NOTIFY menuChanged)
    Q_PROPERTY(QVariantList menuItems READ menuItems NOTIFY menuChanged)
    Q_PROPERTY(int menuGeneration READ menuGeneration NOTIFY menuChanged)

public:
    struct Wiring {
        malachi::RpcClient *client = nullptr;
        const malachi::Catalog *catalog = nullptr;
        // The accounts as the window knows them.
        std::function<QList<malachi::Account>()> accounts;
        // A sentence for the main window's toast.
        std::function<void(const QString &)> toast;
    };

    explicit IssueCards(const Wiring &wiring, QObject *parent = nullptr);
    ~IssueCards() override;

    void retranslate();
    malachi::jira::IssueActions *actions() { return &m_actions; }

    // The site of a Jira account (JiraConfig.siteUrl), "" when unknown.
    QString site(const QString &accountId) const;
    bool canTransition(const QString &accountId) const { return m_actions.canTransition(accountId); }

    // The card as QML draws it (qml/IssueCard.qml): {shown, key, url,
    // openable, openTooltip, summary, subject, status, statusLabel,
    // statusStyle, menu, menuLabel, busy, rows: [{label, value, missing}],
    // internal, internalLabel, via, edited, event, eventBody}. An empty
    // map for none (a mail message).
    QVariantMap cardMap(const malachi::jira::IssueReading &reading, const QString &accountId) const;
    // The card of a Jira conversation (conversation_issue.go): its issue
    // card, the key opening card.url on the account's own site.
    QVariantMap conversationCard(const malachi::conversation::IssueCard &card, const QString &accountId) const;

    // window.go applyIssue: the issue issue.transition returned for the
    // issue a view shows as `shown`, while the view's own copy still is
    // the one the status was changed from (the daemon's refresh reaches
    // the view through its notifications, and then the view's copy wins
    // again).
    std::optional<malachi::IssueInfo> applied(const QString &accountId, const malachi::IssueInfo &shown) const;

    // --- the menu
    QString menuTitle() const;
    QVariantList menuItems() const { return m_menuItems; }
    int menuGeneration() const { return m_menuGeneration; }
    // Opens the menu for subject (the issue of a message): its rows say
    // "Loading…" until issue.transitions answered. False, and no menu, for
    // no subject or an account that cannot change statuses, or while a
    // transition runs on the issue (its pill takes no click meanwhile).
    bool openMenu(const std::optional<malachi::jira::IssueSubject> &subject, const QString &issueKey = QString());
    // A row of the open menu was picked: its transition is performed
    // (issueActions.perform; a disabled row does nothing).
    Q_INVOKABLE void pick(const QString &id);
    // The menu closed: a late answer is dropped.
    Q_INVOKABLE void closeMenu();

signals:
    void menuChanged();
    // A transition started or ended, or one's result came: every card is
    // drawn again.
    void cardsChanged();

private:
    struct Applied {
        malachi::IssueInfo before;
        malachi::IssueInfo after;
    };
    static QString appliedKey(const QString &accountId, const QString &key);
    QVariantMap baseMap(const malachi::conversation::IssueCard &card, bool openable, const QString &accountId) const;
    void setMenu(const QVariantList &items);
    QVariantMap line(const QString &text, bool busy) const;

    Wiring m_w;
    malachi::jira::IssueActions m_actions;
    QHash<QString, Applied> m_applied;
    // The issue as shown when a transition started, by appliedKey.
    QHash<QString, malachi::IssueInfo> m_before;
    // The open menu.
    QVariantList m_menuItems;
    int m_menuGeneration = 0;
    std::optional<malachi::jira::IssueSubject> m_menuSubject;
    malachi::IssueInfo m_menuIssue;
    QList<malachi::jira::TransitionItem> m_menuTransitions;
};

// The card of the message a reader shows (`issueCard` of the reading pane
// and of a message window): drawn again whenever the reader's message, the
// accounts, a transition's spinner or result change.
class IssueCardView : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap card READ card NOTIFY changed)

public:
    IssueCardView(IssueCards *cards, malachi::ReaderController *reader, QObject *parent = nullptr);

    QVariantMap card() const { return m_card; }
    // What the Change Status menu of the card acts on: the message shown.
    std::optional<malachi::jira::IssueSubject> subject() const;
    // The issue's key as the card shows it, "" without a card.
    QString key() const { return m_card.value(QStringLiteral("key")).toString(); }
    // The address the card's key opens ("" when it opens nothing).
    QString openUrl() const;
    void update();

signals:
    void changed();

private:
    QPointer<IssueCards> m_cards;
    QPointer<malachi::ReaderController> m_reader;
    QVariantMap m_card;
};
