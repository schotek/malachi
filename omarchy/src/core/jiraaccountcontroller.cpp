// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jiraaccount/controller.go (and of the field logic
// of lists.go and statuses.go).

#include "core/jiraaccountcontroller.h"

#include "core/apimethods.h"
#include "core/jirawizard.h"
#include "core/listjira.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"

#include <QSet>

namespace malachi {

using namespace jirasettings;
using jirawizard::SpaceRow;

JiraAccountController::JiraAccountController(RpcClient *client, const Catalog *catalog, const Account &account,
                                             QObject *parent)
    : QObject(parent),
      m_client(client),
      m_catalog(catalog),
      m_account(account),
      m_config(AccountInput::fromConfig(account.config)),
      m_texts(settingsTexts(*catalog)),
      m_form(newSettingsForm(m_config)) {}

// --- presentation ----------------------------------------------------------

QVariantMap JiraAccountController::texts() const {
    QVariantMap out;
    for (const auto &[key, text] : m_texts.fields())
        out.insert(key, text);
    return out;
}

QString JiraAccountController::banner() const {
    if (!m_saveProblem.isEmpty())
        return m_saveProblem;
    return m_loadProblem;
}

QString JiraAccountController::deployment() const {
    JiraConfig jc;
    if (jiraConfigOf(m_config, &jc))
        return jc.deployment;
    return QLatin1String(jiradeployment::Cloud);
}

SiteInfo JiraAccountController::site() const {
    return settingsSite(m_config, m_listing ? &m_listing->user : nullptr, *m_catalog);
}

QList<SpaceRef> JiraAccountController::storedSpaces() const {
    JiraConfig jc;
    if (!jiraConfigOf(m_config, &jc))
        return {};
    return jc.spaces;
}

QList<Space> JiraAccountController::listedSpaces() const {
    return m_listing ? m_listing->spaces : QList<Space>();
}

QList<IssueStatus> JiraAccountController::listedStatuses() const {
    return m_listing ? m_listing->statuses : QList<IssueStatus>();
}

QList<SpaceRow> JiraAccountController::spaceRows() const {
    return settingsSpaceRows(storedSpaces(), listedSpaces(), *m_catalog);
}

QSet<QString> JiraAccountController::selectedSpaces() const {
    QSet<QString> out;
    for (const SpaceRef &ref : m_form.spaces)
        out.insert(ref.id);
    return out;
}

QString JiraAccountController::spacesProblem() const {
    return jirawizard::spacesProblem(int(m_form.spaces.size()), *m_catalog);
}

QString JiraAccountController::spacesProblemText() const {
    return spaceRows().isEmpty() ? QString() : spacesProblem();
}

QStringList JiraAccountController::offlineLabels() const {
    return jirawizard::offlineChoiceLabels(*m_catalog);
}

int JiraAccountController::offlineIndex() const {
    return jirawizard::indexOfOfflineDays(m_form.offlineDays);
}

bool JiraAccountController::folderShown(const QString &view) const {
    return jirasettings::folderShown(m_form.disabledFolders, view);
}

QList<StatusGroup> JiraAccountController::statusGroups() const {
    return jirasettings::statusGroups(listedStatuses(), m_form.closedStatuses, *m_catalog);
}

QString JiraAccountController::statusesProblem() const {
    return jirasettings::statusesProblem(m_form.closedStatuses, *m_catalog);
}

QStringList JiraAccountController::notificationLabels() const {
    return notificationModeLabels(*m_catalog);
}

int JiraAccountController::notificationIndex() const {
    return indexOfNotificationMode(m_form.notificationMail);
}

QString JiraAccountController::notificationHint() const {
    return jirasettings::notificationHint(m_form.notificationMail, *m_catalog);
}

bool JiraAccountController::sendersEditable() const {
    return jirasettings::sendersEditable(m_form.notificationMail);
}

QString JiraAccountController::sendersPlaceholder() const {
    return defaultSenders(m_config);
}

bool JiraAccountController::isChanged() const {
    return jirasettings::changed(m_config, m_form.apply(m_config));
}

bool JiraAccountController::canSave() const {
    return !m_saving && m_form.settingsProblem(*m_catalog).isEmpty();
}

bool JiraAccountController::validList(int list) const {
    return list >= int(ListKind::BotNames) && list <= int(ListKind::Senders);
}

ListKind JiraAccountController::kindOf(int list) const {
    return static_cast<ListKind>(list);
}

QStringList JiraAccountController::entries(int list) const {
    if (!validList(list))
        return {};
    return m_form.entries(kindOf(list));
}

QString JiraAccountController::problem(int list) const {
    return m_problems.value(list);
}

QList<Suggestion> JiraAccountController::suggestions(int list) const {
    if (!validList(list))
        return {};
    return jirasettings::suggestions(kindOf(list), entries(list), *m_catalog);
}

QVariantList JiraAccountController::suggestionList(int list) const {
    QVariantList out;
    for (const Suggestion &s : suggestions(list))
        out.append(QVariantMap{{QStringLiteral("value"), s.value}, {QStringLiteral("label"), s.label}});
    return out;
}

QVariantList JiraAccountController::spaceRowsList() const {
    const QSet<QString> selected = selectedSpaces();
    QVariantList out;
    for (const SpaceRow &r : spaceRows()) {
        out.append(QVariantMap{{QStringLiteral("id"), r.id},
                               {QStringLiteral("title"), r.title},
                               {QStringLiteral("count"), r.count},
                               {QStringLiteral("serviceDesk"), r.serviceDesk},
                               {QStringLiteral("selected"), selected.contains(r.id)}});
    }
    return out;
}

QVariantList JiraAccountController::foldersList() const {
    QVariantList out;
    for (const QString &view : virtualFolders()) {
        out.append(QVariantMap{{QStringLiteral("name"), view},
                               {QStringLiteral("title"),
                                listjira::virtualFolderTitle(*m_catalog, virtualFolderFromName(view))},
                               {QStringLiteral("shown"), folderShown(view)}});
    }
    return out;
}

QVariantList JiraAccountController::statusGroupsList() const {
    QVariantList out;
    for (const StatusGroup &g : statusGroups()) {
        QVariantList choices;
        for (const StatusChoice &c : g.choices) {
            choices.append(QVariantMap{{QStringLiteral("name"), c.name},
                                       {QStringLiteral("ids"), c.ids},
                                       {QStringLiteral("selected"), c.selected}});
        }
        out.append(QVariantMap{{QStringLiteral("category"), int(g.category)},
                               {QStringLiteral("title"), g.title},
                               {QStringLiteral("style"), listjira::styleName(g.style)},
                               {QStringLiteral("choices"), choices}});
    }
    return out;
}

// --- lifecycle ---------------------------------------------------------------

void JiraAccountController::start() {
    emit changed();
    load();
}

void JiraAccountController::close() {
    m_closed = true;
    m_progress.clear();
    m_saving = false;
    emit changed();
}

// --- inputs ------------------------------------------------------------------

void JiraAccountController::setName(const QString &name) {
    if (name == m_form.name)
        return;
    m_form.name = name;
    edited();
}

void JiraAccountController::setSpace(const QString &id, bool on) {
    if (m_saving || on == selectedSpaces().contains(id))
        return;
    bool known = false;
    for (const SpaceRow &row : spaceRows())
        known = known || row.id == id;
    if (!known)
        return;
    m_form.spaces = setSpaceSelected(m_form.spaces, storedSpaces(), listedSpaces(), id, on);
    edited();
}

void JiraAccountController::setOfflineIndex(int index) {
    const QList<int> &choices = jirawizard::offlineChoices();
    if (m_saving || index < 0 || index >= choices.size() || choices.at(index) == m_form.offlineDays)
        return;
    m_form.offlineDays = choices.at(index);
    edited();
}

void JiraAccountController::setOnlyMine(bool on) {
    if (m_saving || on == m_form.onlyMine)
        return;
    m_form.onlyMine = on;
    edited();
}

void JiraAccountController::setShowEvents(bool on) {
    if (m_saving || on == m_form.showEvents)
        return;
    m_form.showEvents = on;
    edited();
}

void JiraAccountController::setFolder(const QString &view, bool shown) {
    const bool known = virtualFolders().contains(view);
    if (m_saving || !known || shown == folderShown(view))
        return;
    m_form.disabledFolders = setFolderShown(m_form.disabledFolders, view, shown);
    edited();
}

void JiraAccountController::setStatus(const StatusChoice &choice, bool on) {
    if (m_saving)
        return;
    m_form.closedStatuses = setStatusSelected(listedStatuses(), m_form.closedStatuses, choice, on);
    edited();
}

void JiraAccountController::setStatusAt(int group, int choice, bool on) {
    const QList<StatusGroup> groups = statusGroups();
    if (group < 0 || group >= groups.size() || choice < 0 || choice >= groups.at(group).choices.size())
        return;
    setStatus(groups.at(group).choices.at(choice), on);
}

void JiraAccountController::setNotificationIndex(int index) {
    const QStringList modes = notificationModes();
    if (m_saving || index < 0 || index >= modes.size() || modes.at(index) == m_form.notificationMail)
        return;
    m_form.notificationMail = modes.at(index);
    edited();
}

bool JiraAccountController::addEntry(int list, const QString &text) {
    if (m_saving || !validList(list))
        return false;
    const EntryCheck check = checkEntry(kindOf(list), text, entries(list), *m_catalog);
    if (check.entry.isEmpty()) {
        if (check.problem.isEmpty())
            m_problems.remove(list);
        else
            m_problems.insert(list, check.problem);
        emit changed();
        return check.problem.isEmpty();
    }
    m_problems.remove(list);
    m_form.setEntries(kindOf(list), entries(list) << check.entry);
    edited();
    return true;
}

void JiraAccountController::addSuggestion(int list, const QString &value) {
    for (const Suggestion &s : suggestions(list)) {
        if (s.value == value) {
            addEntry(list, value);
            return;
        }
    }
}

void JiraAccountController::removeEntry(int list, int index) {
    const QStringList current = entries(list);
    if (m_saving || index < 0 || index >= current.size())
        return;
    QStringList rest = current;
    rest.removeAt(index);
    m_problems.remove(list);
    m_form.setEntries(kindOf(list), rest);
    edited();
}

void JiraAccountController::entryTyped(int list) {
    if (m_problems.value(list).isEmpty())
        return;
    m_problems.remove(list);
    emit changed();
}

void JiraAccountController::setPending(int list, const QString &text) {
    if (!validList(list) || m_pending.value(list) == text)
        return;
    m_pending.insert(list, text);
    entryTyped(list);
}

bool JiraAccountController::commit(int list) {
    if (!addEntry(list, m_pending.value(list)))
        return false;
    if (!m_pending.value(list).isEmpty()) {
        // Emptied after an add, which is not typing.
        m_pending.remove(list);
        emit changed();
    }
    return true;
}

void JiraAccountController::replaceToken() {
    if (m_closed || m_saving)
        return;
    emit replaceTokenRequested(m_account.id);
}

void JiraAccountController::tokenReplaced() {
    if (m_closed || m_saving)
        return;
    load();
}

void JiraAccountController::submit() {
    if (!m_closed && !m_saving) {
        for (const int list : {int(Senders), int(BotNames), int(HiddenLines), int(NamePrefixes)}) {
            if (list == Senders && !sendersEditable())
                continue;
            if (m_pending.value(list).isEmpty())
                continue;
            if (!commit(list)) {
                emit entryFocusRequested(list);
                return;
            }
        }
    }
    save();
}

void JiraAccountController::save() {
    if (m_closed || m_saving)
        return;
    const QString problem = m_form.settingsProblem(*m_catalog);
    if (!problem.isEmpty()) {
        m_saveProblem = problem;
        showBanner();
        return;
    }
    const AccountInput config = m_form.apply(m_config);
    if (!jirasettings::changed(m_config, config)) {
        emit closeRequested();
        return;
    }
    m_saveProblem.clear();
    showBanner();
    m_saving = true;
    setBusy(m_texts.saving);
    emit changed();
    const int op = ++m_op;
    // Empty credentials: the daemon keeps the stored token.
    m_client->call(
        this, QLatin1String(method::AccountUpdate), accountUpdateParams(m_account.id, config, Credentials()),
        [this, op, config](const CallResult &result) { saved(result, op, config); }, UpdateTimeoutMs);
}

// --- internals ---------------------------------------------------------------

void JiraAccountController::saved(const CallResult &result, int op, const AccountInput &config) {
    if (m_closed || op != m_op)
        return;
    m_saving = false;
    setBusy(QString());
    if (!result.ok) {
        m_saveProblem = failure(true, result.error);
        showBanner();
        emit changed();
        return;
    }
    m_savedConfig = config;
    emit done(m_account.id, config.toJson());
}

void JiraAccountController::edited() {
    m_saveProblem.clear();
    showBanner();
    emit changed();
}

void JiraAccountController::setBusy(const QString &text) {
    if (m_progress == text)
        return;
    m_progress = text;
    emit busyChanged(text);
}

void JiraAccountController::showBanner() {
    const QString text = banner();
    if (m_shownBanner == text)
        return;
    m_shownBanner = text;
    emit bannerChanged(text);
}

// controller.go failure: the step's own sentence (jira.FailureOf of an
// account being edited, with jira.Classify: a refused or missing token, an
// account that exists already), else the client's sentence for the error.
QString JiraAccountController::failure(bool saving, const CallError &error) const {
    const jirawizard::Failure f =
        jirawizard::failureOf(saving ? jirawizard::Step::Save : jirawizard::Step::Spaces,
                              jirawizard::classify(error), deployment(), true, *m_catalog);
    if (!f.banner.isEmpty())
        return f.banner;
    return reading::rpcErrorText(f.what, error, *m_catalog);
}

void JiraAccountController::load() {
    const QJsonObject params = accountListSpacesParams(m_account.id, m_config, Credentials(), false);
    m_loadProblem.clear();
    showBanner();
    setBusy(m_texts.loading);
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountListSpaces), params,
        [this, op](const CallResult &result) { listed(result, op); }, ListSpacesTimeoutMs);
}

void JiraAccountController::listed(const CallResult &result, int op) {
    if (m_closed || op != m_op)
        return;
    setBusy(QString());
    AccountListSpacesResult res;
    if (!result.ok || !AccountListSpacesResult::fromJson(result.result, &res)) {
        CallError e = result.error;
        if (result.ok)
            e.kind = CallError::Kind::Protocol;
        // The page edits what is stored.
        m_loadProblem = failure(false, e);
        showBanner();
    } else {
        m_listing = res;
    }
    emit changed();
}

} // namespace malachi
