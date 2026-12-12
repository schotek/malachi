// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jiraaccount/controller.go with controller_test.go,
// and of what lists.go and statuses.go decide beside their widgets (the
// text in a list's field, Add and Enter, the picker's choices); Swift:
// macos JiraAccountController. The rules are core/jirasettings.h, with
// what settings.go shares with wizard.go (the space rows, the offline
// window, FailureOf) in core/jirawizard.h.
//
// The settings of a Jira account (kind jira) for the Preferences window:
// the site (read only, with Replace Token…), the account's name, the
// spaces, the synchronisation, the folders with the statuses that count as
// closed, the notification e-mails and the comments posted by bots.
//
// The page opens with account.listSpaces for the stored account, without a
// token (the daemon takes the stored one, docs/api.md §4.1): the spaces
// and the statuses to choose from and the user the account signs in as.
// When that fails the banner says why and the page edits what is stored.
// Everything the page changes is a copy (the form) until Save, which is
// account.update with the form applied to the stored configuration and
// empty credentials, so the token stays as it is; a form that changes
// nothing the daemon acts on closes without a call (closeRequested). The
// token itself is replaced by the Jira account assistant in its edit
// mode, which the window opens on replaceTokenRequested and reports back
// with tokenReplaced().
//
// Every reply is dropped once the page closed or another call started
// since, as in the account assistant. Nothing typed here is logged.
//
// Go's callbacks are signals here: OnChange is changed(), OnBusy
// busyChanged(), OnBanner bannerChanged(), OnDone done(), OnClose
// closeRequested(), OnReplaceToken replaceTokenRequested(). Every
// property notifies with changed(). Every string from the site is cleaned
// and is plain text for the window.
#pragma once

#include "core/apiaccounts.h"
#include "core/apijira.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/jirasettings.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

namespace malachi {

class RpcClient;
struct CallError;
struct CallResult;

class JiraAccountController : public QObject {
    Q_OBJECT

    // The stored account.
    Q_PROPERTY(QString accountId READ accountId CONSTANT)
    // The fixed texts (jirasettings::settingsTexts) by the names of
    // SettingsStrings::fields(): title, siteTitle, …, loading, saving.
    Q_PROPERTY(QVariantMap texts READ texts CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)

    // The site's rows; the user is the listing's once it answered.
    Q_PROPERTY(QString siteAddress READ siteAddress NOTIFY changed)
    Q_PROPERTY(QString deploymentName READ deploymentName NOTIFY changed)
    Q_PROPERTY(QString user READ user NOTIFY changed)
    Q_PROPERTY(QString userDetail READ userDetail NOTIFY changed)
    Q_PROPERTY(QString tokenLabel READ tokenLabel NOTIFY changed)

    // The account's name as typed (the field shows it once; from there
    // on the field is where it changes).
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY changed)

    // The spaces to choose from: {id, title, count, serviceDesk,
    // selected}. spacesProblemText is why the chosen ones cannot be saved,
    // shown under a list that has rows.
    Q_PROPERTY(QVariantList spaceRows READ spaceRowsList NOTIFY changed)
    Q_PROPERTY(QString spacesProblem READ spacesProblem NOTIFY changed)
    Q_PROPERTY(QString spacesProblemText READ spacesProblemText NOTIFY changed)

    // The synchronisation.
    Q_PROPERTY(QStringList offlineLabels READ offlineLabels CONSTANT)
    Q_PROPERTY(int offlineIndex READ offlineIndex WRITE setOfflineIndex NOTIFY changed)
    Q_PROPERTY(bool onlyMine READ onlyMine WRITE setOnlyMine NOTIFY changed)
    Q_PROPERTY(bool showEvents READ showEvents WRITE setShowEvents NOTIFY changed)

    // The views' switches: {name, title, shown}, in the sidebar's order.
    Q_PROPERTY(QVariantList folders READ foldersList NOTIFY changed)
    // The picker of the closed statuses: {category, title, style, choices:
    // [{name, ids, selected}]}; style is listjira::styleName's
    // ("status-done", "" for none).
    Q_PROPERTY(QVariantList statusGroups READ statusGroupsList NOTIFY changed)
    Q_PROPERTY(QString statusesProblem READ statusesProblem NOTIFY changed)

    // The notification e-mails.
    Q_PROPERTY(QStringList notificationLabels READ notificationLabels CONSTANT)
    Q_PROPERTY(int notificationIndex READ notificationIndex WRITE setNotificationIndex NOTIFY changed)
    Q_PROPERTY(QString notificationHint READ notificationHint NOTIFY changed)
    Q_PROPERTY(bool sendersEditable READ sendersEditable NOTIFY changed)
    Q_PROPERTY(QString sendersPlaceholder READ sendersPlaceholder CONSTANT)

