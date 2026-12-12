// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/issuecards.h"

#include "app/translator.h"

#include "core/jiratexts.h"
#include "core/jiratransitions.h"
#include "core/listjira.h"

using namespace malachi;

namespace {

// Whether two copies of an issue show the same (what the card draws).
bool sameIssue(const IssueInfo &a, const IssueInfo &b) {
    return jira::clean(a.key) == jira::clean(b.key) && a.status == b.status && a.statusCategory == b.statusCategory
           && a.summary == b.summary && a.assignee == b.assignee && a.priority == b.priority && a.type == b.type
           && a.reporter == b.reporter;
}

} // namespace

IssueCards::IssueCards(const Wiring &wiring, QObject *parent)
    : QObject(parent), m_w(wiring),
      m_actions(wiring.client, [this](const QString &id) -> std::optional<Account> {
          if (!m_w.accounts)
              return std::nullopt;
          for (const Account &a : m_w.accounts()) {
              if (a.id == id)
                  return a;
          }
          return std::nullopt;
      }) {
    m_actions.setCatalog(*m_w.catalog);
    m_actions.toast = [this](const QString &text) {
        if (m_w.toast)
            m_w.toast(text);
    };
    m_actions.onBusy = [this](const QString &, const QString &, bool) { emit cardsChanged(); };
    m_actions.onIssue = [this](const QString &account, const IssueInfo &issue) {
        // What the menu was loaded with is the copy the views still show.
        Applied a;
        a.after = issue;
        a.before = m_before.take(appliedKey(account, issue.key));
        m_applied.insert(appliedKey(account, issue.key), a);
        emit cardsChanged();
    };
}

IssueCards::~IssueCards() = default;

void IssueCards::retranslate() {
    m_actions.setCatalog(*m_w.catalog);
    emit cardsChanged();
    emit menuChanged();
}

QString IssueCards::site(const QString &accountId) const {
    return m_w.accounts ? jira::issueSite(m_w.accounts(), accountId) : QString();
}

QString IssueCards::appliedKey(const QString &accountId, const QString &key) {
    // An account id never holds U+0000; it only separates the two.
    return accountId + QChar(0) + jira::clean(key);
}

std::optional<IssueInfo> IssueCards::applied(const QString &accountId, const IssueInfo &shown) const {
    const auto it = m_applied.constFind(appliedKey(accountId, shown.key));
    if (it == m_applied.constEnd())
        return std::nullopt;
    // The view's copy moved on (the daemon's refresh came): it wins.
    if (!it->before.key.isEmpty() && !sameIssue(it->before, shown))
        return std::nullopt;
    if (sameIssue(it->after, shown))
        return std::nullopt;
    return it->after;
}

QVariantMap IssueCards::baseMap(const conversation::IssueCard &card, bool openable, const QString &accountId) const {
    const Catalog &tr = *m_w.catalog;
    QVariantList rows;
    for (const conversation::CardRow &r : card.rows)
        rows.append(QVariantMap{{QStringLiteral("label"), r.label},
                                {QStringLiteral("value"), r.value},
                                {QStringLiteral("missing"), r.missing}});
    // issue_card.go show: the pill is the menu on an account that changes
    // statuses, a plain pill elsewhere; the spinner while a transition
    // runs on the issue (setBusy, by the cleaned key).
    const bool menu = !card.status.isEmpty() && m_actions.canTransition(accountId);
    bool busy = false;
    if (!card.key.isEmpty()) {
        // onBusy names the key as the daemon does; the card's is cleaned.
        busy = m_actions.busy(accountId, card.key);
    }
    return QVariantMap{{QStringLiteral("shown"), true},
                       {QStringLiteral("account"), accountId},
                       {QStringLiteral("key"), card.key},
                       {QStringLiteral("url"), openable ? card.url : QString()},
                       {QStringLiteral("openable"), openable && !card.key.isEmpty()},
                       {QStringLiteral("openTooltip"), card.openTooltip},
                       {QStringLiteral("summary"), card.summary},
                       {QStringLiteral("status"), card.status},
                       {QStringLiteral("statusLabel"), card.statusLabel},
                       {QStringLiteral("statusStyle"), listjira::styleName(card.statusStyle)},
                       {QStringLiteral("menu"), menu},
                       {QStringLiteral("menuLabel"), jira::changeStatusLabel(tr)},
                       {QStringLiteral("busy"), busy},
                       {QStringLiteral("rows"), rows},
                       {QStringLiteral("internal"), card.internal},
                       {QStringLiteral("internalLabel"), card.internalLabel},
                       {QStringLiteral("via"), card.via},
                       {QStringLiteral("edited"), card.edited}};
}

QVariantMap IssueCards::cardMap(const jira::IssueReading &r, const QString &accountId) const {
    QVariantMap m = baseMap(r.card, r.openable, accountId);
    m.insert(QStringLiteral("subject"), r.subject);
    m.insert(QStringLiteral("event"), r.event);
    m.insert(QStringLiteral("eventBody"), r.eventBody);
    return m;
}

QVariantMap IssueCards::conversationCard(const conversation::IssueCard &card, const QString &accountId) const {
    const bool openable = !card.url.isEmpty() && jira::isIssueUrl(card.url, site(accountId));
    QVariantMap m = baseMap(card, openable, accountId);
    m.insert(QStringLiteral("subject"), card.summary);
    m.insert(QStringLiteral("event"), false);
    m.insert(QStringLiteral("eventBody"), QString());
    return m;
}

// --- the menu ---------------------------------------------------------------------

QString IssueCards::menuTitle() const {
    return jira::changeStatusLabel(*m_w.catalog);
}