    // The page as a whole.
    Q_PROPERTY(QString banner READ banner NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool saving READ saving NOTIFY changed)
    // The page takes input: nothing is being saved and it did not close.
    Q_PROPERTY(bool editable READ editable NOTIFY changed)
    Q_PROPERTY(bool closed READ closed NOTIFY changed)
    Q_PROPERTY(bool hasChanges READ isChanged NOTIFY changed)
    Q_PROPERTY(bool canSave READ canSave NOTIFY changed)

public:
    // The lists of texts, by the values of jirasettings::ListKind.
    enum List {
        BotNames = int(jirasettings::ListKind::BotNames),
        HiddenLines = int(jirasettings::ListKind::MetadataFilters),
        NamePrefixes = int(jirasettings::ListKind::AuthorPrefixes),
        Senders = int(jirasettings::ListKind::Senders),
    };
    Q_ENUM(List)

    // RPC budgets: docs/api.md §4.1 gives account.listSpaces 45 s (it signs
    // in to the site and lists up to 1000 spaces); account.update may wait
    // for a keyring unlock dialog.
    static constexpr int ListSpacesTimeoutMs = 45000;
    static constexpr int UpdateTimeoutMs = 30000;

    // The controller of the stored account. `client` and `catalog`
    // outlive this. Nothing is asked before start().
    JiraAccountController(RpcClient *client, const Catalog *catalog, const Account &account,
                          QObject *parent = nullptr);

    // --- presentation (Go: the getters) ---------------------------------------

    const Account &account() const { return m_account; }
    QString accountId() const { return m_account.id; }
    // The stored configuration, as account.update takes it.
    const AccountInput &storedConfig() const { return m_config; }
    const jirasettings::SettingsForm &form() const { return m_form; }
    const jirasettings::SettingsStrings &strings() const { return m_texts; }
    QVariantMap texts() const;
    // What account.listSpaces answered; none before it did and when it
    // failed.
    const std::optional<AccountListSpacesResult> &listing() const { return m_listing; }
    // Why Save failed, else why the spaces could not be listed; empty for
    // none.
    QString banner() const;
    QString progress() const { return m_progress; }
    bool busy() const { return !m_progress.isEmpty(); }
    bool saving() const { return m_saving; }
    bool closed() const { return m_closed; }
    bool editable() const { return !m_saving && !m_closed; }
    QString title() const { return m_texts.title; }
    // The account's deployment; Jira Cloud when it has none.
    QString deployment() const;
    jirasettings::SiteInfo site() const;
    QString siteAddress() const { return site().address; }
    QString deploymentName() const { return site().deployment; }
    QString user() const { return site().user; }
    QString userDetail() const { return site().userDetail; }
    QString tokenLabel() const { return site().tokenLabel; }
    QString name() const { return m_form.name; }

    QList<jirawizard::SpaceRow> spaceRows() const;
    QSet<QString> selectedSpaces() const;
    QString spacesProblem() const;
    // spacesProblem while there are rows; empty otherwise (the empty list
    // says why there is nothing to choose).
    QString spacesProblemText() const;
    QStringList offlineLabels() const;
    int offlineIndex() const;
    bool onlyMine() const { return m_form.onlyMine; }
    bool showEvents() const { return m_form.showEvents; }
    // Whether the view (a name of virtualfoldername) is switched on.
    Q_INVOKABLE bool folderShown(const QString &view) const;
    QList<jirasettings::StatusGroup> statusGroups() const;
    QString statusesProblem() const;
    QStringList notificationLabels() const;
    int notificationIndex() const;
    QString notificationHint() const;
    bool sendersEditable() const;
    QString sendersPlaceholder() const;
    bool isChanged() const;
    bool canSave() const;

    // The lists: the entries, why the entry typed last was not added
    // (empty for none), the entries offered with one click ({value,
    // label}), and the text in the list's field not added yet.
    Q_INVOKABLE QStringList entries(int list) const;
    Q_INVOKABLE QString problem(int list) const;
    QList<jirasettings::Suggestion> suggestions(int list) const;
    Q_INVOKABLE QVariantList suggestionList(int list) const;
    Q_INVOKABLE QString pending(int list) const { return m_pending.value(list); }

    QVariantList spaceRowsList() const;
    QVariantList foldersList() const;
    QVariantList statusGroupsList() const;

    // The configuration done() stored, as account.update was sent it.
    const AccountInput &savedConfig() const { return m_savedConfig; }

    // --- lifecycle ----------------------------------------------------------------

    // Delivers the initial state (changed()) and asks for the spaces and
    // statuses. Call it once, after connecting the signals.
    Q_INVOKABLE void start();
    // The page went away: every late reply is dropped from now on.
    Q_INVOKABLE void close();

    // --- inputs from the window ---------------------------------------------------

    void setName(const QString &name);
    Q_INVOKABLE void setSpace(const QString &id, bool on);
    // An index of jirawizard::offlineChoices().
    void setOfflineIndex(int index);
    void setOnlyMine(bool on);
    void setShowEvents(bool on);
    // The switch of a view (a name of virtualfoldername); another name is
    // ignored.
    Q_INVOKABLE void setFolder(const QString &view, bool shown);
    // A check box of the picker.
    void setStatus(const jirasettings::StatusChoice &choice, bool on);
    // The same by its place in statusGroups; out of range is ignored.
    Q_INVOKABLE void setStatusAt(int group, int choice, bool on);
    // An index of jirasettings::notificationModes().
    void setNotificationIndex(int index);
    // Adds what the user typed to a list (jirasettings::checkEntry). True
    // when the field may be emptied: the entry was added, or there was
    // nothing to add. Otherwise problem(list) says why not.
    Q_INVOKABLE bool addEntry(int list, const QString &text);
    // A suggested entry (suggestions); another value is ignored.
    Q_INVOKABLE void addSuggestion(int list, const QString &value);
    // Removes the entry at an index of a list.
    Q_INVOKABLE void removeEntry(int list, int index);
    // The field of a list changed, so its problem belongs to what was typed
    // before.
    Q_INVOKABLE void entryTyped(int list);
    // The text of a list's field as the user types it (lists.go's field):
    // keeps it and is entryTyped().
    Q_INVOKABLE void setPending(int list, const QString &text);
    // Add or Enter of a list's field (lists.go commit): addEntry with the
    // field's text, which is emptied when that succeeded. True when
    // nothing is left in it that could not be added.
    Q_INVOKABLE bool commit(int list);
    // "Replace Token…": asks the window for the assistant.
    Q_INVOKABLE void replaceToken();
    // The assistant stored a new token: the spaces and statuses are asked
    // for again with it. The form keeps what was edited.
    Q_INVOKABLE void tokenReplaced();
    // account.update with the form, or closeRequested() when the form
    // changes nothing.
    Q_INVOKABLE void save();
    // The window's Save (dialog.go onSave): what is still in the field of
    // a list it is meant to be in the list, so it is added first; an entry
    // that cannot be added keeps the page open (entryFocusRequested names
    // the list, its problem says why). A list that does not matter in the
    // mode chosen (the senders while notification e-mails are left alone)
    // is not looked at. Then save().
    Q_INVOKABLE void submit();

signals:
    // What the page shows changed; every property is to be read again.
    void changed();
    // A call started, with its progress text, or finished ("").
    void busyChanged(const QString &progress);
    // The page's banner; "" hides it.
    void bannerChanged(const QString &text);
    // The account was stored: the window closes the page. `config` is the
    // configuration sent (AccountInput::toJson).
    void done(const QString &accountId, const QJsonObject &config);
    // Save had nothing to store: the window closes the page.
    void closeRequested();
    // "Replace Token…": the window opens the Jira account assistant in its
    // edit mode for the account and calls tokenReplaced() once it stored
    // the new token.
    void replaceTokenRequested(const QString &accountId);
    // submit() stopped at the field of a list whose text cannot be added:
    // the window gives that field the keyboard.
    void entryFocusRequested(int list);

private:
    jirasettings::ListKind kindOf(int list) const;
    bool validList(int list) const;
    QList<SpaceRef> storedSpaces() const;
    QList<Space> listedSpaces() const;
    QList<IssueStatus> listedStatuses() const;
    void load();
    void listed(const CallResult &result, int op);
    void saved(const CallResult &result, int op, const AccountInput &config);
    void edited();
    void setBusy(const QString &text);
    void showBanner();
    QString failure(bool saving, const CallError &error) const;

    RpcClient *m_client;
    const Catalog *m_catalog;
    Account m_account;
    AccountInput m_config;
    jirasettings::SettingsStrings m_texts;
    jirasettings::SettingsForm m_form;
    std::optional<AccountListSpacesResult> m_listing;
    QString m_progress;
    bool m_saving = false;
    bool m_closed = false;
    // Bumped per call so that stale replies bail out.
    int m_op = 0;
    // Why the entry typed last was not added, per list.
    QHash<int, QString> m_problems;
    // The text of each list's field.
    QHash<int, QString> m_pending;
    // Why account.listSpaces failed; it stays until the spaces are asked
    // for again.
    QString m_loadProblem;
    // Why Save did nothing; it goes with the next change of the form.
    QString m_saveProblem;
    // The banner the window was told last.
    QString m_shownBanner;
    AccountInput m_savedConfig;
};

} // namespace malachi