QVariantMap IssueCards::line(const QString &text, bool busy) const {
    return QVariantMap{{QStringLiteral("id"), QString()},      {QStringLiteral("label"), text},
                       {QStringLiteral("detail"), QString()},  {QStringLiteral("enabled"), false},
                       {QStringLiteral("busy"), busy},         {QStringLiteral("section"), false},
                       {QStringLiteral("depth"), 0}};
}

void IssueCards::setMenu(const QVariantList &items) {
    m_menuItems = items;
    emit menuChanged();
}

bool IssueCards::openMenu(const std::optional<jira::IssueSubject> &subject, const QString &issueKey) {
    if (!subject || !m_actions.canTransition(subject->account))
        return false;
    if (!issueKey.isEmpty() && m_actions.busy(subject->account, issueKey))
        return false;
    const Catalog &tr = *m_w.catalog;
    ++m_menuGeneration;
    m_menuSubject = subject;
    m_menuIssue = IssueInfo();
    m_menuTransitions.clear();
    setMenu({line(jira::transitionsLoading(tr), true)});
    const int gen = m_menuGeneration;
    const bool started = m_actions.load(*subject, [this, gen](const jira::LoadedTransitions &loaded,
                                                              const std::optional<CallError> &error) {
        if (gen != m_menuGeneration)
            return;
        const Catalog &c = *m_w.catalog;
        if (error) {
            setMenu({line(jira::loadFailedText(*error, c), false)});
            return;
        }
        m_menuIssue = loaded.issue;
        m_menuTransitions = loaded.items;
        if (loaded.items.isEmpty()) {
            setMenu({line(jira::noTransitions(c), false)});
            return;
        }
        QVariantList items;
        for (int i = 0; i < loaded.items.size(); ++i) {
            const jira::TransitionItem &t = loaded.items.at(i);
            // Under the name: the status it leads to, or why it is off.
            items.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                                     {QStringLiteral("label"), t.title},
                                     {QStringLiteral("detail"), t.enabled ? t.subtitle : t.hint},
                                     {QStringLiteral("enabled"), t.enabled},
                                     {QStringLiteral("busy"), false},
                                     {QStringLiteral("section"), false},
                                     {QStringLiteral("depth"), 0}});
        }
        setMenu(items);
    });
    if (!started) {
        setMenu({line(jira::noTransitions(tr), false)});
    }
    return true;
}

void IssueCards::pick(const QString &id) {
    bool ok = false;
    const int index = id.toInt(&ok);
    if (!ok || !m_menuSubject || index < 0 || index >= m_menuTransitions.size())
        return;
    const jira::TransitionItem item = m_menuTransitions.at(index);
    const jira::IssueSubject subject = *m_menuSubject;
    const IssueInfo issue = m_menuIssue;
    // Once: a second pick of the same rows does nothing.
    m_menuSubject.reset();
    m_menuTransitions.clear();
    closeMenu();
    // issue_card.go itemButton: after the menu closed, so its closing drops
    // nothing the call needs. The result applies while the views still show
    // what the menu was loaded with.
    if (m_actions.perform(subject, item, issue))
        m_before.insert(appliedKey(subject.account, issue.key), issue);
}

void IssueCards::closeMenu() {
    // What was loaded stays for the pick that closed the menu (the picker
    // closes before it says what was picked); a late answer is dropped.
    m_actions.cancelLoad();
    ++m_menuGeneration;
    m_menuItems.clear();
    emit menuChanged();
}

// --- IssueCardView -------------------------------------------------------------------

IssueCardView::IssueCardView(IssueCards *cards, ReaderController *reader, QObject *parent)
    : QObject(parent), m_cards(cards), m_reader(reader) {
    connect(reader, &ReaderController::changed, this, &IssueCardView::update);
    connect(cards, &IssueCards::cardsChanged, this, &IssueCardView::update);
    update();
}

std::optional<jira::IssueSubject> IssueCardView::subject() const {
    if (!m_reader || m_reader->state() == ReaderController::State::Empty)
        return std::nullopt;
    return jira::subjectOf(m_reader->shownSummary());
}

QString IssueCardView::openUrl() const {
    return m_card.value(QStringLiteral("openable")).toBool() ? m_card.value(QStringLiteral("url")).toString() : QString();
}

// message_view.go renderHeaders with applyIssue: the Jira part of the
// message on show, with the refreshed issue of a transition while the
// message's own copy is still the old one.
void IssueCardView::update() {
    QVariantMap card;
    if (m_cards && m_reader && m_reader->state() != ReaderController::State::Empty) {
        const MessageSummary &s = m_reader->shownSummary();
        const reading::LoadedPtr lm = m_reader->shownLoaded();
        const Message *m = lm && lm->msg ? lm->msg.get() : nullptr;
        const QString site = m_cards->site(s.accountId);
        std::optional<jira::IssueReading> r = jira::readIssue(s, m, site, m_reader->catalog());
        if (r) {
            const MessageIssue &base = m && m->issue ? *m->issue : *s.issue;
            if (const std::optional<IssueInfo> after = m_cards->applied(s.accountId, base)) {
                MessageSummary fresh = m ? static_cast<const MessageSummary &>(*m) : s;
                MessageIssue item = base;
                static_cast<IssueInfo &>(item) = *after;
                fresh.issue = item;
                r = jira::readIssue(fresh, nullptr, site, m_reader->catalog());
            }
        }
        if (r)
            card = m_cards->cardMap(*r, s.accountId);
    }
    if (card == m_card)
        return;
    m_card = card;
    emit changed();
}
